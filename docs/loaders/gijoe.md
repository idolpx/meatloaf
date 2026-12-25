# GI Joe

**Status:** Implemented on `main`; no dedicated fix branch. Not hardware-verified in the recorded loader work (as of 2026-12-25).
**Family:** software session loader | **Source:** `lib/bus/iec/protocol/gijoe.cpp` | **Branch:** n/a

## Detection

- Variant `IEC_FLV_GI_JOE` (8), family `IEC_FP_GIJOE` (13).
- End-of-upload CRC `0x0c92` -> `IEC_FLV_GI_JOE` (the hacked-up GI Joe loader seen in an Eidolon crack).
- GI Joe has no single end-of-upload CRC: it uploads the same drive code in many different chunkings. The detector also matches mid-stream when the running CRC-16 is `0x38a2` on the byte `0x60` (RTS).
- Handler table row: M-E address `0x0500` -> `IEC_FLV_GI_JOE`.
- Detection lives in `lib/bus/iec/fastload.cpp`; the family is enabled in `IECFileDevice::begin()`.

## Protocol and implementation

- Session owner: after the M-E, `runGIJoeLoader()` keeps the bus until the computer stops asking.
- `runGIJoeLoader()` waits 10 ms before taking the bus (while the ATN interrupt is still live), then disables the ATN interrupt and releases CLK/DATA.
- Main loop: pull CLK low, wait for DATA low, release CLK, receive three bytes (first ignored, then two filename characters `c0`, `c1`), pull CLK low again.
- Opens `<c0><c1>*` on channel 0 through the device channel interface (`listen(0xF0)`, `write(...)`, `unlisten()`), so it works on any media, not only sector images.
- Serves a file in 254-byte blocks. `0xAC` is escaped by doubling it. `0xAC 0xC3` means another block follows, `0xAC 0xFF` ends the file, and `0xFE 0xFE 0xAC 0xF7` is the error reply.
- Byte transfer is fully handshake-clocked by the computer: four CLK cycles with two bits per cycle, least-significant bit first; DATA is sampled 3 us after each CLK edge. There is no absolute timing.
- The close at end of file is done by the loader (`listen(0xE0)` / `unlisten()`), because GI Joe sends no CLOSE itself.
- `gijoeAbort()` treats ATN asserted or RESET not idle as an abort, so a stopped computer or a request for the bus cannot leave the IEC task spinning.
- All bit and wait routines are `RAMFUNC` (`gijoeAbort`, `gijoeWaitCLK`, `receiveGIJoeByte`, `transmitGIJoeByte`, `transmitGIJoeData`, `transmitGIJoeError`); `runGIJoeLoader()` is in flash.

## Current state and history

- Ported from sd2iec's `fl-gijoe.c` with the rest of the classic software loaders in `efcd1564` / `b24187fc` (August 2026). No loader-specific fixes have been committed since.
- The detection's mid-stream rule (`0x38a2` + `0x60`) is the only way this loader is recognised; a code change to the CRC routine or the excluded-address list would break it silently.
- Implementation is gated on `IEC_FP_GIJOE` and `IEC_IMPL_SOFTLOAD` (`EXTRA_FASTLOADERS`); without the implementation a detected M-E falls back to the standard protocol.

## Known issues, fixes tried, and next steps

- No known code defect and no fix has been tried.
- Not run against a real C64 in the recorded work. Everything above is from the source and sd2iec documentation.
- Next: test with the images in `/sd/loaders/gijoe` and confirm file open, block escaping, end marker and the recovery path. Check that the 10 ms settling delay does not lose a fast computer's first handshake.

## Test media and references

- `/sd/loaders/gijoe`:
  - `G.I. Joe (1985)(Epyx)(Side A)[cr ESI].d64`
  - `G.I. Joe (1985)(Epyx)(Side B)[cr ESI].d64`
  - `S1-CUCUMBER_JUICE2.HITMEN.d64`
  - `S2-CUCUMBER_JUICE2.HITMEN.d64`
  - `CROWN.D64`
- sd2iec: `doc/gijoe.txt`, `src/fl-gijoe.c`.
- Meatloaf notes: `AGENTS.md` ("the classic loaders are implemented, none hardware verified"; GI Joe detected mid-stream).
