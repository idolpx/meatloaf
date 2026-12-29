# Turbodisk

**Status:** Implemented on `main`; no dedicated fix branch. Not hardware-verified (as of 2026-12-25).
**Family:** software session loader (block-streamed through `handleFastLoadProtocols()`) | **Source:** `lib/bus/iec/protocol/turbodisk.cpp` | **Branch:** n/a

## Detection

- Variant `IEC_FLV_TURBODISK` (3), family `IEC_FP_TURBODISK` (10).
- CRC table entry: `0x9c9f` -> `IEC_FLV_TURBODISK`.
- Handler table row: M-E address `0x0303` -> `IEC_FLV_TURBODISK`.
- Detection is in `lib/bus/iec/fastload.cpp`; the family is enabled in `IECFileDevice::begin()`.

## Protocol and implementation

- The M-E command carries the file name: length byte at `cmd[9]`, name from `cmd[10]`.
- `startTurbodiskLoad()` pulls CLK low ("not ready"), opens the named file on channel 0 through `listen(0xF0)` / `write(...)` / `unlisten()`, sets the per-device flag `S_TURBODISK_FIRST`, and calls `fastLoadRequest(IEC_FP_TURBODISK, IEC_FL_PROT_LOAD)`.
- Unlike the other classic loaders, Turbodisk is driven by `handleFastLoadProtocols()` in `IECBusHandler.cpp`, which calls `transmitTurbodiskBlock()` once per pass. The bus is therefore held for one block, not the whole file.
- The drive clocks the transfer; the receiver samples CLK and DATA at fixed times, two bits per pair, most-significant pair first.
- Single-byte form (`transmitTurbodiskByte`): pairs at 31, 60, 89, 118 us; end at 147 us, releasing CLK low and DATA high, then 5 us tail.
- Block form (`transmitTurbodiskBuffer`): one handshake, then pairs at 43 us, +29 us between pairs, +51 us from the last pair of one byte to the first pair of the next; after the last pair the code waits one gap and then 5 us with CLK low and DATA high.
- Each block starts with a status byte: `1` means more blocks follow, `0` means this is the final block.
- The first block sends the two load-address bytes first (from the start of the block) and then the remaining data; the loader clears `S_TURBODISK_FIRST` after that.
- Full blocks are streamed with `transmitTurbodiskBuffer(..., 254)`. A final block is sent byte by byte, preceded by count `n+1` (one more than the data bytes that follow).
- Handshake: wait DATA low, release CLK high, wait DATA high. Any wait aborts if ATN is asserted.
- If `transmitTurbodiskBlock()` returns false, `handleFastLoadProtocols()` releases CLK/DATA and closes the file with `listen(0xE0)` / `unlisten()`.
- All timing and block routines are `RAMFUNC` (`waitTurbodiskHandshake`, `transmitTurbodiskByte`, `transmitTurbodiskBuffer`, `transmitTurbodiskBlock`); `startTurbodiskLoad()` is in flash.

## Current state and history

- Ported from sd2iec's `fl-turbodisk.c` and its `turbodisk_byte_def`/`turbodisk_buffer` timing (100 ns units converted to microseconds). Added in the August 2026 fast-loader framework.
- PR #113 (merged into `main` on 2026-12-24) touched `turbodisk.cpp` only in the shared fast-loader dispatch for the `*_SLEEP` variants; it did not change the Turbodisk protocol.
- Exact first-block behaviour is an unresolved judgement call (see below). No loader-specific fix has been written yet.

## Known issues, fixes tried, and next steps

- **First block length is a guess.** sd2iec sends the two load-address bytes on their own and then still streams 254 bytes from the same 254-byte sector buffer starting two bytes further in, so its last two bytes come from outside the file. Meatloaf takes the other reading: it reads 256 bytes for the first block, sends two address bytes and then 254 data bytes. If a Turbodisk load is correct through byte 253 and corrupt from byte 254, the fix is the one constant in `transmitTurbodiskBlock()`.
- **Empty final block is untested.** A file whose size is 2 + a multiple of 254 ends with a final block carrying count 1 and no data bytes. sd2iec cannot produce that shape; whether the receiver accepts it is unknown. If such a file hangs at the end, this is the cause.
- No test media is currently in `/sd/loaders/turbodisk` (the directory is empty as of 2026-12-25), so the loader has not been driven in the loader loop.
- Next: add a Turbodisk image, verify the two timings and the first-block reading, and check exact-boundary files.

## Test media and references

- `/sd/loaders/turbodisk`: empty on the test board (checked 2026-12-25).
- sd2iec: `src/fl-turbodisk.c`; timings from `fastloader-ll.c` (`turbodisk_byte_def`, `turbodisk_buffer`).
- Meatloaf notes: `AGENTS.md` "Turbodisk is implemented but NOT hardware verified" and the Important Notes entry on the first-block judgement call.
