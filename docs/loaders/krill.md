# Krill's loader

**Status:** Implemented for eight revision variants plus the bus-silence (sleep) variant. Hardware-verified on 2026-12-26 (`fix/all-protocols`, lolin-d32-pro + C64 Ultimate, PAL, Kernal `kernal-901227-03.bin`): `/sd/loaders/krill/time_paradox_S0.d64` detects as **r184**, loads `MAIN`, `005` and `006`, then stops at the expected `--PLEASE INSERT DEMO DISK NO.1---` prompt while retrying the missing `DUMMY` file on S0. After mounting `/sd/loaders/krill/time_paradox_S1.d64`, `DUMMY`, `1`, `2` and `3` load and the demo reaches its intro graphics. The sleep variant and the other revisions remain untested.
**Family:** software session loader (CRC-detected from its drive-code upload; differences between revisions are handled in code, not only in tables) | **Source:** `lib/bus/iec/protocol/krill.cpp`, shared byte helper `protocol/clocked.cpp`, dispatch `protocol/turbodisk.cpp`, drive checks `lib/device/iec/drive.cpp` | **Branch:** `fix/all-protocols` (`ffdf143d`)

## Detection

Detection has two halves, both in `lib/bus/iec/fastload.cpp`.

### Upload CRC rows (`IECFastLoadDetect` CRC table)

| Variant | `IEC_FLV_*` | CRC rows (init `0xFFFF`, reflected `0xA001`) | Rx/tx tag |
|---|---|---|---|
| sleep | `IEC_FLV_KRILL_SLEEP` = 30 | `0x607D` (>= r186), `0x40C3` (r184), `0x5088` (r164) | `IEC_FLRX_NONE` |
| r58pre | `IEC_FLV_KRILL_R58PRE` = 31 | `0xF7AA`, `0x379D` | `IEC_FLRX_KRILL_58PRE` |
| r58 | `IEC_FLV_KRILL_R58` = 32 | `0x2FCA`, `0xB4CE` (second chunk), `0xE530` | `IEC_FLRX_KRILL_DATA` |
| r146 | `IEC_FLV_KRILL_R146` = 33 | `0x8667` (drvchkme), `0x2028`, `0x2C29`, `0x4EB4`, `0x5668` (second chunk), `0x6A90`, `0x74AA`, `0x7C5E`, `0x7E28` (second chunk), `0xA1E7`, `0xA350`, `0xB0E4`, `0xB340`, `0xC1DC`, `0xEB28`, `0xF5A8`, `0xFC9A` | `IEC_FLRX_KRILL_DATA` |
| r146 resend | `IEC_FLV_KRILL_R146` | `0x03A5`, `0xBA1F`, `0xCA68` | `IEC_FLRX_KRILL_RESEND` |
| r159 | `IEC_FLV_KRILL_R159` = 34 | `0xA905`, `0xE7F6` | `IEC_FLRX_KRILL_CLOCK` |
| r164 | `IEC_FLV_KRILL_R164` = 35 | `0x1EEC`, `0x4393`, `0x6C47`, `0xD9F1` | `IEC_FLRX_KRILL_CLOCK` |
| r184 | `IEC_FLV_KRILL_R184` = 36 | `0x19A4` (second chunk), `0x6264`, `0x741D`, `0x74A5`, `0x928F`, `0xF7E4` | `IEC_FLRX_KRILL_CLOCK` |
| r186 | `IEC_FLV_KRILL_R186` = 37 | `0xE300` (second chunk) | `IEC_FLRX_KRILL_CLOCK` |
| r192 | `IEC_FLV_KRILL_R192` = 38 | **none** (no upload CRC row maps to r192) | none |

The CRC table is gated by `IEC_FP_KRILL`. r190/r194 map to the r192 protocol variant, and r166 maps to r164 (AGENTS notes the nine revisions between r58 and r192).

### Handler rows (`IECFastLoadDetect` handler table)

Rows are keyed by `(variant, M-E address)`:

- `0x0205` -> `IEC_FLV_KRILL_SLEEP` (0; < r192 bus-silence request)
- `0x020B` -> `IEC_FLV_NONE`, parameter 1 (>= r192 sleep/ATN-responder row)
- `0x0205` -> `IEC_FLV_NONE`, parameter 1 and `0x020A` -> `IEC_FLV_NONE`, parameter 2 (drvchkme rows)
- `0x0300` -> `IEC_FLV_KRILL_R146`
- `0x0770` -> `IEC_FLV_KRILL_R186`
- `0x0758`, `0x0770`, `0x07A8`, `0x07AC`, `0x07AE`, `0x07CE`, `0x07E5` -> `IEC_FLV_KRILL_R184`
- `0x06D8`, `0x077E`, `0x07AA`, `0x07AC` -> `IEC_FLV_KRILL_R164`
- `0x07A5`, `0x07B1` -> `IEC_FLV_KRILL_R159`
- `0x056F`, `0x0570`, `0x0577`, `0x05E9`, `0x05EA`, `0x05EC`, `0x05EE`, `0x05EF`, `0x05FC`, `0x05FE`, `0x0610`, `0x066E`, `0x06A4`, `0x06B6` -> `IEC_FLV_KRILL_R146`
- `0x05FC`, `0x05FE`, `0x05FF`, `0x0626`, `0x0668` -> `IEC_FLV_KRILL_R58`
- `0x05DA`, `0x05F1`, `0x05F4`, `0x0600` -> `IEC_FLV_KRILL_R58PRE`

