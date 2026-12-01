# C64 OS 1.08 on CMD/DNP/IDE64 media, and IDE64 CFS write support - findings (2026-11-30)

Board fujiloaf-rev0, C64 Ultimate (JiffyDOS, 2 MB REU, the REU session marker cleared before every
boot), device 30 asleep, every image on device 12. Spec
`docs/superpowers/specs/2026-11-30-c64os-108-media-and-cfs-write-design.md`, plan
`docs/superpowers/plans/2026-11-30-c64os-108-media-and-cfs-write.md`.

## Result

| image (`/sd/c64os/`) | how it was made | boots to the desktop |
|---|---|---|
| `c64os108.hdd` (16 MB, partition `SYSTEM`) | empty CFS image built on the host, `cp -r` of `c64os.hdd` (all files written by the new CFS writer) | 2/2 (`c64os108-hdd-desktop.png`), device list "12 IDE64" |
| `c64os108.dnp` (255 tracks) | `N0:c64 os,08,255`, `cp -r` of `c64os108.hdd` | 2/2 (`c64os108-dnp-desktop.png`), "12 CMD HD" |
| `c64os108.dhd` | `MD:c64os108.dhd`, `partition:create,systemos,nat,64`, `cp -r` | 2/2 (`c64os108-dhd-desktop.png`), "12 CMD HD" |
| `c64os108.d4m` | `MD:c64os108.d4m`, `partition:create,systemos,nat,50` (the whole D4M), `cp -r` | 2/2 (`c64os108-d4m-desktop.png`), "12 CMD FD" |

The installed tree (without the `ide64apps` game collection) is 1242 files, 1,844,442 bytes: it
fits a D4M (3.2 MB) but not a D1M or D2M.

## Fixed

1. **`$=P` listed files, not partitions** (regression from the `$0` fix): a local `$=...` is kept
   for the media. `$=P` lists partitions on DHD and `.hdd`.
2. **`G-P` on a `.hdd` answered 31**: it answers the CFS partition in the CMD record layout (type 1,
   number, name, start, size; `buildPartitionInfo()`, tested).
3. **C64 OS 1.08 identity for CMD and DNP**: `M-R $FEA4` answers `HD` (DHD, `.dnp`) or `FD`
   (D1M/D2M/D4M) through the `memoryIdentity()` overlay the IDE64 fix introduced (now address +
   bytes). A plain `.dnp` identifies as a CMD HD (decided).
4. **`cp -r`** (console): recursive MFile copy; an entry is opened through its folder, so a file
   named like a container (`ft.prg.d64`, C64 OS's file-type settings) is copied as bytes.
5. **`initializeBlocks()` hung the drive on `N0:name,id,255` of a DNP**: track and sector counters
   were `uint8_t` - 256 sectors wrapped to 0 (no block ever filled) and `t <= 255` never ended.
   Test `test_dnp_format_fills_256_sector_tracks_and_ends_at_255_tracks`. **`N0:` without a track
   count on an existing `.dnp` keeps its size** (it made a 16 MB image one track).
6. **CFS reads past 128 KB returned zeros.** The block tree is fusecfs's: block number
   pos/65536 as bijective base-8 digits, one per level, each BIT-REVERSED. Meatloaf walked it
   depth-first; the two agree only below 128 KB. Measured on `1.08.UPDATE.CAR` (170,709 bytes):
   copied off the 1 GB image after the fix it is byte-identical to a host reader that follows
   fusecfs.
7. **CFS write support**: create, `@:` overwrite, scratch, rename, `MD`, `RD`, through
   `HDDMStream`/`HDDMFile`, so DOS `SAVE`, `S:`, `R:`, `MD`, `RD`, the console and WebDAV reach it.
   Procedures from fusecfs 2.0.4 (the CFS spec leaves them open): active usage bitmap
   (root-pointer BITMAP bit), MSB-first, data from group offset 128; four-column data interleave;
   scratch = free attribute + free sectors (nothing goes to the deleted-files directory; the
   partition directory and backup are never written). New entries stay CLOSED=0 until `close()`;
   a failed write frees everything it took. Free blocks are counted from the active bitmap.

## Verification

- Native: `test_hdd_write` 11/11, mutation-checked (bitmap bit order 9 fail, tree slot order 1,
  interleave 6); `test_dos_parse` 39/39; `test_disk_write` 155 (150 + 5 skips); `test_rel_p00`
  16/16.
- Partitions on a `.hdd` (`twoparts.hdd`, two CFS partitions built on the host, one file written
  into each by name): `$=P` lists ONE and TWO; `CP2` 02 PARTITION SELECTED,02; `G-P` follows the
  selection; `$` lists INTWO then, after `CP1`, INONE with 4089 blocks free (exact); the console
  `partition` command agrees.
- Hardware: `cp -r` of 1947 files into a 16 MB `.hdd` until it was full (each failed write rolled
  back), `rm -r` of the rest, two C64 OS boots from it; from BASIC on device 12: `SAVE`, `LOAD`
  and `RUN` back, `S:` scratches, `MD:` 00, `MD:` again 63, `RD:` 01 FILES SCRATCHED.

## Not verified

- C64 OS saving a setting into the `.hdd` (its own keyboard/mouse can't be driven over the
  Ultimate's REST API).
- REL files on CFS, links, creating/formatting CFS partitions (out of scope).
- A D1M/D2M: the 1.08 tree (1.84 MB) does not fit either.
- Device 30 awake; a boot without clearing a stale REU session (C64 OS behaviour, not Meatloaf's).
