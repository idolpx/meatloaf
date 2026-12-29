# DreamLoad

**Status:** Fixed on branch `fix/dreamload-loader`, merged into combined branch `fix/all-protocols` (2026-12-25; originally based on `9f89f6f8`, before PR #113). Hardware-tested with 69 positions during the loader loop; commit `ca2e489d`, 2026-12-22. Re-verified on `fix/all-protocols` 2026-12-25 (69 Positions front-end).
**Family:** software session loader (block server) | **Source:** `lib/bus/iec/protocol/dreamload.cpp` | **Branch:** `fix/dreamload-loader` (merged into `fix/all-protocols`)

## Detection

- Variants `IEC_FLV_DREAMLOAD` (1) and `IEC_FLV_DREAMLOAD_OLD` (2), family `IEC_FP_DREAMLOAD` (11).
- CRC table entry: `0x2e69` -> `IEC_FLV_DREAMLOAD`.
- Handler table row: M-E address `0x0700` -> `IEC_FLV_DREAMLOAD`.
- The new/old protocol split is made at run time, not from the CRC: the computer uploads a 1024-byte final drive-code block over the fast protocol; the loader XORs it and treats `0xAC` or `0xDC` as the old protocol (ATN-strobed commands).
- Detection is in `lib/bus/iec/fastload.cpp`; the family is enabled in `IECFileDevice::begin()`.

## Protocol and implementation

- Session owner and block server. After the M-E it waits for CLK high, receives and discards 1024 bytes of final drive code, then loops on job codes (track, sector).
- Job codes:
  - track `0`, sector `0`: end the session.
  - track `0`, sector `1`: send the first block of the current directory (Meatloaf reads D64 18/1 through `epyxReadSector`).
  - track `0`, sector `2`: "go idle", do nothing.
  - any other track: `epyxReadSector(track, sector)`, then send the block.
- Block reply: status byte `0` (no error), 256 data bytes, then an XOR checksum over the 256 bytes.
- New receive protocol: one bit per CLK edge, most significant first, DATA read after the edge (the branch adds a 3 us sample delay); the assembled byte is inverted.
- Old receive protocol (`receiveDreamloadByteOld`, added on the branch): ATN is the strobe and CLK/DATA carry two data bits each way. First ATN low: CLK=bit7, DATA=bit5; ATN high: CLK=bit6, DATA=bit4; then the same pair pattern for bits 3/1 and 2/0. Low on the bus means 1.
- Transmit protocol: two bits per ATN transition; CLK carries the low bit, DATA the next one; value is inverted so high means 0. No absolute timing in either direction.
- DreamLoad is polled rather than using a CLK interrupt, although sd2iec refuses to build it without one. The rationale in the source: this layer's loader owns the bus outright and reads the next job code only after finishing the previous block, so the job-code wait is the idle loop and polling catches every edge an ISR would. If a job code is ever missed while the drive is busy, an ISR on CLK for the session is the fix.
- `receiveDreamloadByte`, `transmitDreamloadByte` and `receiveDreamloadByteOld` are `RAMFUNC`; `dreamloadWait`, `dreamloadSendBlock` and `runDreamloadLoader` are in flash.
- On exit the loader releases CLK/DATA, restores the ATN interrupt and calls `atnRequest()` if ATN is asserted.

## Current state and history

- Original port from sd2iec's `fl-dreamload.c` and its AVR assembly; later updated to implement the session instead of staying detection-only.
- Fix branch `fix/dreamload-loader`:
  - Commit `ca2e489d` (`fix: make DreamLoad loader serve old-protocol jobs reliably`, 2026-12-22):
    - Sample DATA 3 us after each CLK (or ATN) edge in `receiveDreamloadByte`, avoiding race conditions from line ramp times.
    - Add `receiveDreamloadByteOld` and choose it for both track and sector bytes when the stage-code XOR is `0xAC`/`0xDC`.
    - Debounce the RESET-pin abort in `dreamloadWait` (recheck after 10 us) so a noisy/floating RESET input does not end the session.
    - Feed the interrupt watchdog only while interrupts are off (`!haveInterrupts`), so the job-code wait (run with interrupts on) cannot leave ticks disabled.
    - Break out of the 1024-byte receive loop immediately when a byte receive fails, instead of continuing with `ok` false.
    - Commit message: "This lets DreamLoad programs such as 69 positions load and run."
  - Commit `d014f07b` (`docs: ban AI attribution in commit messages`) only adds the commit-message rule to `AGENTS.md`; it is not part of the loader.
- Test evidence: `/tmp/meatloaf_serial_next.log` shows `startFastLoader(): M-E address[0700] crc[2E69] - dreamload` followed by many `dreamload: job <track>/<sector>` lines (the job trace was temporary and is not in the committed source).
- `/tmp/69pos/69pos.prg` is a local copy of the 69 positions program used for testing.
- The branch was merged into `fix/all-protocols` on 2026-12-25; its base is `9f89f6f8`, so `git diff main..fix/dreamload-loader` includes unrelated reverse changes from later `main` commits.
- Re-verified on `fix/all-protocols` on 2026-12-25 with `/sd/loaders/dreamload/69pos_s1.d64`: 69 Positions reached its front-end with no new source changes (log `/tmp/runs/dreamload_69pos_d64f.log`, screenshots `/tmp/runs/69pos_*.png`, temporary).

## Known issues, fixes tried, and next steps

- Tried and fixed: DATA sampled too early after edges; old protocol jobs mis-decoded; RESET debounce; watchdog feed disabling interrupts in the idle job wait; receive loop not stopping on failure.
- Remaining risk: the polled job-code receiver depends on the loader being idle when the computer sends a code. If a real title sends a job while the drive is still serving a block, a CLK interrupt will be needed.
- Directory job `0/1` assumes a D64 first directory block at 18/1. A 1571/1581 or CMD image with another directory layout is not handled.
- Disk change has not been verified in the recorded runs.
- Next: rebase onto current `main`, re-test 69 positions (D64/D81) and other DreamLoad images (`Cauldron`, `8bitgrdn`, `chorus_*`), then merge.

## Test media and references

- `/sd/loaders/dreamload`: `69pos_s1.d64`, `69pos_s2.d64`, `69pos.d81`, `Cauldron.d64`, `8bitgrdn.d64`, `Breakpoint2008-Invitation.d64`, `chorus_perfect_pixels_side1.d64`, `chorus_perfect_pixels_side2.d64`, `chorus_deep_90.d64`.
- sd2iec: `doc/dreamload.txt`, `src/fl-dreamload.c`.
- Meatloaf notes: `AGENTS.md` entries on DreamLoad's design and the CLK-interrupt limitation.
