# C64 OS boot from an IDE64 CFS image - findings (2026-11-30)

Board fujiloaf-rev0, C64 Ultimate (JiffyDOS, 2 MB REU), device 12 on `/sd/c64os/c64os.hdd`
(C64 OS 1.08, one CFS partition `C64OS`), device 30 asleep. Spec
`docs/superpowers/specs/2026-11-30-c64os-hdd-boot-design.md`.

**Result:** `LOAD"C64OS",12` + `RUN` boots to the File Manager desktop, twice in a row
(`c64os-hdd-desktop.png`). The device list shows `12 IDE64`.

## Blockers, in the order the boot hit them

1. **`LOAD"C64OS"` listed the partition.** The installer names the partition `C64OS` and puts
   `C64OS` at its root; a leading path component that named a partition beat the file. Now a
   file (or directory) in the selected partition's root wins (`hddResolvePartitionIn()` /
   `DHDResolvePartition()` take an `isEntry` predicate; the firmware's checks
   `<container>/0/<name>`). Applies to CMD HD/FD too. Partition numbers are unchanged.
2. **Stale REU session (not Meatloaf).** C64 OS 1.08's `REUBOOT.O` reads REU $000000; `C64 OS`
   there means "resume the saved session" (`jmp ($090C)`, nothing else loaded). C64 OS writes
   that session during every boot, including the failed ones, so a broken boot leaves a broken
   session that the next boot resumes - a garbage screen. Clear it (6 zero bytes stashed to REU
   0) or hold SHIFT+C=+CTRL. A real IDE64 behaves the same.
3. **`UI` reset the drive to the image root.** C64 OS probes every drive with `M-R` and `UI`;
   `UI` ran `iecDrive::reset()`, whose 2026-11-29 return-to-root moved device 12 out of `//OS`
   (`MODULES.T` 62). `UI`/`U9` now answer `73` only, as sd2iec does; `I`/`UJ` reset without
   moving (`iecDrive::dosReset()`); only a bus RESET returns to the root.
4. **Device 12 was a "plain" drive.** C64 OS 1.08's `IEC.LIB.R` no longer sends `X?`: it checks
   `M-R $FEA4` (HD/FD/RD/RL = CMD), `$E5C5` (1541/1571), `$A6E8` (1581), `$0002` = `E6` (IDE64,
   $87), then the `UI` reply's text (`SD`=SD2IEC, `U64IEC`, `PI`=Pi1541, `VI`=VICE). Anything
   else gets no paths. On a CFS image `M-R` now overlays `IDE64` at $0000
   (`Ide64Dos::memoryIdentity()`, `overlayMemoryIdentity()`), so `$0002` reads `E6` as on the
   real cartridge. C64 OS's `IDE64.R` checks for the cartridge (`IDE` at $DE60) and does
   nothing without it. Decided by the user over answering `UI` with an SD2IEC banner.
5. **`KBD.C64` was not found, twice over.** `.c64` is in the P00 decoder's extension list, so
   the driver became a P00 container: (a) `MFSOwner::File()` built the container's source as
   `.../c64os.hdd/os/drivers` and then OVERWROTE its pathInStream (`os/drivers`) with the entry
   name, so the lookup happened at the image root - now appended; (b) the P00 decoder never
   checked the `C64File` signature and would have dropped 26 bytes - a file without it is now
   served whole.

## Verification

- Hardware: two consecutive boots to the desktop; `UI` 73 and `I0` 00 leave the drive in
  `OS`; `LOAD"C64OS"` loads the PRG, `$=P` still lists the partition; `M-R $0002` = `E6` on
  the `.hdd`; `KBD.C64` reads 567 bytes (the CFS size).
- Native: `test_dos_parse` 37/37 (overlay), `test_rel_p00` 16/16 (header-less `.c64`),
  `test_disk_write` 149/154 + 5 skips. `test_resolve_entry_beats_partition_name` is written
  but NOT run: `test_hdd_read`'s binary sits in uninterruptible wait (`UE`) on this Mac, as
  AGENTS.md records; the behaviour is hardware-verified only.

## Not verified / open

- A boot with device 30 awake.
- CMD HD/FD images under C64 OS 1.08 (`M-R $FEA4` is not answered with `HD`/`FD` yet), and a
  `.dnp` under 1.08 (no `X?` any more, so it would be a plain drive).
- Anything C64 OS writes: `.hdd` is read-only in Meatloaf.
- `LOAD"$=P"` shows the partition type column as `PRG` when `extension_types` is 0 (the
  partition entries are not CBM entries to that setting).
