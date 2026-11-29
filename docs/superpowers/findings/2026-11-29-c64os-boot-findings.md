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
- Fix: `lib/meatloaf/meatloaf.cpp` `MFile::cd()` - the host-absolute rule applies only when
  the current directory is not a container or inside one.
- Verified (hardware, console channels): `CD/OS/`, `CD/SETTINGS/`, `CD_`, `CD//OS/SETTINGS/`,
  `CD//` on both the DNP and the DHD partition, headers as in the table. Not natively
  testable: `MFSOwner::File()` aborts under the native stubs.