**Catch-all dispatch:** the `IEC_FLV_NONE` rows at `0x0205`, `0x0209`, `0x020A` and `0x020B` are handled in `turbodisk.cpp`'s `IEC_FLV_NONE` case:

- `0x020B` with `KRILL` at `cmd+5`: r192 sleep/ATN-responder upload; deactivates the drive.
- `0x0209` with `KRILL` at `cmd+5` and `cmdLen>=19`: claims the bus and enters `runKrillLoader()` with `IEC_FLV_KRILL_R192`.
- `0x020A` with `KRILL` at `cmd+5`: `drvchkme`; calls `krillDriveCheck()`.
- `0x0205` with `cmdLen==0x1a` or `0x17` and CRC `0xCA5B` or `0xFC4F`: `drvchkme`; calls `krillDriveCheck()`.
- `0x0205` with `cmdLen==0x29`, starting `78 88 8C 00 03`: the installer's second M-E probe; calls `krillDriveCheckProbe()`, which sets drive memory `$0300 = 0x7F`.
- r146 `M-W` to `$0300`: calls `krillDriveCheck()`.

`krillDriveCheck()` complements the byte at drive memory `$0300`, matching the M-E program the host runs and then reads back with M-R (sd2iec returns a custom magic value instead). `krillDriveCheckProbe()` supplies the `$7F` result the installer checks for a bit-7-clear value.

**Sleep dispatch:** PR #113 (`876562ea`, in `main` at `9ae1ecae`) changed the four `*_SLEEP` variants from `setBusExclusive(dev)` to `dev->setActive(false); return true;`. The bus-silence request from Krill now deactivates the receiving drive until RESET, as sd2iec does. The older `AGENTS.md` sentence saying sleep dispatches straight to `setBusExclusive()` is out of date.

## Protocol and implementation

`IECBusHandler::runKrillLoader(rxtx, variant, cmd, cmdLen)` is the session loop. Krill revisions differ in which lines request and carry data, what the two metadata bytes mean, and which line means "ready":

