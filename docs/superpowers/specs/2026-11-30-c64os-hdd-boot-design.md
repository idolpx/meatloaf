# C64 OS boot from an IDE64 CFS image (.hdd) - design

## Intent

Boot C64 OS from `/sd/c64os/c64os.hdd` on device #12 - the IDE64's device number, and the one C64
OS's installation on that image expects - to the C64 OS desktop, the same way the `.dnp` and DHD
boots were made to work on 2026-11-29.

## What is already known (recon, 2026-11-30, fujiloaf-rev0 + C64 Ultimate, JiffyDOS)

- Device 12 is mounted on the image; it holds C64 OS 1.08 (newer than the `.dnp`'s), one CFS
  partition named `C64OS`.
- `LOAD"C64OS",12` LISTS the partition instead of loading the file: a leading path component that
  names a partition beats a same-named file.
- The Ultimate's REU held a saved C64 OS session (`C64 OS` at REU $000000); 1.08's `REUBOOT.O`
  resumed it and crashed. Not a Meatloaf defect - a real IDE64 does the same. Cleared by hand;
  SHIFT+C=+CTRL at boot skips it.
- After its components load, C64 OS probes every drive (`M-R $FEA4/$E5C5/$A6E8/$0002`, then `UI`).
  `UI` runs `iecDrive::reset()`, which since 2026-11-29 returns the drive to the image root, so
  every later `/SETTINGS/...` open answers 62 and C64 OS falls back to BASIC.

## Goals

1. A file wins over a partition of the same name: a leading path component is a partition reference
   only if the selected partition's root has no entry of that name. Applies to IDE64 CFS and CMD
   HD/FD alike. Partition NUMBERS (`1/...`, `0/...`, `CP1`) are unchanged. (Decided by the user.)
2. `UI`/`U9` behave as on sd2iec (`doscmd.c`): answer `73` with the DOS version, change nothing.
   No DOS command (`I`, `UJ`, `U:`) returns the drive to the image root; only a bus RESET does.
3. Keep booting and fix what blocks next - most likely what device 12 identifies as. Any choice
   between identities (IDE64 vs sd2iec-like) goes back to the user with the evidence.

Done: `LOAD"C64OS",12` + `RUN` reaches the C64 OS desktop twice, device 30 asleep, screenshot taken.

## Non-goals

- Writing to `.hdd` (C64 OS setup, saving settings) - its own session.
- Managing the REU session.

## Approaches

One sensible way: the reproduce-fix loop used for the DNP boot (fix, flash, boot on the U64, read
the serial log, repeat). Emulating whole IDE64 hardware is out of scope; patching the image is
impossible (CFS is read-only here) and would hide a real-hardware incompatibility.

## Left to the builder

- Where the "is it an entry" check lives: a predicate passed to `hddResolvePartitionIn()` /
  `DHDResolvePartition()` keeps the resolver natively testable; the real check resolves
  `<container>/0/<name>` (partition 0 = the selected one) and asks `exists()`.
- `UI` sends only the status; whether `UJ` keeps the rest of its reset is unchanged.
