# GI Joe

**Status:** Implemented and fixed on `fix/gijoe-loader`; hardware-verified 2026-12-25 (G.I. Joe Side A: first stage to the title, then the second-stage `CI`/`CC`/`CM` load) on `lolin-d32-pro` with a C64 Ultimate (JiffyDOS 6.01 C64 ROM). Merged into combined branch `fix/all-protocols`. Side B, Cucumber Juice and CROWN are untested.
**Family:** software session loader | **Source:** `lib/bus/iec/protocol/gijoe.cpp` | **Branch:** `fix/gijoe-loader`, merged into `fix/all-protocols`; base `0a3ad54e` (the GEOS fix, so it inherits the shared RESET/ATN filter fields)

## Detection

- Variant `IEC_FLV_GI_JOE` (8), family `IEC_FP_GIJOE` (13).
- End-of-upload CRC `0x0c92` -> `IEC_FLV_GI_JOE` (the hacked-up GI Joe loader seen in an Eidolon crack).
- GI Joe has no single end-of-upload CRC: it uploads the same drive code in many different chunkings. The detector also matches mid-stream when the running CRC-16 is `0x38a2` on the byte `0x60` (RTS).
- Handler table row: M-E address `0x0500` -> `IEC_FLV_GI_JOE`.
- Detection lives in `lib/bus/iec/fastload.cpp`; the family is enabled in `IECFileDevice::begin()`.

## Protocol and implementation

