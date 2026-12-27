# Bitfire loader

**Status:** Fixed on `main` by PR #113 (commits `876562ea` and `c435ee40`) and hardware-tested with **Bitfire 1.2** (*Commodore Christmas Demo 2026*) on an ESP32-S3 N16R8 and a real C64. Hardware-verified again on `fix/all-protocols` on 2026-12-26 on an **original ESP32** (`lolin-d32-pro` + C64 Ultimate, PAL, stock Kernal): Bitfire 0.7 (*The Dragonbond*), 1.1 (*50 Plasmas for Free*) and 1.2 (*Commodore Christmas Demo 2026*) all start their sessions and run their intros. This pass added the D64 read change described under Hardware verification. There is no local `fix/bitfire-loader` branch.

**Family:** software session loader | **Source:** `lib/bus/iec/protocol/bitfire.cpp`, shared `clocked.cpp` and dispatch in `turbodisk.cpp` | **Branch:** PR #113 on `main`

## Detection

- Family id: `IEC_FP_BITFIRE` = 25 (`IECConfig.h`); variant ids `IEC_FLV_BITFIRE_SLEEP` = 45, `_01` = 46, `_03` = 47, `_04` = 48, `_06` = 49, `_07PRE` = 50, `_07DBG` = 51, `_07` = 52, `_10` = 53, `_11` = 54, `_12PR1` = 55, `_12PR2` = 56, `_12` = 57, `_13` = 58 (`fastload.h`).
- CRC table -> handler table (`fastload.cpp`); the handler table's parameter selects the block-header layout (0..6):

| Revision | CRC(s) | Variant | Handler `M-E` | Param | rx/tx |
|---|---|---|---|---|---|
| sleep | `0x955d` | `BITFIRE_SLEEP` | `0x0205` | 0 | `IEC_FLRX_NONE` |
| 0.1 | `0x7cd6`, `0xf1ec` | `BITFIRE_01` | `0x0700` | 0 | `BITFIRE_CLOCK` |
| 0.3 | `0x2b10` | `BITFIRE_03` | `0x0700` | 1 | `BITFIRE_CLOCK` |
| 0.4 | `0xb0f4` | `BITFIRE_04` | `0x0700` | 2 | `BITFIRE_CLOCK` |
| 0.6 | `0xaf44` | `BITFIRE_06` | `0x0700` | 3 | `BITFIRE_ICLK` |
| 0.7 pre | `0x1f43`, `0xb2dd` | `BITFIRE_07PRE` | `0x0700` | 3 | `BITFIRE_IDATA` |
| 0.7 pre debug | `0x809f` | `BITFIRE_07DBG` | `0x0700` | 4 | `BITFIRE_IDATA` |
| 0.7 | `0x3046`, `0xb8e6` | `BITFIRE_07` | `0x0700` | 5 | `BITFIRE_IDATA` |
| 1.0 | `0xc83a` | `BITFIRE_10` | `0x0700` | 6 | `BITFIRE_ICLK` |
| 1.1 | `0x0453`, `0x7c59`, `0xa45a`, `0x1c3d` | `BITFIRE_11` | `0x0700` | 6 | `BITFIRE_CLOCK` |
| 1.2 pre1 | `0x8d3a` | `BITFIRE_12PR1` | `0x0700` | 6 | `BITFIRE_DATA` |
| 1.2 pre2 | `0x4521` | `BITFIRE_12PR2` | `0x0700` | 6 | `BITFIRE_DATA` |
| 1.2 | `0xc33e`, `0xbfef`, `0xb89a` | `BITFIRE_12` | `0x0700` | 6 | `BITFIRE_DATA` |
| 1.3 | `0xc1bc` | `BITFIRE_13` | `0x0600` | 6 | `BITFIRE_IDATA` |

- rx/tx values (`fastload.h`): `BITFIRE_DATA` 16, `BITFIRE_IDATA` 17, `BITFIRE_CLOCK` 18, `BITFIRE_ICLK` 19. The names say which line carries **data**; the other line is the request/clock line. This is the opposite of what the pre-PR implementation assumed (see below).
- PR #113 commit `876562ea` added `IEC_FP_BITFIRE` to `IECBusHandler::getSupportedFastLoaders()` and `IECFileDevice::begin()`. Before that the family stopped at Sam's Journey in both places: Bitfire was detected but never started.
- `IEC_FLV_BITFIRE_SLEEP` is uploaded to every drive except the loader's drive. On `main` (PR #113) it runs `dev->setActive(false)` in `turbodisk.cpp`; before PR #113 it called `setBusExclusive(dev)`. PR #113 tested drive 9 enabled: drive 9 received `bitfire sleep` and went quiet, drive 8 loaded normally. A slept drive wakes at the next RESET; where the Meatloaf does not see RESET it stays asleep until the Meatloaf restarts.

