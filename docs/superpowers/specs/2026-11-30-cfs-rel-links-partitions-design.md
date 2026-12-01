# IDE64 CFS (.hdd): REL files, links, partition admin - design

## Intent

Complete the IDE64 CFS support that landed earlier on 2026-11-30 (read, write, partitions
selectable): REL files, LNK links, and partition creation/deletion/packing plus new images, so a
`.hdd` is as manageable from Meatloaf as a CMD `.dhd`.

## Goals

1. **REL files.** `OPEN …,"NAME,L,<len>"` creates one in a `.hdd`; the binary `P` positions; reads
   and writes go through the existing record layer (`RELMStream`). CFS layout (spec): a REL entry
   is FILETYPE `%010`, type string `REL`, size in 3 bytes `$10-$12`, record length at `$13`
   (fusecfs `get/set_entry_size`). Records live in the ordinary block tree; a hole reads as `$FF`
   at a record start and `$00` elsewhere (spec), so a never-written record reads `$FF,0,0…`.
   New `HDDRelStorage` (`RELStorage`: size/readAt/writeAt/grow/writable) over the file's tree;
   `HDDMFile::createRelStream()` and `HDDMStream::relStorage()` mirror the D64 ones. A create
   whose first record cannot be grown takes its entry back (the D64 rule).
2. **Links, transparent.** A LNK entry (FILETYPE `%100`, type `LNK`) points at one sector holding
   a PETSCII path, NUL-terminated, length in `$10-$11` (fusecfs `cfs011_symlink`). The path is
   relative to the directory holding the link (spec); a leading `/` is the partition root.
   - Opening a link follows it: `LOAD`, `OPEN`, `CD`, and any path walking through it resolve
     to the target. Links to links are followed to depth 8; a loop, depth overflow, or missing
     target is `62 FILE NOT FOUND`.
   - Listings show the link itself, type `LNK`, its own size.
   - `S:` / console `rm` remove the link, never its target (fusecfs frees the link sector).
   - Creating: Meatloaf DOS command `LINK:<name>=<target path>` and console `ln <target> <name>`
     (inside a `.hdd`). The target need not exist (as a symlink); answers 63 if `<name>` exists,
     30 for a bad name, 26 on a read-only partition.
   - Links into other images or host paths are not followed (not CFS paths).
3. **Partition admin on `.hdd`** (Meatloaf commands, as for CMD images; a real IDE64 uses
   `CFSfdisk`):
   - New image: `N0:` / `MD:` with a `.hdd` name creates an empty CFS image - boot sector
     (`C64 CFS V 0.11B`, label from the name), empty partition directory, its backup in the last
     sector. Same entry points `DHDImageRegistry::createImage()` uses for `.dhd`.
   - `partition:create,<name>[,cfs|geos][,<MB>]` - CFS by default. First fit in a gap of the
     image; otherwise the file grows (the backup partition directory moves to the new last
     sector and the boot sector's `@Last disk sector` and backup pointer follow). No size = all
     free space in the image (an error if there is none). A CFS partition is formatted like the
     host generator does (both bitmaps of every 4096-sector group, deleted-files directory,
     root directory with label = name, writeable). A **GEOS partition is reserved space only**
     (type 2, contents untouched, never browsed or written) - its internal layout is the GEOS
     IDE64 driver's and is not documented; the user will provide an image later.
   - `partition:delete,<n>[,<n>…]` removes entries (table and backup); the space becomes a gap.
   - `partition:pack` moves partitions down to close gaps (data first, then the table), then
     truncates the image to the end of the last partition plus the backup sector. A partition
     not wholly inside the image is never moved and nothing is moved onto it (the DHD rule).
   - `partition:default,<n>` sets the boot sector's DP (slot) - cheap and completes the set.
   - Everything answers the CMD codes the DHD admin already uses (00 with the slot, 63, 77, 72,
     30, 26).

## Non-goals

Resizing partitions; GEOS partition contents; CHS addressing; following links across images.

## Approach

One sensible way: extend `HDDMStream`/`HDDMFile` (hdd.cpp) and `Ide64Dos`, mirroring the D64 REL
path and the DHD admin path so the drive and console code reach CFS exactly as they reach CMD
images. Rejected: a separate CFS admin tool (two code paths for the same table); emulating
`CFSfdisk` syntax (it is an interactive program, not a command language).

## Verification

- Native (`test_hdd_write`, images built by `cfs_fixture.h`, extended for multi-partition and
  empty images): REL create/position/read-back/`$FF` holes/grow and the take-back on failure;
  links: follow to file and directory, chain of 2, loop → not found, delete removes only the
  link, listing type; admin: new image is a valid empty CFS, create (gap and grow) reads back
  through the existing reader and lists in `$=P`, delete, pack keeps every moved partition's
  files byte-identical and truncates, a partition past the image end is left alone, GEOS
  reserve lists as type 2 and is not browsable. Mutation-check the pack and the hole fill.
- Hardware: BASIC REL program on a `.hdd` (create, `P`, write, read back, `50` past the end);
  `LINK:` from BASIC then `LOAD` through it and `CD` through a directory link; `MD:x.hdd`,
  `partition:create` ×2 (one GEOS), `CP` between, `$=P`, delete + pack.

## Left to the builder

- Exact `MB` rounding (whole sectors; CFS partitions need not be whole 4096-sector groups - the
  bitmap marks out-of-partition bits used).
- Where `ln` lives in the console (`VFSCommands.cpp`).
