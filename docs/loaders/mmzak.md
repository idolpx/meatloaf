# Maniac Mansion / Zak McKracken (MMZak)

**Status:** Fixed on branch `fix/mmzak-loader`, merged into combined branch `fix/all-protocols` (2026-12-25; originally based on `9f89f6f8`, before PR #113). Hardware-tested against Maniac Mansion and Zak McKracken during the loader loop; commits `8e9b428d` and `d1c30315`, 2026-12-21. Re-verified on `fix/all-protocols` 2026-12-25: Maniac Mansion Side A and Side B ran with write protection off and neither disk image changed; Side B saving was refused by the game (`The game disk is still in the drive.`) with no image change; Zak McKracken passed its insert-Side-1 prompt, ran through the intro and swapped to `zakm4.test.d64` at the Side 2 prompt with no format command or image change. Short C64 reset pulses now end the loader session.
**Family:** software session loader (block server) | **Source:** `lib/bus/iec/protocol/mmzak.cpp` | **Branch:** `fix/mmzak-loader` (merged into `fix/all-protocols`)

## Detection

- Variant `IEC_FLV_MMZAK` (25), family `IEC_FP_MMZAK` (18).
- CRC table entry: `0x12a6` -> `IEC_FLV_MMZAK`.
- Handler table row: M-E address `0x0500` -> `IEC_FLV_MMZAK`.
- Maniac Mansion starts its loader with a `U3` command (jump to `$0500` in drive RAM), not an `M-E`; the branch adds the same handler lookup for `U3..U8` and `UC..UH` (both cases) at `$0500 + 3*n`. Only a loader this upload identified can match a `U` jump — the catch-all pass is disabled for it so the Ultraboot/Spindle `$0500` catch-all rows cannot claim it.
- Detection is in `lib/bus/iec/fastload.cpp`; the family is enabled in `IECFileDevice::begin()`.

## Protocol and implementation

- Session owner and block server, like Nippon. It uses `epyxReadSector()` / `epyxWriteSector()`.
- Opening handshake: eight long pulses on DATA (low 1285 us, high 1290 us). sd2iec is not certain the software handshake is needed because a real 1541 acknowledges with hardware, but Meatloaf keeps it rather than guess.
- After the computer releases CLK/DATA, the idle loop pulls CLK low, releases DATA and waits for the computer to pull DATA low.
- Command framing: three bytes — track, sector, command:
  - `0x30` read sector: send 256 bytes, then end marker `0x01 0x81`.
  - `0x40` write sector: receive 256 bytes, then write the sector.
  - `0x20` leave the loader.
  - anything else: send error marker `0x01 0x11`.
- `0x01` is the marker byte: a data byte equal to `0x01` is sent twice. The error marker is `0x01 0x11`; a good end is `0x01 0x81`.
- Byte transfer is handshake-clocked, two bits per CLK cycle, most significant first, with a 3 us sample delay; no absolute timing.
- `mmzakWaitCLK`, `transmitMMZakByte` and `receiveMMZakByte` are `RAMFUNC`; `transmitMMZakError`, sector routines and `runMMZakLoader` are in flash. The transfer and idle waits check the shared filtered `isResetPinIdle()` directly, so a C64 reset pulse ends the loader at once. An earlier 2 ms `mmzakResetHeld()` debounce ignored the U64's short reset pulse and left the session on the bus.
- On exit the loader releases both lines, restores the ATN interrupt and calls `atnRequest()` if ATN is asserted.

## Current state and history

- Ported from sd2iec's `fl-mmzak.c` in the August 2026 loader framework.
- Fix branch `fix/mmzak-loader`, two commits:
  - Commit `8e9b428d` (`Fix Maniac Mansion and Zak McKracken loading`, 2026-12-21):
    - Per-drive write protect (`W-1` / `W-0`, sd2iec style). Adds runtime `m_writeProtected` to `iecDrive`, `dosWriteProtected()` / `dosSetWriteProtected()` to the DOS host, implements `W-0`/`W-1` in `CbmDos::cmdSd2iec`, and refuses writes with `26,WRITE PROTECT` across format (`N:`), lock, scratch, rename, rename-header, copy, `MD`/`RD`, CMD partition admin, open-for-write, `write()`, block transfer for write and `epyxWriteSector`. This was needed because Maniac Mansion disk A executes `N:` on startup and would otherwise format the image (a backup copy exists in the test folder). The separate `feature/vms-write-protect` branch (`16370fa9`) is per-media/persistent write protect and is not part of this branch.
    - D64 zero-block file size: in `D64MStream::seekPath()`, when the directory entry has `blocks == 0` and a non-zero start track, the size is found by walking the chain (`seekFileSize(t, s)`) instead of `blocks * 254`. The boot program checksums the exact file length. (Later commit `d1c30315` keeps a truly empty file, start track 0, at size 0.)
    - Initial `U3..U8`/`UC..UH` dispatch in `IECFileDevice::isFastLoaderRequest()`.
    - RESET debounce in `mmzak.cpp` (`mmzakResetHeld()`): RESET must stay low for 2 ms on ESP (`esp_timer_get_time()`), or 20000 polling ticks on native, before the session ends. Long pauses between sector reads (title screen, cutscenes) no longer end the loader session.
  - Commit `d1c30315` (`Complete Maniac Mansion and Zak McKracken fast-loader fixes`, 2026-12-21):
    - Shared M-E/U jump handling in `IECFileDevice::isFastLoaderRequest()` through one `runLoaderAt(address, catchAll)` helper.
    - `iecFastLoadUserAddress()` added to `fastload.cpp/.h` and `IECFastLoadDetect::memExec()` gained a `catchAll` parameter: `U` jumps run only the pass for the detected variant, `M-E` runs both passes as before.
    - Empty D64 files (start track 0) stay at size 0.
    - Small cleanups in `mmzak.cpp` (remove a redundant read result variable and initializers).
- Test media: `/sd/loaders/mmzm` contains Maniac Mansion Side A/B and `SideA.backup.d64`, plus four Zak McKracken disks. The backup was made because a run before write protect executed the game's `N:` command and formatted the disk.
- The branch was merged into `fix/all-protocols` on 2026-12-25; its base is `9f89f6f8`, so `git diff main..fix/mmzak-loader` shows unrelated reverse changes from later `main` commits. Note that the branch's diff also appears to revert PR #113 files for that reason; only the two commits above are its work.
- Earlier `fix/all-protocols` verification on 2026-12-25 (with `W-1`) passed the cracktro with SPACE and reached the Maniac Mansion character-select screen (log `/tmp/runs/mm_after_space.log`, screenshot `/tmp/runs/mm_after_s20.png`, temporary).
- On `fix/all-protocols` on 2026-12-25:
  - Removed the 2 ms `mmzakResetHeld()` debounce and its declaration (commit `cb3a529c`). The extra debounce ignored short U64 reset pulses: the loader stayed active, the drive `reset()` calls did not run, and the next boot was stuck on the bus. With the change, a U64 reset logs `iecDrive::reset(#8..#15,#30)` and ends the session.
  - Decoded the Maniac Mansion format check. The FISS cracktro at `$080D` copies the payload from `$08AE` down to `$0801`, sums it up to the loaded end pointer, and requires the sum to be `$C2` and the KERNAL load/verify flag `$9D` to be 0. On failure it opens command channel 15 and sends `N: ` (format). The D64 zero-block size walk makes `MANIAC MANSION` load all 7,821 bytes and `MM1` all 38,718 bytes; the computed sum is `$C2`. Tested after a clean reset with write protection off (no `W-0` or `W-1`) and the other IEC devices active: reached character select, pressed START, swapped to Side B with `cd`, and reached the mansion intro. The serial log had no `N:`/`cmdNew`, and both Side A and Side B SHA-256 hashes were unchanged.
  - Mapped the Zak images. The insert-Side-1 prompt compares the first byte of track 1 sector 0 with `'1'` (`$31`): `zakm3.d64` has `$31` (Side 1), `zakm4.d64` has `$32` (Side 2), `zakm1.d64` is the Boot Disk (`$01`), and `zakm2.d64` ("FILES ZAK MCKRAK", `$5A`) does not have the `'1'` byte and is not accepted (inferred from the side check; not hardware-tested). Swapping drive 8 to `zakm3.d64` (with `use 8` and `cd`, or `mount 8 /sd/loaders/mmzm/zakm3.d64`) and pressing joystick fire on port 1 advances to the Lucasfilm intro. `cd` alone changes only the console path; run `use 8` first so the drive follows the new image. Tested from a clean reset by both swap paths, with no format command and no image change.
  - Tested Maniac Mansion Side B saving with backup and test copies. Booted Side A from `Maniac-Mansion-SideA-FISS-KGAH.backup.d64`, selected two kids, skipped the intro with F7, swapped to `Maniac-Mansion-SideB-FISS-KGAH.test.d64`, and reached gameplay. F2 (Shift then F1) opened room 50 with "Put in a save-load game disk." Choosing SAVE THIS GAME with Side B inserted showed "The game disk is still in the drive." The serial log had no `N:`/format command, and the Side B test copy, original and backup were unchanged. Side B is a game side (T1/S0 first byte `'2'`), so the game refuses to save to it and a separate formatted save-load disk is required. The MMZak `0x40` write path is still not hardware-tested.
  - Tested the Zak McKracken Side 2 swap with full test copies. Booted `zakm1.test.d64`, pressed SPACE at the cracktro, mounted `zakm3.test.d64` at the Side 1 prompt, and pressed joystick fire on port 1. Advanced the Lucasfilm intro, newspaper scenes, title/credits and dream with joystick fire on port 1 until "Put in side 2 and push joystick button.", mounted `zakm4.test.d64`, and pressed joystick fire on port 1. The game continued to the post-dream scene ("I should make a drawing of that map I saw."). The serial log had no `N:`/format command, and the test copies and originals were unchanged.

## Known issues, fixes tried, and next steps

- Tried and fixed: disk A's `N:` format (write protection and the zero-block file size that makes the cracktro check pass), `U3` startup dispatch, long pauses killing the session, U jumps being claimed by catch-all rows, and the 2 ms reset debounce that ignored short reset pulses.
- Maniac Mansion no longer needs `W-1` to pass its check; keep `W-1`/`W-0` for saving to a separate save-load disk and general write protection. Saving to the Side B game disk is refused by the game before any write. Write protect is runtime-only and per drive; `m_writeProtected` is not persisted. Coordinate with `feature/vms-write-protect` (separate branch, not on `main`) before merging both.
- The write-protect checks were added across many DOS commands; each path should be re-checked for gaps (VDrive, `link:`, `partition:dump`, tape `T-I` were mentioned during review). Commit `d1c30315` followed a review, but no automated test covers these paths.
- Side B saving and the Zak Side 2 swap are now tested (see above). Side B cannot be used as a save disk; the next hardware test for write support is saving and loading with a separate formatted save-load disk (to exercise the `0x40` write sector and the save-disk tag/writes on tracks 1, 5, 6 and 7), with write protection off. Then rebase onto current `main`, resolve overlap with the write-protect branch, and merge.

## Test media and references

- `/sd/loaders/mmzm`:
  - `Maniac-Mansion-SideA-FISS-KGAH.d64` (Side 1, T1/S0 starts `31 0A`) and `Maniac-Mansion-SideA-FISS-KGAH.backup.d64` — both SHA-256 `2082ebfaae5e44360cae61f6f1787750bca6ded258b075337f701d2c8afc3da8`
  - `Maniac-Mansion-SideB-FISS-KGAH.d64` (Side 2, T1/S0 starts `32 01`), `.backup.d64` and `.test.d64` — all SHA-256 `da6278c0f5c8c12bac9356433061876dd797c760167429e940bef4300efe3dc6`
  - `zakm1.d64` — Boot Disk (T1/S0 starts `01 0A`) and `zakm1.test.d64` — both SHA-256 `18dc78637200121ca9e492b66baf276b7ec87e454a3886d75762ca985e4c5c9b`
  - `zakm3.d64` — Game Disk Side 1 (T1/S0 starts `31 0A`) and `zakm3.test.d64` — both SHA-256 `34f51b28200c134ef4e1435ad77771c02d39fff8da358e2f26111f852ab5ee88`. An earlier `zakm3.test.d64` was truncated (139,264 bytes); it was replaced with the full copy and the final test repeated.
  - `zakm4.d64` — Game Disk Side 2 (T1/S0 starts `32 01`), `.backup.d64` and `.test.d64` — all SHA-256 `ad93cc9bc3dddf01f651b584f120e0957df4ad0339ce2898e8999c6a0ee8a76f`
  - `zakm2.d64` — "FILES ZAK MCKRAK" (T1/S0 starts `5A C3`); not Side 1 (inferred from T1/S0; not hardware-tested).
  - All `.test.d64` and `.backup.d64` files are full 174,848-byte copies; hashes above were verified on the board after the tests.
  - The four Zak images are from the ESI four-disk set; the game sides are `zakm3.d64` and `zakm4.d64`, not the two lowest-numbered files.
- sd2iec: `src/fl-mmzak.c`.
- Meatloaf notes: `AGENTS.md` entries on MMZak/CLK-clocked loaders and the per-drive write-protect work.
