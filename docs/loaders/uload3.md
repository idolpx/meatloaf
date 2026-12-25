# ULoad Model 3

**Status:** Fixed on branch `fix/uload3-loader`, merged into combined branch `fix/all-protocols` (2026-12-25; originally based on `9f89f6f8`, before PR #113). Hardware-tested against Ultima III Gold during the loader loop; commit `b2d7e1fc`, 2026-12-21.
**Family:** software session loader (block chain) | **Source:** `lib/bus/iec/protocol/uload3.cpp` | **Branch:** `fix/uload3-loader` (merged into `fix/all-protocols`)

## Detection

- Variant `IEC_FLV_ULOAD3` (7), family `IEC_FP_ULOAD3` (12).
- CRC table entry: `0xdd81` -> `IEC_FLV_ULOAD3`.
- Handler table row: M-E address `0x0336` -> `IEC_FLV_ULOAD3`.
- Detection is in `lib/bus/iec/fastload.cpp`; the family is enabled in `IECFileDevice::begin()`.

## Protocol and implementation

- Session owner. It receives a command byte and serves raw block chains through `epyxReadSector()` / `epyxWriteSector()`.
- Commands:
  - `1`: load — receive track and sector, walk the chain and send it.
  - `2`: save — receive track and sector, receive the chain and write it.
  - `$`: directory chain (on `main` this is refused with `0xFF`; the branch serves D64 18/1).
  - Anything else sends `0xFF`.
- Chain format: each block goes out as a count byte then that many data bytes, followed by the block's data starting at `m_buffer[2]`. Count is 254 for a full block, or the block's own last-used byte minus one for the final block; a count of 0 ends the chain. On save the first block's two load-address bytes are sent by the drive, not received.
- Low-level byte protocol (shared with ELoad1):
  - Two bits per step, least-significant bit first; CLK carries the even bits, DATA the odd ones.
  - Send cadence: sample points 14, 22, 30, 38 us after the handshake, release at 48 us.
  - Receive cadence: samples at 14, 24, 38, 48 us, then wait to 68 us.
  - Handshake: pull CLK low, wait DATA low, release CLK, wait DATA high; ATN or RESET aborts.
  - The receive path inverts the assembled byte. The transmit path in `uload3.cpp` on `main` also inverts (`v = ~value`), which the fix branch changes (see below): sd2iec's protocol document says transmitted bits are sent without inversion.
- `uload3Handshake`, `receiveULoad3Byte` and `transmitULoad3Byte` are `RAMFUNC` and shared with ELoad1 through the same compilation block.
- Waits feed the watchdog (`interrupts(); noInterrupts(); timer_reset()`), so a stopped computer cannot hold the IEC task forever.
- On exit the loader releases CLK/DATA, restores the ATN interrupt and calls `atnRequest()` if ATN is asserted.

## Current state and history

- Ported from sd2iec's `fl-ulm3.c`, with timing from its AVR assembly (`avr/fastloader-ll.S`, `uload3_get_byte` / `uload3_send_byte`), in the August 2026 loader framework.
- Fix branch `fix/uload3-loader`:
  - Commit `b2d7e1fc` (`Fix ULoad3 send polarity and directory command for Ultima III Gold`, 2026-12-21):
    - `transmitULoad3Byte()` changed `uint8_t v = ~value;` to `uint8_t v = value;`. The old code inverted every transmitted bit, so the C64 decoded complemented bytes. The commit message records that Ultima III Gold hung right after drive detection because of it.
    - `runULoad3Loader()` now handles command `'$'` by calling `uload3TransferChain(18, 1, false)` — the first directory block of a D64 — instead of answering `0xFF`.
  - Commit `7953e32d` on the same branch (`feat: add matrix-level input method for keyboard and joystick events in C64 API`) only edits `.claude/skills/commodore64-debugging/SKILL.md`; it is unrelated tooling and should not be part of a loader merge.
- Test log `/tmp/meatloaf_serial_final.log` ends with `startFastLoader(): M-E address[0336] crc[DD81] - uload3` for `Ultima III Gold.d64` (capture stopped 2026-12-21 23:31:48, just before the fix commit).
- The branch was merged into `fix/all-protocols` on 2026-12-25. Because its base is `9f89f6f8`, `git diff main..fix/uload3-loader` also shows reverse changes from later `main` commits; the real work is only `b2d7e1fc` (+ the unrelated skill commit).

## Known issues, fixes tried, and next steps

- Tried and fixed: inverted transmit bits; `$` directory command refused.
- The `$` fix hardcodes D64 track 18 sector 1. It is right for `Ultima III Gold.d64`, but not for a D71/D81 or a disk whose directory starts elsewhere. Nothing in the protocol layer can supply the current media's first directory block yet.
- `main`'s header comment still says both directions invert, which contradicts the branch fix and sd2iec's `uloadm3.txt`; update the comment when the branch is merged.
- ELoad1 shares `transmitULoad3Byte`, so ELoad1 has the same polarity bug on `main` until this branch (or the same two-line fix) reaches it. Keep that in mind when working on ELoad1.
- Next: rebase onto current `main`, drop the unrelated skill commit (or keep it separate), fix the header comment, and re-test Ultima III Gold plus a save if possible.

## Test media and references

- `/sd/loaders/uload3/Ultima III Gold.d64`.
- sd2iec: `doc/uloadm3.txt`, `src/fl-ulm3.c`, AVR timing `avr/fastloader-ll.S`.
- Meatloaf notes: `AGENTS.md` entries on ULoad3's refused `$` command (pre-branch behaviour) and the shared ULoad3/ELoad1 timing.
