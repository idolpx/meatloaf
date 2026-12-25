# Krill's loader

**Status:** Implemented for eight revision variants plus the bus-silence (sleep) variant, **not hardware-tested**. No fix branch exists. Test images are present under `/sd/loaders/krill` but no loader-loop session has run them yet.
**Family:** software session loader (CRC-detected from its drive-code upload; differences between revisions are handled in code, not only in tables) | **Source:** `lib/bus/iec/protocol/krill.cpp`, shared byte helper `protocol/clocked.cpp` | **Branch:** n/a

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

**Missing table wiring (code review):** the catch-all rows (`IEC_FLV_NONE`) at `0x0205`, `0x0209`, `0x020A` and `0x020B` reach `runFastLoader()`'s `IEC_FLV_NONE` case, which currently only calls `runUltrabootLoader()`, `runSpindleLoader()` and `runSparkleLoader()`. Two consequences follow:

- **r192 is unreachable through the tables.** No upload CRC row maps to `IEC_FLV_KRILL_R192`, and its load entry `0x0209` resolves to `IEC_FLV_NONE` (catch-all), not `IEC_FLV_KRILL_R192`. The `runKrillLoader()` code has r192 branches, and `turbodisk.cpp` has a `case IEC_FLV_KRILL_R192`, but nothing resolves to that variant. sd2iec reaches r192 from the same catch-all row by checking the M-E command length (>= 19) and the magic string at `command_buffer+5`, then sets `detected_loader = FL_KRILL_R192`; Meatloaf has no equivalent.
- **drvchkme is not emulated.** There is no `drvchkme_krill()` equivalent in `krill.cpp` answering sd2iec's `custom_magic` "00, OK" probe for the rows at `0x0205`/`0x020B` (parameter 1, CRC `0xCA5B`/`0xFC4F`) and `0x020A` (parameter 2, magic string). These rows resolve to `IEC_FLV_NONE` and fall through to the standard protocol. That is safe (the computer gets the normal DOS reply) but may not match what Krill stubs expect; compare with sd2iec's `drvchkme_krill()` in `fl-krill.c` when testing.

**Sleep dispatch:** PR #113 (`876562ea`, in `main` at `9ae1ecae`) changed the four `*_SLEEP` variants from `setBusExclusive(dev)` to `dev->setActive(false); return true;`. The bus-silence request from Krill now deactivates the receiving drive until RESET, as sd2iec does. The older `AGENTS.md` sentence saying sleep dispatches straight to `setBusExclusive()` is out of date.

## Protocol and implementation

`IECBusHandler::runKrillLoader(rxtx, variant, cmd, cmdLen)` is the session loop. Krill revisions differ in which lines request and carry data, what the two metadata bytes mean, and which line means "ready":

- **Variants:** `IEC_FLV_KRILL_R58PRE`, `_R58`, `_R146`, `_R159`, `_R164`, `_R184`, `_R186`, `_R192`; sleep is separate.
- **Line assignments** (`IEC_FLRX_KRILL_58PRE`, `_DATA`, `_RESEND`, `_CLOCK`):
  - `krillReadByte()` uses `clkIsRequest = (rxtx == IEC_FLRX_KRILL_CLOCK)`; with `_CLOCK` the data bit rides CLK (request on DATA), otherwise the data bit rides DATA (request on CLK). 1-bit bytes are LSB-first with inverted sense, a 2 us sample delay, a 90 ms host-reset timeout, and abort on RESET.
  - r159 and r184+ request on DATA; other revisions request on ATN (`reqOnData` in `runKrillLoader`).
  - r164 uses the opposite request/data lines from most other revisions.
  - r58pre uses its own bit-order permutation (`s_krEncoding58pre`: bits 7/5, 6/4, 3/1, 2/0, inverted); all later revisions use the shared 2-bit `clockedWriteByte()` (ATN-clocked, CLK/DATA bit pairs, LSB pair first, inverted set bit releases the line).
  - **Code review notes (verify on hardware):**
    - The CRC table has a distinct `IEC_FLRX_KRILL_RESEND` tag for the three r146 "resend" rows, but `krillSendByte()` only special-cases `KRILL_58PRE` and otherwise calls `clockedWriteByte()`. There is no timed resend implementation. Any r146 resend-protocol production will get normal clocked bytes and is likely to fail.
    - `krillLoadDrivecode(rxtx)` ignores its `rxtx` argument and always calls `krillReadByte(IEC_FLRX_KRILL_CLOCK, ...)`. That is the DATA-clock/CLK-data combination, which matches sd2iec's r159, r164 drive-code and >= r184 drive-code receive, but sd2iec's protocol table says revisions <= r146 upload their drive code with CLK as the clock line and DATA as the data line. r58pre/r58/r146 may therefore misread the drive-code upload.
    - Meatloaf's `krillReadByte()` only supports two line assignments (`IEC_FLRX_KRILL_CLOCK` = clock on DATA, data on CLK; anything else = clock on CLK, data on DATA). It has no CLK-clock/ATN-data mode. sd2iec uses exactly that mode for **r164 filenames** (`krill_get_byte_clk_atn()`), while Meatloaf tags r164 with `IEC_FLRX_KRILL_CLOCK`; r164 filename requests likely read DATA instead of ATN.