- Session owner: after the M-E, `runGIJoeLoader()` keeps the bus until the computer stops asking. It first calls `delay(10)` while the ATN interrupt is still live, then disables the ATN interrupt and releases CLK/DATA.
- Settle after M-E: it waits until DATA, CLK and ATN are all high continuously for `IEC_GIJOE_SETTLE_US` (5000 us) before pulling CLK low for the first handshake. ATN low here is normal: the computer sends `CLOSE 15` right after the M-E, with several ATN bytes and short gaps between them. A non-idle RESET still returns at once. The wait is bounded by `IEC_GIJOE_SETTLE_MAX_US` (100 ms); if a line stays low the loader restores idle lines, re-enables the ATN interrupt, calls `atnRequest()` if ATN is low, and returns to the bus handler. The C64 GI Joe wrapper holds port `$DD00` bit 3 (ATN released, read as 0) for the whole transfer and waits for CLK high before it starts; the G.I. Joe code has about 337 ms between the M-E and the first handshake, so 5 ms fits easily.
- Main loop: pull CLK low, wait for DATA low, release CLK, receive three bytes (first ignored, then two filename characters `c0`, `c1`), pull CLK low again.
- Opens `<c0><c1>*` on channel 0 through the device channel interface (`listen(0xF0)`, `write(...)`, `unlisten()`), so it works on any media, not only sector images.
- Open error: after `unlisten()` the code calls `canWrite()` once. This forces the queued OPEN to run and clears the pending command; when the open failed, `canWrite() <= 0` makes the loader send `FE FE AC F7` instead of serving an empty file. This error path is code-reviewed but not hardware-tested.
- Serves a file in 254-byte blocks. `0xAC` is escaped by doubling it. `0xAC 0xC3` means another block follows, `0xAC 0xFF` ends the file, and `0xFE 0xFE 0xAC 0xF7` is the error reply.
- Byte transfer is fully handshake-clocked by the computer: four CLK cycles with two bits per cycle, least-significant bit first; DATA is sampled 3 us after each CLK edge. There is no absolute timing.
- The close at end of file is done by the loader (`listen(0xE0)` / `unlisten()`), because GI Joe sends no CLOSE itself.
- `gijoeAbort()` returns true when `!isResetPinIdle()` or `!isATNIdleFiltered()`. Both checks are shared in `IECBusHandler.cpp`/`.h` and `IECBusHandlerInternal.h`: on ESP32 boards without split lines they require RESET low for 500 us (`IEC_RESET_FILTER_US`) and ATN low for 25 us (`IEC_ATN_FILTER_US`) before aborting; native builds and boards with `IEC_SPLIT_LINES` read the raw pins. This stops short ATN pulses (for example the computer's own `CLOSE 15` transaction) from ending the session.
- A failed `receiveGIJoeByte()` now sets `running = false` and leaves the session cleanly.
- All bit and wait routines are `RAMFUNC` (`gijoeAbort`, `gijoeWaitCLK`, `receiveGIJoeByte`, `transmitGIJoeByte`, `transmitGIJoeData`, `transmitGIJoeError`); `runGIJoeLoader()` is in flash.

## Current state and history

- Ported from sd2iec's `fl-gijoe.c` with the rest of the classic software loaders in `efcd1564` / `b24187fc` (August 2026).
- The detection's mid-stream rule (`0x38a2` + `0x60`) is the only way this loader is recognised; a code change to the CRC routine or the excluded-address list would break it silently.
- Implementation is gated on `IEC_FP_GIJOE` and `IEC_IMPL_SOFTLOAD` (`EXTRA_FASTLOADERS`); without the implementation a detected M-E falls back to the standard protocol.
- 2026-12-25, `fix/gijoe-loader` on base `0a3ad54e`: added the 5 ms quiet settle after M-E, the filtered ATN abort (now the shared `isATNIdleFiltered()` helper), the forced open check, and later the 100 ms settle bound. Builds for `lolin-d32-pro` and `fujiloaf-rev0`; IRAM free on the branch was **820 B** on `lolin-d32-pro` (`_iram_end=0x4009fccc`) and **664 B** on `fujiloaf-rev0` (`_iram_end=0x4009fd68`). Merged into combined branch `fix/all-protocols`.
- 2026-12-25, combined branch `fix/all-protocols` hardware retest on `lolin-d32-pro` (C64 Ultimate, JiffyDOS 6.01, drive A off): `LOAD"*",8,1` logged one `startFastLoader(): M-E/U address[0500] crc[AF88] - gi joe`, then the loader opened `TI*`, `TC*`, `TD*`, `CR*`, `MU*`, `TA*`, `TM*`, `ST*`, `MI*`, `MC*` and `MM*`. With the 88 B image (before `handleATNSequence()` moved to flash) the Side A test passed again on 2026-12-25. After `handleATNSequence()` moved to flash for `fujiloaf-rev0`, final combined-branch IRAM free is **1232 B** on `lolin-d32-pro` (`_iram_end=0x4009fb30`) and **1076 B** on `fujiloaf-rev0` (`_iram_end=0x4009fbcc`); split-line `bcd-s3-meatloaf` also builds (`_iram_end=0x4038f700`). The final lolin image was reflashed and the Side A test passed again on 2026-12-25.

## Known issues, fixes tried, and next steps

- **Fixed: ATN abort during `CLOSE 15`.** The old abort test (`!readPinATN() || !isResetPinIdle()`) ended the session on the first ATN pulse of the computer's `CLOSE 15` directly after M-E. The C64 wrapper then waited forever for CLK low, or the M-E fell back before the first handshake. The fix waits for all three lines idle for 5 ms before taking the bus and only treats ATN as an abort after 25 us low; RESET still aborts at once. Hardware-verified on 2026-12-25. The settle wait is now bounded at 100 ms so a stuck line cannot hold the IEC task forever.
- **Fixed in code, untested on hardware: missing-file reply.** The queued OPEN used to remain pending, so a missing file looked like an empty file; `canWrite() <= 0` after `unlisten()` now selects `FE FE AC F7`.
- **Hardware test, 2026-12-25 (`lolin-d32-pro`, C64 Ultimate, JiffyDOS C64 ROM, drive A off, console attached):**
  - `LOAD"*",8,1` uploaded 27 `M-W` blocks and `M-E $0500` with CRC `AF88`; the log shows `startFastLoader(): M-E address[0500] crc[AF88] - gi joe`.
  - First stage (build 4 memory compare): the loader served 11 files before the title wait: TI, TC, TD, CR, MU, TA, TM, ST, MI, MC, MM. Memory compared to the D64: TI, CR, TD, TA, TM, ST, MI, MC, MM exact; MU differed only in legitimate self-modified code bytes; TC is color RAM (low nibble mostly matches). Build 5 re-confirmed the same 11 opens and title wait.
  - Second stage (build 5): one U64 `/v1/machine:input` space tap opened `CI*`, `CC*`, `CM*` through the GI Joe loader and reached the wait at `L0A4E` (`$0802 == 0`, `$3C == $20`, `$2F == $20`). Memory compared to the D64 was exact: CI at `$2400` (3357 bytes), CC at `$9C00` (1024 bytes), CM at `$C400` (1024 bytes). This multi-file session is the path the ATN/CLOSE fix enables.
  - The memory-rendered title screen bitmap looked like colored noise and did not match the known G.I. Joe title screenshot, while the game logic reached the correct wait loops. The cause is unresolved; it may be a rendering/capture issue or animation/raster state not read correctly. It does not affect the loader result above.
- **Open, outside `gijoe.cpp`: intermittent standard-protocol `M-W` upload corruption.** In two of the late runs the drive-code upload was already damaged before any GI Joe code ran: one run received a 27-byte `M-W $0610` block (last data byte `0x17` became `0x00` plus four extra bytes, `M-E` CRC `53B2`), and another logged 26 of 27 `M-W` commands with the `$0600` block missing (`M-E` CRC `7F01`). An earlier debug run on the main base failed with CRC `B495`. A retry with all 27 blocks and CRC `AF88` ran GI Joe correctly. The same kind of intermittent upload CRC mismatch was seen during the GEOS work. This is a Meatloaf command-channel/IEC receive issue, not a GI Joe loader defect, and needs a separate investigation.
- **Not tested:** the `FE FE AC F7` error reply with a missing file; Side B, `S1/S2-CUCUMBER_JUICE2.HITMEN.d64`, `CROWN.D64`; other C64 ROMs; real drives; `fujiloaf-rev0` hardware (only build and link checked); sessions beyond the `CI`/`CC`/`CM` load; input after the second-stage wait.
- **Next loader:** Turbodisk (see [turbodisk.md](turbodisk.md), including the open 2+254 vs 2+252 first-block question in the README).

## Test media and references

- `/sd/loaders/gijoe`:
  - `G.I. Joe (1985)(Epyx)(Side A)[cr ESI].d64` (tested)
  - `G.I. Joe (1985)(Epyx)(Side B)[cr ESI].d64` (untested)
  - `S1-CUCUMBER_JUICE2.HITMEN.d64`, `S2-CUCUMBER_JUICE2.HITMEN.d64` (untested)
  - `CROWN.D64` (untested)
- sd2iec: `doc/gijoe.txt`, `src/fl-gijoe.c`.
- Meatloaf notes: `AGENTS.md` (GI Joe detected mid-stream; CRC rule); [geos.md](geos.md) for the shared RESET/ATN filters; [README.md](README.md) for shared loader infrastructure.
