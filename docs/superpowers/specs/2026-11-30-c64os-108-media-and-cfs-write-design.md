# C64 OS 1.08 on CMD/DNP media, 1.08 images, and IDE64 CFS write support - design

## Intent

C64 OS 1.08 boots from every Meatloaf medium that real hardware boots it from - CMD HD (`.dhd`),
CMD FD (`.d1m/.d2m/.d4m`), a plain `.dnp`, and the IDE64 CFS `.hdd` (done 2026-11-30, read-only) -
and C64 OS can save to the `.hdd` (settings, setup, files), as it can on a real IDE64.

## Work, in order

1. **Partitions list and change on DHD, FD and `.hdd`.**
   - `LOAD"$=P"` lists partitions again. Regression from the 2026-11-30 `$0` fix: a local
     `$=...` request is cleared into a plain listing. It hits `.hdd` too (the 2026-11-30 "partition
     list" on the `.hdd` was really its root directory). Native test in `test_dos_parse`;
     hardware check on a DHD, a D1M and a `.hdd`.
   - `G-P` on a `.hdd` answers the CFS partition's record (number, type, name, start, size) in
     the CMD layout, instead of 31; C64 OS and other software ask for it. The CMD record layout
     is reused; CFS-specific values are recorded in findings.
   - `CP<n>` / `C<shift-P>` on a `.hdd` are already implemented; they are verified on a
     MULTI-partition `.hdd` (one on the SD card if there is one, otherwise one made for the
     test), together with `$=P`, `G-P` and the console `partition` command.
2. **CMD and DNP identify as CMD for C64 OS 1.08.** 1.08's `IEC.LIB.R` identifies a CMD drive by
   `M-R $FEA4` = `HD`/`FD`/`RD`/`RL` (no `X?` any more). `CmdHdDos` answers `HD` (DHD) or `FD`
   (D1M/D2M/D4M); a plain `.dnp` answers `HD` (decided: a DNP is a CMD native partition; C64 OS
   then uses the partition/path commands Meatloaf already answers for a DNP). Same mechanism as
   the IDE64 identity (`memoryIdentity()` + `overlayMemoryIdentity()`, generalised to an address).
   Real CMD ROM bytes beyond the two letters are not reproduced.
3. **1.08 media images, made by copying the installed tree out of the `.hdd`** (decided over
   running the 1.08 updater on the old install). Adds `cp -r` to the console (recursive MFile
   copy; reads each listing whole before descending, as `rm -r` must). Produces, under
   `/sd/c64os/`: `c64os108.dnp`, `c64os108.dhd` (one native partition named `SYSTEMOS`, as the 2026-11-29 DHD), and a `.d4m` if the tree fits
   (D1M/D2M are too small for the whole tree; measured before deciding). Each must boot to the
   desktop twice on the Ultimate. *Builder's call:* each image is tested mounted on device 12,
   the device the copied install was set up for (and a real CMD HD's default); if C64 OS's
   copied settings name the device anywhere, that is recorded rather than edited.
4. **CFS write support** (decided: full, within existing partitions): create a file, overwrite
   (`@:`), append-free sequential write, scratch, rename, make and remove directories; keep the
   usage bitmaps and the partition-directory backup consistent. Through the same MStream/MFile
   paths the D64 family uses, so DOS `SAVE`, `OPEN ,W`, `S:`, `R:`, `MD`, `RD`, the console
   commands and WebDAV all reach it.

## CFS write - what is decided

- **Reference:** the CFS 0.11 spec (singularcrew.hu/idedos/cfs.html) for layout; **fusecfs 2.0.4**
  (the reference implementation linked in `hdd.h`) for every procedure the spec leaves open:
  allocation order, tree growth, the BITMAP selector bit and the two bitmap sectors per 4096-sector
  group, the deleted-files directory (15 entries, AGE in the NEXTS bits, A-N renaming), timestamps,
  the commit order of partition directory and backup. Where fusecfs and the spec disagree, fusecfs
  wins and the finding is recorded.
- **Known traps already established on the read side (do not undo):** file data is stored as
  four interleaved 128-byte columns per data sector (the spec says nothing; read side proves it);
  the boot sector's DP is byte $03; the NEXTS / SLICE bits of a pointer must be preserved
  whenever the pointer itself is rewritten.
- **Commit discipline:** an entry is created with CLOSED=0 and closed (size, timestamp,
  CLOSED=1) at `close()`, as the spec requires; a write that fails releases every block it claimed
  and leaves the directory as it was (the D64 path's rule).
- **Free blocks** come from the bitmaps and the cached count is invalidated on every allocation
  change (`countFreeBlocks()` currently assumes read-only).
- **Out of scope:** creating, resizing or formatting partitions; REL files on CFS (a later step
  once write exists); links (LNK); GEOS partitions; CHS addressing.

## Verification

- Native: a synthetic CFS image built in memory/temp file; each operation round-trips through the
  existing READ code (the read side is hardware-proven), plus invariants: every claimed sector
  is marked used in the active bitmap, every freed one free, no sector referenced twice, directory
  NEXTS chains end in zero. Mutation-check the bitmap and NEXTS code. `test_hdd_read` hangs on
  this Mac, so the write tests live in a new suite.
- Oracle: fusecfs (built for the host if practical) reads a Meatloaf-written image back; if it
  cannot be built here, the read side plus a real C64 OS session are the oracle, and that is
  stated.
- Hardware: C64 OS on `c64os.hdd` (a COPY - never the user's original) saves settings and a file,
  survives a reboot, and boots again.

## Left to the builder

- Exact console syntax of `cp -r` (mirrors `rm -r`).
- *Builder's call:* write tests on hardware run on a copy, `/sd/c64os/c64os.write.hdd`
  (the image is 1 GB, so the copy takes minutes over SD).
- Whether `M-R` answers more than the two identity bytes.
