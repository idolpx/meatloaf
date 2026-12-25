# Maniac Mansion / Zak McKracken (MMZak)

**Status:** Fixed on branch `fix/mmzak-loader`, merged into combined branch `fix/all-protocols` (2026-12-25; originally based on `9f89f6f8`, before PR #113). Hardware-tested against Maniac Mansion and Zak McKracken during the loader loop; commits `8e9b428d` and `d1c30315`, 2026-12-21. Re-verified on `fix/all-protocols` 2026-12-25 (Maniac Mansion Side A character select).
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
- `mmzakWaitCLK`, `transmitMMZakByte` and `receiveMMZakByte` are `RAMFUNC`; `mmzakResetHeld`, `transmitMMZakError`, sector routines and `runMMZakLoader` are in flash. `mmzakWaitCLK` calls the shared filtered `isResetPinIdle()` in IRAM first and only calls the flash `mmzakResetHeld()` slow path when RESET appears low, which recovered 201 bytes of IRAM for the combined branch.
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
- Re-verified on `fix/all-protocols` on 2026-12-25 with `/sd/loaders/mmzm/Maniac-Mansion-SideA-FISS-KGAH.d64` after `W-1` and RUN: passed the cracktro with SPACE and reached the Maniac Mansion character-select screen, with no new source changes (log `/tmp/runs/mm_after_space.log`, screenshot `/tmp/runs/mm_after_s20.png`, temporary).

## Known issues, fixes tried, and next steps

- Tried and fixed: disk A's `N:` format (write protect), exact file size when directory block count is zero, `U3` startup dispatch, long pauses killing the session via RESET noise, U jumps being claimed by catch-all rows.
- Write protect is runtime-only and per drive; `m_writeProtected` is not persisted. Coordinate with `feature/vms-write-protect` (separate branch, not on `main`) before merging both.
- The write-protect checks were added across many DOS commands; each path should be re-checked for gaps (VDrive, `link:`, `partition:dump`, tape `T-I` were mentioned during review). Commit `d1c30315` followed a review, but no automated test covers these paths.
- No regression run is recorded after the branch commits in the repository; the test images and backup are the evidence trail.
- Next: rebase onto current `main`, resolve overlap with the write-protect branch, re-test Maniac Mansion Side A/B and Zak McKracken disk changes, then merge.

## Test media and references

- `/sd/loaders/mmzm`:
  - `Maniac-Mansion-SideA-FISS-KGAH.d64`
  - `Maniac-Mansion-SideB-FISS-KGAH.d64`
  - `Maniac-Mansion-SideA-FISS-KGAH.backup.d64`
  - `Zak McKracken & The Alien Mindbenders (Lucasfilm)(Disk 1 of 4)[cr esi-ss].d64` through `(Disk 4 of 4)`.
- sd2iec: `src/fl-mmzak.c`.
- Meatloaf notes: `AGENTS.md` entries on MMZak/CLK-clocked loaders and the per-drive write-protect work.