- **Drive-code upload:** consumed and discarded (`krillLoadDrivecode()`), because the CRC of that same upload already decided the revision.
- **File requests:** asked for **by name** (PETSCII), except that on the first request a one- or two-byte request that looks like a valid track/sector pair (`t > 0`, `sec < sectorsPerTrack(t)`) is treated as a direct block address. r58pre's maximum name length is 2; others use 16. r192 can carry parameters and its maximum name length in the `M-E` command (`cmd[cmdLen-1]`, if `cmdLen >= 19`); a name longer than 17 bytes means r192 announcing a custom drive-code upload, which ends the session.
- **Metadata bytes** (`krillBlockHeader()`), per variant:
  - r58pre/r58/r146: `hd[0] = block index (bi)`, `hd[1] = lastUsed - 2`; the EOF marker is the status byte.
  - r159/r164: `hd[0] = 0x82 - eoi`, `hd[1] = !eoi ? bi + 2 : ~lastUsed + 2`.
  - r184: `hd[0] = 2 | eoi`, `hd[1] = !eoi ? bi + 2 : ~lastUsed + 1`.
  - r186+: the two bytes swap: `hd[0] = !eoi ? bi + 1 : ~lastUsed + 1`, `hd[1] = 2 | eoi`.
  - Not-found sentinel: `0xFE` for <= r146, `0x00` for later revisions.