## Protocol and implementation

Bitfire is thirteen revisions of one IRQ loader. The bit timing is largely shared; revision differences live in **layout** and are table-driven in `bitfire.cpp`.

### Byte layers

- **1-bit receive** (`receiveBitfireByte(rxtx, data)`): one bit per edge of the request line, the other line carrying the data; LSB-first; either line sense (`invert` for `ICLK`/`IDATA`). It waits for the request, tolerates a bus lock (ATN low for more than about 2.5 s), waits for each expected edge with a 90 ms host-reset timeout, waits 1 µs after the edge, then samples the data line. PR #113 fixed `clkIsRequest`: it is true for `BITFIRE_DATA`/`BITFIRE_IDATA` (request is CLK), whereas before it was true for `BITFIRE_CLOCK`/`BITFIRE_ICLK` — the request and data lines were swapped. For `BITFIRE_DATA` that meant the loader treated the wrong line as the request and every command decoded wrong.
- **2-bit send** (`clockedWriteByte()` in `clocked.cpp`, shared with Booze and Spindle): two bits per ATN transition, CLK gets the low bit of the pair and DATA the next, LSB pair first, a set bit releases its line. It deliberately returns with the last pair unacknowledged; callers wait for the closing edge. PR #113 marks it `RAMFUNC` and adds `timeoutMs` on both ATN edges (the high edge was previously `timeout 0`).
- **Drive-code upload** (`bitfireLoadDrivecode()`): the computer sends its drive code over the fast protocol before the job loop. The bytes are consumed and discarded; only the end matters. Variants before 0.6 mark byte ends with ATN, 0.6 and later wait on DATA. PR #113 runs the upload with interrupts off, feeds the interrupt watchdog, restores interrupts on abort, and resets the timer before the transfer.
- **Timing helpers** (`clocked.cpp`): PR #113 marks `fastWaitATN()` `RAMFUNC` and changes the watchdog feed so it only calls `interrupts(); noInterrupts();` when the caller already had interrupts off (`feed = !haveInterrupts`). Previously `fastWaitATN()` could enable interrupts when called with interrupts on, then leave them on / trip the interrupt watchdog at the next long wait.

### Directory and file layout

- Directory entries are Bitfire's own, not CBM DOS files. First directory sector is 18/18 (`bitfireLoadDir(dirBuf, sector)` reads track 18, sector `18 - sector`), extending to 18/17 and 18/16. Maximum 126 files.
- **0.x:** six bytes per entry (track, sector, load address low/high, length-1 low/high), 42 entries per sector.
- **1.x:** four bytes per entry (load address low/high, length-1 low/high), 63 entries per sector starting at `0x04`; only the first file's starting point is stored in the directory. A random file's start is found by walking the lengths of all preceding entries (`bitfireIterateFile()`). For 1.2pre1 and later the first file's track/sector/offset sit at bytes 0..2 and the disk id at `0x03`; 1.0/1.1 keep the first file's position at `0xFC..0xFE` and the id at `0xFF`; 1.2 stores entries as four 63-byte arrays (address low, address high, length low, length high) at `0x04`. 1.2 adds `0x100` to the stored load address.
- **Sector walking** (`bitfireIterateSector()`): next sector = current + interleave (4), wrapping; if a track ends, advance track and skip 18; from 1.2 onward the interleave is 3 above track 17 and 4 below it. **PR #113 fix:** the directory's "start sector" byte is a count of interleave steps from sector 0, not a sector number. `bitfireIterateFile()` now sets `s.sector = 0` and calls `bitfireIterateSector()` `dirBuf[i+1]` times. Before, a 1.x file could read from a plausible but wrong sector.
- **Block headers:** seven layouts selected by handler parameter (`s_bfHdrFields[7]`): 0.1, 0.2/0.3 (imm0), 0.4/0.5 (BRDT), 0.6/0.7pre (BRDT with swapped load bytes), 0.7 pre debug (adds file number), 0.7, and 1.x. Each header ends in the block length byte; fields include load address low/high, block index, block/BAM address bytes, block-relative byte, and file number as appropriate.
- **Payload order:** bytes go out in **reverse order** within a block (`for (i = offset + blen; i > offset; i--)`). All 256 bytes of a sector are payload; there are no CBM link bytes.
- **Delays and quirks:** 30 ms before a file for revisions below 1.3 (at least Incoherent Nightmare needs it); per-file block delays keyed on the CRC of the previous file: `0x3393` -> 40 ms (stacked), `0x2b90` -> 60 ms (beats).
- **Commands:** `0x00..0x7D` = file index; `0x80` and `0xED` hand over to custom drive code (unsupported, ends the session); `0xEE` skip file (unsupported); `0xEF` next file; `0xF0..0xFE` = request disk with that id; `0xFF` = drive reset (ends the job loop). After receiving a command, DATA is pulled low as busy. Disk change requests compare the requested id with the mounted image's id (`0x03` for 1.2pre1 and later, `0xFF` otherwise) and wait with `waitForDiskChange()` only while another disk is mounted; before PR #113 the loader waited unconditionally and did not compare the id. On `fix/all-protocols` (2026-12-27) the wait loop no longer ends the session when the directory read fails (the `/` step of a mount has no medium to read); it stays in `waitForDiskChange()` until an image is there. The shared `set_cwd()` change in `lib/device/iec/drive.cpp` bumps `mediaGeneration` only after `m_cwd` points at the new medium, so the wake-up reads the new image (the same fix Sparkle needed for its flip; see [sparkle.md](sparkle.md)). This Bitfire disk-change path is still not hardware-tested on `fix/all-protocols`.

