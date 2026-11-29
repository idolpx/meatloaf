# C64 OS boot on Meatloaf — findings (2026-11-29)

Board fujiloaf-rev0 (192.168.1.144), C64 Ultimate fw 1.2.1 (192.168.1.64), image
`/sd/c64os/c64os.dnp` (working copy of `c64os.orig.dnp`, md5 2028f3c9...), and
`/sd/c64os/oracle.dhd` (the same partition imported with `partition:create`).

## Header oracle

c1541's `dir` ignores `@ cd/...` and always prints the root header, so it cannot answer (checked;
this. VICE's vdrive running on the device (`VD+`) can, and its directory code
(`vdrive-dir.c:663`) is the one x64sc uses. Inside the DHD partition it lists:

| directory | VICE (VDrive) | Meatloaf native, after fixes |
|---|---|---|
| root | `1 "C64 OS          " CM 1H` | same |
| `/OS/` | `1 "OS              " H    ` | same |
| `/OS/SETTINGS/` | `1 "SETTINGS        " H    ` | same |

Sequence on the console: `use 8`, `cd /sd/c64os/oracle.dhd`, `exec vd+`, `open 0 $` +
`close 0` (attaches VDrive), `exec cp1`, `exec cd/os/`, `open 0 $`, `read 0 32`, `close 0`.

On the plain `.dnp` Meatloaf prints the same lines with line number `0` (no partition).

## F1: `CD/OS/` inside an image was a host path

- Symptom: `exec cd/os/` in the DHD partition (and the DNP) answered `62,FILE NOT FOUND`;
  `set_cwd(): url[/os/] isDirectory[0]`.
- Cause: `MFile::cd()` treated any single leading `/` on a local URL as an absolute host
  path. In CMD DOS `CD/DIR/` descends from the current directory; only `//` is the root.
- Fix: first made in `MFile::cd()`, then moved to `iecDrive::dosSetCwd()` (the DOS's CD only):
  `mount` and `reloadConfig()` pass absolute host paths through `set_cwd()` -> `cd()`, and the
  plan forbids changing `MFile::cd()`.
- Verified (hardware, console channels): `CD/OS/`, `CD/SETTINGS/`, `CD_`, `CD//OS/SETTINGS/`,
  `CD//` on both the DNP and the DHD partition, headers as in the table. Not natively
  testable: `MFSOwner::File()` aborts under the native stubs.

## Setup and boot (DNP, native DOS)

Setup answers: license `y` (as instructed); mode `c` Change installed location (the image already
has `//OS`; `f` renames it to `os.bak` and rebuilds from `restore.car`); device 8; partition 1;
system directory `os`; `y`. Setup then wrote `@//OS/SETTINGS/:SYSTEM.T` (in place, 55/248) and
the booter saved itself with `@:C64OS`, and reported "Installed location changed."

## F2: a plain DNP listed as partition 0

- `C64OS SETUP` line 40 reads the 5th byte of `$` (the header's line number = partition) with
  `GET#` / `ASC()`; 0 is an empty string -> `?ILLEGAL QUANTITY ERROR IN 40`.
- Fix: `DNPMFile` reports partition 1, as sd2iec does for a mounted DNP; a DHD partition still
  reports its own number. Hardware-verified (setup starts).

## F3: drive type unknown to C64 OS (`X?` answered 31)

- `IEC.LIB.R` identifies drives from the first two characters of each reply: `M-R $FEA4`
  HD/FD/RD/RL (CMD $83/$82/$85/$84), `M-R $E5C5` 54/57 (1541 $29 / 1571 $47), `M-R $A6E8` 58
  (1581 $51), `M-R $0002` E6 (IDE64 $87), `X?` 09 (SD2IEC $86), else $01. Only CMD/SD2IEC/IDE64
  ($80+) get partitions and paths.
- Fix: `X?` answers sd2iec's 09 long-version status, `09,MEATLOAF CBM <fw>,00,00`.

## F4: a C64 reset left the drive in a subdirectory

- After a reset `LOAD"C64OS"` answered 62: the drive was still in `//OS/`.
- Fix: a bus RESET returns to the mounted image's root at the next open/command (deferred:
  `reset()` runs on the IEC task). The image stays mounted.

## F5: G-P and C<shift-P> on media with no partition table

- C64 OS opens a file reference with `C<shift-P><partition>` (needs 02) then `CD<path>`; the
  partition byte comes from `G-P`'s third byte. Meatloaf answered 31 to both, and C64 OS sent
  `C<shift-P>,` (the ',' of "31,...") and then opened its drivers in the wrong directory.
- Also: the binary form's second byte is $D0 and the dispatch only recognised 'p', so
  `C<shift-P>` never reached the partition code - on DHD images too.
- Fix: sd2iec semantics - one partition, 1: `CP1`/`C<shift-P>1` -> 02, other numbers 77, `G-P`
  -> the 31-byte single-partition record. `isPartitionCommand()`/`parsePartitionCommand()`/
  `buildSinglePartitionInfo()` in `open_spec.cpp`, natively tested (`test_dos_parse`).

## F6: `$:NAME` listed everything, NFO lines first

- `UTILS.LIB.R` reads `$:UTILITIES.M` and takes the first entry after the header. Meatloaf
  dropped the pattern (`$:` was "plain $") and sent its `[PATH]`/`[IMAGE]` NFO lines first, so
  C64 OS abandoned the menu, never restored `//OS`, and the booter's `/CHARSETS/:UI.CHARSET`
  then failed (blank menu bar).
- Fix: on local media `$:NAME` / `$NAME*` filter by name (`parseDirectoryPattern()`, tested) and
  omit the NFO lines and synthetic entries, as a CBM drive lists. Network listings unchanged.

## Open: the image's directory names lost their shift bits

- C64 OS asks for `CD//OS/SERVICES/<C1>PP <CC>AUNCHER/` (from HOMEBASE.T and RESTORE.CAR's
  canonical names) but the folder is stored `APP LAUNCHER` ($41..); likewise `TESTGROUND` vs
  `<D4>EST<C7>ROUND`. sd2iec, CMD and VICE match names in images exactly, so this image would not
  boot past this point on any of them.
- Also found: `MD` inside a DNP answers `25,WRITE ERROR` - no native subdirectory creation, so a
  setup "Fresh installation" (c64restore unpacking RESTORE.CAR) cannot run on Meatloaf yet.