- **Variants:** `IEC_FLV_KRILL_R58PRE`, `_R58`, `_R146`, `_R159`, `_R164`, `_R184`, `_R186`, `_R192`; sleep is separate.
- **Line assignments** (`IEC_FLRX_KRILL_58PRE`, `_DATA`, `_RESEND`, `_CLOCK`):
  - `krillReadByte(rxtx, data, atnData)` supports three pairings. With `_CLOCK` it clocks on DATA and reads CLK (r159+ drive-code upload). Otherwise it clocks on CLK and reads DATA (r58pre/r58/r146 drive-code upload). For r164 filenames `atnData=true` clocks on CLK and reads ATN (sd2iec's `krill_get_byte_clk_atn()`). 1-bit bytes are LSB-first with inverted sense, a 2 us sample delay, a 90 ms host-reset timeout, and abort on RESET.
  - r159 and r184+ request on DATA; other revisions request on ATN (`reqOnData` in `runKrillLoader`).
  - r164 uses the opposite request/data lines from most other revisions.
  - r58pre uses its own bit-order permutation (`s_krEncoding58pre`: bits 7/5, 6/4, 3/1, 2/0, inverted); all later revisions use the shared 2-bit `clockedWriteByte()` (ATN-clocked, CLK/DATA bit pairs, LSB pair first, inverted set bit releases the line).
  - **Remaining gap:** the CRC table has a distinct `IEC_FLRX_KRILL_RESEND` tag for the three r146 "resend" rows, but `krillSendByte()` only special-cases `KRILL_58PRE` and otherwise calls `clockedWriteByte()`. There is no timed resend implementation. Any r146 resend-protocol production will get normal clocked bytes and is likely to fail.
- **Drive-code upload:** consumed and discarded (`krillLoadDrivecode(rxtx, variant)`), because the CRC/address of the same upload already decided the revision. The handshake is revision-specific:
  - The drive signals ready by pulling CLK low, then waits up to 1 s for the host to pull ATN low (>= r184) or DATA low (<= r164).
  - It clocks the upload on DATA/reads CLK for r159+ (`_CLOCK`), and clocks on CLK/reads DATA for r58pre/r58/r146 (`_DATA`).
  - Once a revision-specific byte count has arrived it holds the busy line so the first request cannot arrive while the rest of the upload drains: CLK low at `0x386` (r184) or `0x3A3` (r186), and DATA low at `0x1C7` (r164). At the end of the upload CLK is pulled low for all revisions, and DATA low as well for revisions below r184.
- **Session start:** after the drive-code upload `runKrillLoader()` waits up to 1 s for the host to assert ATN. On exit it restores the ATN interrupt state, releases CLK/DATA, and answers a pending ATN request.
- **File requests:** asked for **by name** (PETSCII), except that on the first request a two-byte request that looks like a valid track/sector pair (`t > 0`, `sec < sectorsPerTrack(t)`) is treated as a direct block address for revisions up to r146 only. r58pre's maximum name length is 2; others use 16. r192 can carry parameters and its maximum name length in byte 17 of the `M-E` command; a name longer than 17 bytes means r192 announcing a custom drive-code upload, which ends the session.
- **Metadata bytes** (`krillBlockHeader()`), per variant:
  - r58pre/r58/r146: `hd[0] = block index (bi)`, `hd[1] = lastUsed - 2`; the EOF marker is the status byte.
  - r159/r164: `hd[0] = 0x82 - eoi`, `hd[1] = !eoi ? bi + 2 : ~lastUsed + 2`.
  - r184: `hd[0] = 2 | eoi`, `hd[1] = !eoi ? bi + 2 : ~lastUsed + 1`.
  - r186+: the two bytes swap: `hd[0] = !eoi ? bi + 1 : ~lastUsed + 1`, `hd[1] = 2 | eoi`.
  - Not-found sentinel: `0xFE` for <= r146, `0x00` for later revisions.
- **Block transfer** (`krillSendFile()`):
  - For named files, the drive opens the file and reads its first 254-byte block before answering the host. A failed open is detected with `openFailed()` and answered with the `0xFF` "not found" marker instead of reading an unopened channel.
  - `readBlock()` reads up to 254 bytes and, when it has a full block, peeks one byte ahead: an empty read marks EOI, otherwise the peeked byte starts the next block. This handles files whose length is an exact multiple of 254 (where a plain full read would not yet know the file ended).
  - `last` carries the block-EOF flag separately from `found`; if a later named block cannot be read, the not-found marker (`0xFF`) is sent.
  - Missing named files answer `0xFF`; only a "next file" request at the end of the directory gets the EOF marker instead. After answering a missing file the drive waits up to 1 s for the host to drop ATN; r58pre first waits without a timeout for ATN low.
  - By track/sector, the transfer uses `epyxReadSector()` and follows the normal two-byte chain (byte 0 next track, byte 1 last-used index); by name, it uses the device file channel (`listen(0xF0)`, `canWrite()`, `write()`, `talk(0)`, `read(..., 254)`) and ends with `listen(0xE0)`/`unlisten()`.
  - Per-production block delays keyed on the CRC of the previous file come from sd2iec's `file_quirks` table (20, 80, 100, 120, 160 and 240 ms entries, including Time Paradox `F3`/`F5`/`F7`/`C2`).
- **r192 exists-only request:** waits with ATN low and CLK high; if CLK goes low, waits for ATN/CLK to release and writes the boolean `found` instead of a block.
- **Bus timing helpers:** `fastWaitATN()` and `clockedWriteByte()` live in `protocol/clocked.cpp` and are `RAMFUNC` (IRAM). Commit `876562ea` (PR #113) made `clockedWriteByte()` apply its timeout to both ATN edges (previously only every second wait had a timeout) and made `fastWaitATN()` leave interrupts as the caller had them. All of `krillReadByte`, `krillSendByte`, `krillReadFilename`, `krillBlockHeader`, `krillSendFile` and `runKrillLoader` are otherwise in flash, and `krillSendFile` reads sectors between timed blocks.
- **Deliberately unsupported (need 6502 code on a real drive):**
  1. Custom drive-code upload (r186's Scramble Infinity and r192's >17-byte-name announcement).
  2. The save plugin (drive-memory backup/write-back).
  3. Fast serial (burst) transfer on r184+, which needs a C128 shift register. Those revisions fall back to their two-bit protocol, which they also speak.

## Current state and history

- Ported from sd2iec's `fl-krill.c` in commit `ab1b9c96` ("implement demo loaders", 2026-08-24); CRC and handler tables were generated from the refreshed sd2iec `doscmd.c` (see AGENTS 2026-08-23/24 entries).
- PR #113 (merged into `main` at `9ae1ecae`, 2026-12-24) added `IEC_FP_KRILL` to `IECBusHandler::getSupportedFastLoaders()` and `IECFileDevice::begin()` (commit `876562ea`), so the family is enabled and the handler rows can actually start the loader. Before PR #113 the loader was recognised but never enabled.
- PR #113's `turbodisk.cpp` change turned sleep into `dev->setActive(false)` (see above).
- **2026-12-26, `fix/all-protocols` (`ffdf143d`):** completed Krill catch-all dispatch and drvchkme handling, added the revision-specific drive-code handshake and busy timing, added the r164 ATN-data filename pairing and r192 exists-only handling, implemented named-file open/read and 254-byte-boundary EOF handling, added the missing-file marker/ATN wait, and added sd2iec's per-file block-delay quirks. `128aa14c` restored IRAM guards for Bitfire/Spindle 3 on the original ESP32 so the added handlers fit.
- **Hardware test 2026-12-26** (lolin-d32-pro + C64 Ultimate, PAL, stock C64 Kernal `kernal-901227-03.bin`, U64 VDrive off): `/tmp/runs/krill_tp_full_8.log` shows `M-E/U address[0770] crc[1DA5] - krill r184`, then `MAIN` (10519 bytes), `005` (352) and `006` (303) load. The demo displays `--PLEASE INSERT DEMO DISK NO.1---` on S0 and retries `DUMMY` (30 `FILE NOT FOUND` responses; expected because `DUMMY` is not on S0), with no `read(): Error` or unopened-channel errors. After mounting `time_paradox_S1.d64`, `DUMMY` (3 bytes), `1` (4952), `2` (7137) and `3` (7405) load and the demo reaches its intro graphics. Screenshots: `/tmp/runs/krill_tp_full_8_prompt.png`, `/tmp/runs/krill_tp_full_8_swap.png`.

## Known issues, fixes tried, and next steps

- **Only r184 is hardware-verified, through Time Paradox S0 -> S1.** The other test disks under `/sd/loaders/krill` should be run to cover r58pre, r58, r146 (including track/sector requests), r159, r164, r186 and r192, plus the sleep variant.
- **Time Paradox uses Krill's compressed on-the-fly loader (`loadcompd`).** Raw file bytes are therefore not expected at the PRG load addresses (`MAIN@600C`, `005@C88C`, `006@BE17`); they are decompressed in place. The S0 prompt and `DUMMY` retries are the program waiting for disk 1; `DUMMY` exists only on S1/S3. On S1 `DUMMY` is 3 bytes (`f0 ff 00`) and the loader then fetches files `1`, `2` and `3`.
- **Unimplemented protocol paths:** the r146 `IEC_FLRX_KRILL_RESEND` rows still have no resend sender; custom drive-code upload, the save plugin and r184+ burst transfer remain deliberately unsupported.
- **Timing exposure:** `krillSendFile()` reads files/sectors in flash between timed bytes; level-4/5 ESP32 interrupts (~4 us) and flash cache misses can still disturb timing. Same exposure as the other software loaders in AGENTS' timing note.
- **Handler row overlap:** `0x0770` maps to both R186 and R184. Matching is by `(variant, address)`, so a CRC-resolved variant picks the right row, but an unrecognised upload does not reach these rows (they are not catch-alls).
- **Disk image requirement:** Krill's directory is normally read through the loader's own logic; the implementation uses `epyxReadSector()`/file reads through `m_currentDevice`, so the image must be sector-addressable (D64/D71/D81) or readable through the device file path. No VDrive-specific writes are used.
- **Sleep behaviour:** a Krill sleep upload deactivates the receiving drive until RESET; re-enable or reset the board between sleep tests.

## Test media and references

- `/sd/loaders/krill`: `passover.d64`, `EasterEgg.d64`, `kamishibai_by_atlantis_1.d64`-`_3.d64`, `fd26-offence-tunnelvision-6581.d64`, `still_standing.d64`, `fishbomb_sidea_bugfixed_easter_egg.d64`, `meetro-side-a.d64`, `meetro-side-b.d64`, `innerverse.d64`, `time_paradox_S0.d64`-`time_paradox_S3.d64`.
- `docs/superpowers/specs/2026-08-23-fastloader-framework-design.md`
- `AGENTS.md`: 2026-08-23/24 fast loader notes (Krill revisions, deliberately unsupported features, sleep variants, disk-change counter)
- sd2iec: `/tmp/sd2iec/doc/krills-loader.txt` (revision table, byte-transfer protocols, known productions and production-specific remarks), `/tmp/sd2iec/src/fl-krill.c`, `/tmp/sd2iec/src/doscmd.c`
- Commits: `ab1b9c96` (porter), `876562ea` (PR #113 enable + clocked/sleep changes), `9ae1ecae` (PR #113 merged into `main`), `128aa14c` (IRAM guards), `ffdf143d` (Krill dispatch/handshake/payload/EOF fixes)