- **Block transfer** (`krillSendFile()`): by track/sector uses `epyxReadSector()` and follows the normal two-byte chain (byte 0 next track, byte 1 last-used index); by name uses the device file channel (`listen(0xF0)`, `canWrite()`, `write()`, `talk(0)`, `read(..., 254)`) and closes with `listen(0xE0)`/`unlisten()`. After a block it waits for the next request (`fastWaitATN(LOW, 1000)` for > r146), updates the block index, and ends on EOF by sending the revision's status/EOI marker.
- r192 can also ask only whether a file exists, without loading it: it waits on ATN/CLK, and if CLK goes low sends the boolean `found` instead of a block.
- **Bus timing helpers:** `fastWaitATN()` and `clockedWriteByte()` live in `protocol/clocked.cpp` and are `RAMFUNC` (IRAM). Commit `876562ea` (PR #113) made `clockedWriteByte()` apply its timeout to both ATN edges (previously only every second wait had a timeout) and made `fastWaitATN()` leave interrupts as the caller had them. All of `krillReadByte`, `krillSendByte`, `krillReadFilename`, `krillBlockHeader`, `krillSendFile` and `runKrillLoader` are otherwise in flash, and `krillSendFile` reads sectors between timed blocks.
- **Deliberately unsupported (need 6502 code on a real drive):**
  1. Custom drive-code upload (r186's Scramble Infinity and r192's >17-byte-name announcement).
  2. The save plugin (drive-memory backup/write-back).
  3. Fast serial (burst) transfer on r184+, which needs a C128 shift register. Those revisions fall back to their two-bit protocol, which they also speak.

## Current state and history

- Ported from sd2iec's `fl-krill.c` in commit `ab1b9c96` ("implement demo loaders", 2026-08-24); CRC and handler tables were generated from the refreshed sd2iec `doscmd.c` (see AGENTS 2026-08-23/24 entries).
- PR #113 (merged into `main` at `9ae1ecae`, 2026-12-24) added `IEC_FP_KRILL` to `IECBusHandler::getSupportedFastLoaders()` and `IECFileDevice::begin()` (commit `876562ea`), so the family is enabled and the handler rows can actually start the loader. Before PR #113 the loader was recognised but never enabled.
- PR #113's `turbodisk.cpp` change turned sleep into `dev->setActive(false)` (see above).
- No changes to `krill.cpp` itself, no `fix/krill-loader` branch, no hardware log.

## Known issues, fixes tried, and next steps

- **Not hardware-tested.** Everything above is code + sd2iec reference + build verification.
- **Start with one test disk per revision group** from `/sd/loaders/krill` (from the 2026-12-24 board listing):
  - `passover.d64`, `EasterEgg.d64`, `kamishibai_by_atlantis_1.d64`, `kamishibai_by_atlantis_2.d64`, `kamishibai_by_atlantis_3.d64`
  - `fd26-offence-tunnelvision-6581.d64`, `still_standing.d64`, `fishbomb_sidea_bugfixed_easter_egg.d64`
  - `meetro-side-a.d64`, `meetro-side-b.d64`, `innerverse.d64`, `time_paradox_S0.d64`-`time_paradox_S3.d64`
- Record the `M-E address[…] crc[…] - <name>` line for each disk to confirm which `IEC_FLV_KRILL_*` variant the CRC table picks. If a disk is not recognised, the log prints the address and CRC; add the missing row only if it matches a known revision.
- **Open code questions to verify before/while testing:**
  - `IEC_FLRX_KRILL_RESEND` rows: no resend sender in `krillSendByte()`.
  - `krillLoadDrivecode()` ignoring `rxtx` for the <= r146 line assignment.
  - `drvchkme_krill` catch-all rows (`0x0205`, `0x020A`, `0x020B`) have no Krill-specific handler in the `IEC_FLV_NONE` dispatch.
  - `krillSendFile()` reads files/sectors in flash between timed bytes; level-4/5 ESP32 interrupts (~4 us) and flash cache misses can still disturb timing. Same exposure as the other software loaders in AGENTS' timing note.
  - Handler rows map `0x0770` to both R186 and R184; matching is by `(variant, address)` so a CRC-resolved variant picks the right row, but an unrecognised upload does not reach these rows (they are not catch-alls).
- **Disk image requirement:** Krill's directory is normally read through the loader's own logic; the implementation uses `epyxReadSector()`/file reads through `m_currentDevice`, so the image must be sector-addressable (D64/D71/D81) or readable through the device file path. No VDrive-specific writes are used.
- **Sleep behaviour:** a Krill sleep upload deactivates the receiving drive until RESET; re-enable or reset the board between sleep tests.

## Test media and references

- `/sd/loaders/krill`: files listed above (15 images as of the 2026-12-24 board listing).
- `docs/superpowers/specs/2026-08-23-fastloader-framework-design.md`
- `AGENTS.md`: 2026-08-23/24 fast loader notes (Krill revisions, deliberately unsupported features, sleep variants, disk-change counter)
- sd2iec: `/tmp/sd2iec/doc/krills-loader.txt` (revision table, byte-transfer protocols, known productions and production-specific remarks), `/tmp/sd2iec/src/fl-krill.c`, `/tmp/sd2iec/src/doscmd.c`
- Commits: `ab1b9c96` (porter), `876562ea` (PR #113 enable + clocked/sleep changes), `9ae1ecae` (PR #113 merged into `main`)