### PR #113 fixes in `876562ea` and `c435ee40`

Commit `876562ea` "iec: enable the newer software loaders and make Bitfire work on a real C64":

- Enable `IEC_FP_ULTRABOOT`, `IEC_FP_KRILL`, `IEC_FP_BOOZE`, `IEC_FP_SPINDLE`, `IEC_FP_BITFIRE`, `IEC_FP_SPARKLE`, `IEC_FP_TRANSWARP` in `getSupportedFastLoaders()` and `IECFileDevice::begin()`.
- `bitfire.cpp`:
  - swap the request/data line interpretation (`clkIsRequest` true for DATA/IDATA);
  - directory start sector = interleave steps from sector 0, not a sector number;
  - disk change request compares the disk id instead of waiting blindly;
  - feed the interrupt watchdog (`bitfireFeedWatchdog()`, 250 ms interval, only when `!haveInterrupts`) inside the long wait loops with interrupts off;
  - end the session when ATN and CLK are low together for more than 20 µs (the KERNAL addressing a device, or a computer in reset). The loader's bus lock pulls ATN only; not every cable or board carries RESET, so this is the only sign the computer is gone, and it lets the demo be started again without a Meatloaf restart;
  - `timer_reset()` before each block transfer; raise the block-write timeout from 1000 to 2000 ms and `fastWaitATN(HIGH, 2000)`;
  - move `fileCrc` accumulation after `interrupts()` so the timed payload loop does no CRC work;
  - wrap command receive in `noInterrupts()`; only pull DATA low if a command was actually received;
  - mark `bitfireLoadFile()` `RAMFUNC` in this commit (later undone).
- `clocked.cpp`: mark `fastWaitATN()` and `clockedWriteByte()` `RAMFUNC`; `fastWaitATN()` leaves interrupts as the caller had them via `feed`; `clockedWriteByte()` uses `timeoutMs` on both ATN edges.
- `turbodisk.cpp`: all `*_SLEEP` variants (`KRILL`, `SPINDLE`, `BITFIRE`, `TRANSWARP`) change from `setBusExclusive(dev)` to `dev->setActive(false)` — the drive that receives the sleep upload goes quiet, as on sd2iec.

Commit `c435ee40` "iec: Bitfire: keep IRAM use within the original ESP32's budget":

- `receiveBitfireByte()` is `RAMFUNC` only when **not** `CONFIG_IDF_TARGET_ESP32` (`BF_RECEIVE_FUNC` macro); on the original ESP32 it stays in flash. Comment: the original ESP32 has about 1.3 KB of IRAM left on the tightest boards and the transmit side (`clocked.cpp`) needs it more because the computer samples lines at a fixed time after its own ATN edge.
- `bitfireLoadFile()` is in flash everywhere (the `RAMFUNC` from the previous commit was removed).

### Related PR #113 commits

- `34ed075b` opens HTTP images read-only for block access. Opened `in|out`, the first `read()` issued a new GET from byte 0 and lost the seek, so the first sector read was always 1/0. This affects Bitfire block reads from HTTP-mounted images.
- `cb4003f5` queues TCP console output through an 8 KB stream buffer and a small `tcp_tx` task so printing cannot deadlock lwIP. Output that does not fit is dropped; the session worker drains queued output for up to 500 ms before closing.

## Current state and history

### Hardware verification (PR #113)

