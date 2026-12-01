# IDE64 CFS (.hdd): REL files, links, partition admin - findings (2026-11-30)

Spec `docs/superpowers/specs/2026-11-30-cfs-rel-links-partitions-design.md`, plan
`docs/superpowers/plans/2026-11-30-cfs-rel-links-partitions.md`. Board fujiloaf-rev0, C64 Ultimate.

## Done

- **REL**: `OPEN …,"NAME,L,<len>"`, binary `P`, records in the block tree (spec: FILETYPE `%010`,
  3-byte size, record length at `$13`). `HDDRelStorage` under `RELMStream`. A hole reads `$FF` at a
  record start and `$00` elsewhere; a NEWLY ALLOCATED data sector starts with that pattern, or a
  record sharing it with a written one would read `$00` instead of empty (found by a test). Growing
  raises the size only (holes), refused with 72 past the partition's free space.
- **Links**, transparent: a LNK sector holds a PETSCII path, relative to the link's directory
  (`/` = partition root). Followed in the middle of a path and at the end (depth 8, a loop is not
  found); delete/rename act on the link. `LINK:name=target` (DOS; excluded from CBM `L`) and
  console `ln TARGET NAME` (`MFile::makeLink`, 31 elsewhere).
- **Partition admin** (`CfsAdmin`, on the raw image; `Ide64Dos::cmdPartitionAdmin`):
  `partition:create,<name>[,cfs|geos][,<MB>]` (first fit, else the image grows; GEOS = reserved
  type-2 space only), `delete,<n>…`, `default,<n>`, `pack` (moves partitions down, rewrites every
  absolute pointer in a moved CFS partition, truncates a local image); `N0:`/`MD:` of a `.hdd`
  name makes an empty image. An image with no CFS partition parses with nothing selected and its
  root opens (lists the table), so a new image can be entered and partitioned.

## Found on the way

- **A partition's `@End` pointer is EXCLUSIVE** - fusecfs tests `sector < end`, and on real images
  the backup partition directory sits exactly at the last partition's end (`c64os.hdd`: end
  2046239 = backup; fusecfs's `ide.hdd`: end 16383 = backup, the bitmap marking 16382 free and
  16383 used). Meatloaf treated it as inclusive in the allocator, `freeSector`, the free-block walk
  and the registry's partition size. The allocator now never passes `@End` whatever the bitmap
  says (`test_alloc_never_passes_partition_end`, mutation-checked).
- **`@Last disk sector` is the sector COUNT** (backup + 1), as AGENTS.md recorded; my host
  generator and test fixture had both off by one. Fixed, and the two images it made earlier
  (`/sd/c64os/c64os108.hdd`, `twoparts.hdd`) were patched (end +1, count +1) and re-uploaded.

## Verification

- Native `test_hdd_write` 30/30: REL (3), links (6), admin (9: new image, create grow/gap/GEOS/72,
  default, delete, pack identical incl. deep tree + subdirectories + link + 20 files, pack barrier),
  end bound. Mutation-checked: allocator end bound, pack subtree links, pack directory next pointer.
- Hardware (device 12): BASIC REL on `c64os108.hdd` - 10 records written, 7/3/10 read back, `P` past
  the end `50 RECORD NOT PRESENT`. `LINK:lk=c64os` 00, again 63; `LOAD"LK",12` loads the C64OS
  booter; `LINK:osl=os` + `CD:OSL` lists OS. `MD:new.hdd`, create a/b (2 MB) and g (GEOS, 1 MB):
  `$=P` lists A, B as CFS and G as GEOS, file 5,244,416 bytes = 10243 sectors exactly; a file copied
  into b; `delete,1` + `pack`: 3,147,264 bytes (4096 sectors fewer), `CP1` selects b and the file
  reads back.

## Not verified

- A real IDE64 (or IDEDOS in VICE) reading images Meatloaf created or packed; fusecfs could not be
  run here (Windows/FUSE build).
- GEOS partition contents (reserved only - waiting for an image).
- Pack of a large partition on SD (sector-by-sector copy: minutes per MB range on the board).