Hardware: ESP32-S3 N16R8 (`freenove-esp32-s3-wroom-1`) and a real C64, images mounted over HTTP. Test production: Bitfire 1.2, *Commodore Christmas Demo 2026* (download `https://csdb.dk/release/download.php?id=328912`, issue #112).

Requested sectors were logged and compared with the order given by the demo's directory:

| Start | Result |
|---|---|
| after a Meatloaf restart | loads in the right order |
| in the middle of a load, no Meatloaf restart | old session ends, loads in the right order |
| while the demo plays, no Meatloaf restart | same |
| with drive 9 enabled | drive 9 receives `bitfire sleep` and goes quiet; drive 8 loads normally |

The logged runs were cut off after the first files (up to 9 of 60). Separately, the whole demo was watched on this version and played to the end. With commits 5-7 (Spindle 3) added, the demo still starts and loads its first files in the right order.

Builds: `freenove-esp32-s3-wroom-1`, `lolin-d32-pro` and `fujiloaf-rev0` build; IRAM is tight on the original ESP32 (489 bytes free on `lolin-d32-pro`, 333 on `fujiloaf-rev0`); `test_fastload_detect`: 9 of 9 pass.

### Hardware verification on `fix/all-protocols` (2026-12-26)

Hardware: `lolin-d32-pro` (original ESP32) + C64 Ultimate, PAL, stock C64 Kernal `kernal-901227-03.bin`, U64 SoftIEC drive and Command Interface disabled, Meatloaf drives 9, 10, 16, 29 and 30 slept. Firmware `20261226.23` carries the D64 fix below.

- **Bitfire 1.2 (*Commodore Christmas Demo 2026*):** `/tmp/runs/bitfire_xmas3.log` shows `M-E/U address[0700] crc[2141] - bitfire 12`; the loading screen with the Santa hat logo, the `C` logo in falling snow (`_run45.png`) and the snowflake animation (`_run80.png`) appear with no error lines.
- **Bitfire 1.1 (*50 Plasmas for Free*):** `/tmp/runs/bitfire_plasmas6.log` shows `M-E/U address[0700] crc[1C3D] - bitfire 11`; the `USUAL / 50 PLASMAS FOR FREE` screens appear (`_run15.png`, `_run45.png`, `_run.png`) with no error lines.
- **Bitfire 0.7 (*The Dragonbond*):** `/tmp/runs/bitfire_dragon2.log` shows `M-E/U address[0700] crc[B8E6] - bitfire 07`; the intro graphics (`_run15.png`) and the credits with the dragon logo (`_run45.png`, `_run.png`) appear with no error lines.

**Note on `bitfire.cpp` (2026-12-27, commit `d42819e6` on `fix/all-protocols`):** the disk-change wait loop now tolerates an unreadable directory (see Protocol and implementation). This was not re-tested with Bitfire itself; the three images above were last run before this change.

**Re-verified after the D64 review on 2026-12-27** with the reviewed `D64MStream` change (`sizeIsEstimate()`, chain-bounded `readFile()`, fixed `seek()`): the same three images run again on `lolin-d32-pro`: `/tmp/runs/bitfire_xmas3_review.log` shows `M-E/U address[0700] crc[2141] - bitfire 12` and the demo reached its snowy village scene; `/tmp/runs/bitfire_plasmas_review2.log` shows `crc[1C3D] - bitfire 11` with the OSWALD / `HIT SPACE` screens; `/tmp/runs/bitfire_dragon_review.log` shows `crc[B8E6] - bitfire 07` with the credits and dragon logo. No error lines in any log.

Before the D64 fix, `RUN` did nothing and no `M-W` upload appeared. The demo disks store a deliberately wrong block count of 1 in the directory entry for the 10-sector boot file (CBM DOS reads until the sector chain ends). Meatloaf computed `_size = blocks * 254`, so `LOAD"*",8,1` sent only the first 254 bytes and the Exomizer-style boot stub stopped after starting its decruncher. Fix: `D64MStream` reports a selected entry's `size()` as an estimate (`sizeIsEstimate()`), so `MMediaStream::read()` skips its `_size` cap and `readFile()` follows the sector chain, bounds reads by the last block's last-used byte index and sets the exact size at the chain end. `D64MStream::seek()` walks to the chain end, not to the entry's block count. The directory block count stays the fast estimate, so no chain walk is added to normal opens. Callers that need to trust the length (WebDAV/HTTP transfer and VDrive `fread`) stream until EOF for estimated sizes.

Also needed for these runs: U64's SoftIEC drive / Command Interface must be off, or the Bitfire boot stub prints `MORE THAN 1 DRIVE ON BUS, TURN OFF PLZ!`. Meatloaf drives 9 and 10 were enabled in `.sys/devices.json`, so the earlier `sleep 16,29,30` list missed them.

### Explicitly not tested

- Bitfire versions other than 0.7, 1.1 and 1.2 (0.1, 0.3, 0.4, 0.6, 0.7 pre/debug, 1.0, 1.2 pre1/pre2, 1.3).
- Disk changes on real hardware, the `0x80`/`0xED` custom-drivecode refusal, `0xEE` skip, the sleep variant (`bitfire sleep`) and the remaining productions under `/sd/loaders/bitfire` (`next_round_performers_2026`, `the-lab`).

## Known issues, fixes tried, and next steps

Issues that stopped Bitfire before PR #113, all now addressed on `main`:

1. **Family never started:** `getSupportedFastLoaders()` and `IECFileDevice::begin()` stopped at Sam's Journey. Fixed by `876562ea` (for all newer families).
2. **Request and data lines swapped:** revision 1.2 uses CLK as data and DATA as the request line; pre-PR code had `clkIsRequest` true for the `*CLOCK` variants. Fixed by `876562ea`.
3. **Wrong start sector in 1.x directory:** the byte is an interleave-step count from sector 0, not a sector number; files read from a plausible wrong sector. Fixed by iterating `bitfireIterateSector()` from sector 0.
4. **Disk change hung / wrong disk:** the loader waited for a medium change without checking the disk id; fixed by comparing `dirBuf[idOfs]` with the command and only waiting while it does not match.
5. **Interrupt watchdog reboots:** long waits with interrupts off did not feed the interrupt watchdog. Fixed with `bitfireFeedWatchdog()` in request and lock waits, plus `noInterrupts()` around command receive and `timer_reset()` before block transfers.
6. **Restart without RESET:** ATN+CLK low together for >20 µs now ends the session, so the demo can be started again on setups without a RESET line.
7. **`fastWaitATN()` changed interrupt state:** it could call `interrupts(); noInterrupts();` when called with interrupts on; fixed with `feed = !haveInterrupts`.
8. **`clockedWriteByte()` had no timeout on the ATN-high edges:** fixed (`fastWaitATN(HIGH, timeoutMs)`).
9. **IRAM budget on original ESP32:** `RAMFUNC` on both receive and load paths would not fit; `c435ee40` puts `receiveBitfireByte()` in IRAM only on non-ESP32 and leaves `bitfireLoadFile()` in flash everywhere.

Remaining gaps / next steps:

- Original ESP32 (receive in flash there) is now hardware-verified with 0.7, 1.1 and 1.2.
- Run the remaining productions from `/sd/loaders/bitfire` (`next_round_performers_2026` and `the-lab`) to exercise the other header layouts
- Test real disk changes (the id-comparison path) and the 0.80/0.ED custom-drivecode refusal.
- `bitfireLoadFile()` is in flash everywhere: if a timing-sensitive case shows CRC/bytes problems on an S3 board, inspect whether any flash access slipped back into the timed block loop (the payload loop does no CRC work now, and the CRC loop runs after `interrupts()`). The `fastWaitATN()`/`clockedWriteByte()` helpers are in IRAM.
- No local `fix/bitfire-loader` branch exists; PR #113 is the current state.

## Test media and references

- Test media under `/sd/loaders/bitfire`:
  - directories: `next_round_performers_2026/`, `the-lab/`
  - `the-dragonbond.d64` (Bitfire 0.7 per sd2iec list)
  - `50-Plasmas-for-Free.d64` (Bitfire 1.1)
  - `bitfire-1.1.tar.gz`
- PR #113 hardware demo: *Commodore Christmas Demo 2026* (Bitfire 1.2), `https://csdb.dk/release/download.php?id=328912`. Copied to `/sd/loaders/bitfire/commodore_christmas_demo_2026.d64` on the test board for the 2026-12-26 runs.
- sd2iec reference: `/tmp/sd2iec/doc/bitfire.txt`, `/tmp/sd2iec/src/fl-bitfire.c`.
- Meatloaf source: `lib/bus/iec/protocol/bitfire.cpp`, `clocked.cpp`, `fastload.cpp`, `fastload.h`, `IECConfig.h`, `IECBusHandler.h/.cpp`, `IECFileDevice.cpp`, `lib/device/iec/drive.cpp`, `turbodisk.cpp`, `lib/server/tcpsvr.cpp`.
- PR #113 description and issue #112; commits `876562ea`, `34ed075b`, `cb4003f5`, `c435ee40`, `dc0887c7`, `b488c314`, `9ae1ecae` (the last four are Spindle 3 and the last three do not change Bitfire).
