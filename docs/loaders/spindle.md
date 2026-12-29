# Spindle 2.x and 3.x loader

**Status:** Spindle 3 is fixed on `main` by PR #113 (commits `dc0887c7`, `b488c314`, `9ae1ecae`) and hardware-tested with *15 Years of Scene Spirit* by lft on an ESP32-S3 N16R8 and a real C64. Spindle 2.x is enabled on `main` by PR #113 but **not tested** there. The local branch `fix/spindle-loader` (commits `0fdad431`, `aff35b27`, tested with `2_years_slackers.d64`) is unmerged, based on old `main` (`9f89f6f8`), and largely superseded by PR #113; it was not merged into `fix/all-protocols` for that reason.

**Family:** software session loader | **Source:** `lib/bus/iec/protocol/spindle.cpp` (2.x), `lib/bus/iec/protocol/spindle3.cpp` (3.x), shared `clocked.cpp` and dispatch in `turbodisk.cpp` | **Branch:** `fix/spindle-loader` (unmerged); PR #113 is on `main`

## Detection

- Family id: `IEC_FP_SPINDLE` = 24 (`IECConfig.h`). Variants: `IEC_FLV_SPINDLE_SLEEP` = 40, `_21` = 41, `_22` = 42, `_23` = 43, `_3` = 44 (`fastload.h`; `_3` is defined but not referenced elsewhere; `runSpindleV3Loader()` is called directly from `runSpindleLoader()`).
- CRC table (`fastload.cpp`): only the sleep upload has a CRC row: `0x1fdc` -> `IEC_FLV_SPINDLE_SLEEP` (handler `0x0403`, param 0).
- Handler table: `0x0403` -> `IEC_FLV_SPINDLE_SLEEP` (param 0). Spindle otherwise arrives through the generic catch-all rows (`{0x020b, IEC_FLV_NONE, 1}`, `{0x0205, IEC_FLV_NONE, 1}`, `{0x020a, IEC_FLV_NONE, 2}`, `{0x0209, IEC_FLV_NONE, 0}`, ...). In `runFastLoader()`'s `IEC_FLV_NONE` case the order is Ultraboot, Spindle, Sparkle; the first that claims the command wins.
- `runSpindleLoader(cmd, cmdLen)` claims only `cmdLen == 0x17` or `cmdLen == 0x29`. It computes a CRC-16 (init `0xFFFF`) over bytes from index 5 up to, not including, `cmdLen-2`:
  - `0x6027` -> Spindle 3.x (`runSpindleV3Loader()`)
  - `0xe438` -> Spindle 2.x; version is found later from the init sector
  - `0x2c76` -> Spindle 2.3 with custom drive code
  - anything else -> decline (returns false so another catch-all can try)
- Spindle 2.x version hash (`spindleDetectVersion()`, CRC over init sector bytes `0x00..0xF6`):
  - `0x889e` -> 2.1
  - `0xd126` -> 2.2
  - `0x7ee2` -> 2.3
- PR #113 commit `876562ea` added `IEC_FP_SPINDLE` to `IECBusHandler::getSupportedFastLoaders()` and `IECFileDevice::begin()`, and changed all `*_SLEEP` variants in `turbodisk.cpp` to `dev->setActive(false)` (the receiving drive goes quiet until RESET). Before PR #113 the family stopped at Sam's Journey and was never started.
- Sleep is uploaded to every drive except the loader's drive; with drive 9 enabled, drive 9 receives `spindle sleep` and goes quiet.

## Protocol and implementation

### Shared

Spindle 2.x and 3.x share only the three-byte sector bitmap (21 sectors, one bit per sector; helper `sp*FakeCommand()` / `sp*NextSector()`) and the general "drive walks the disk itself" model. They are separate loaders with separate encodings.

### Spindle 2.x (`spindle.cpp`)

- The host sends a 3-byte command that is a bitmap of the sectors it wants from the current track. The drive sends each requested sector in turn; the next command is carried inside the data: the XOR checksum of a 256-byte block carries bit 7 to say it is a command, and the other two command bytes are `buffer[0]` and `buffer[0] ^ buffer[1]`.
- A block is 256 bytes plus the XOR checksum byte. Bits are shuffled in the order `5 7 4 6 0 2 1 3` (`s_spEncoding`: `{1<<3, 1<<1, 1<<2, 1<<0, 1<<6, 1<<4, 1<<7, 1<<5}`) and the byte is inverted. 2.1 signals ready on CLK; 2.2 and 2.3 signal ready on DATA.
- **Init sector:** 18/17. Its continuation fields hold the first command (`0xFD..`) and side id (`0xF7..`); 2.3 stores the next side id backwards (`0xFC-i`). The init sector is not sent as data; after reading it the loader moves to track 1 with the command taken from it. Track only advances by one (`NEXTTRACK`) and skips directory track 18 (`while (++track == 18) ;`).
- **Running status/EOF:** both lines are checked for EOF1 and both are driven low to acknowledge, then ATN low/high completes the cycle. 2.1 always releases both lines after EOF2, so its reset check cannot work — a reset during EOF1 on 2.1 hangs until a second reset, as in sd2iec.
- **Disk flips:** when the init sector is requested again after the first time, the new side must carry the expected side id; otherwise the loader waits with `waitForDiskChange()`. A flip request sets `track = 18`, re-reads 18/17 and forces EOF1.
- **Reset/custom drive code:** a command with no sector bits and the reset bit (`SP_CMD2_RESET`, bit 5) ends the session; 2.3's custom-drivecode variant reuses the same bit and is unsupported too.
- **Retries:** `spindleSendBlock()` waits for the host's acknowledgement for up to 10 ms and sends the whole block again if nothing arrives. It checks `/RESET` while waiting.
- `timer_init()` was added to `runSpindleLoader()` by the local branch (`0fdad431`); it is not in `spindle.cpp` on `main`.

### Spindle 3.x (`spindle3.cpp`)

- A sector is cut into length-prefixed **units** walked backwards from the end of the 256-byte buffer. A **continuation record** at the end (`0xFF-2` onward) carries the next 3-byte command and the **postponed units** that are sent only at the end of a job. When nothing is postponed, a dummy unit (length 3) is stored so the send path is uniform. `SP3_PP_LEN = 0x60-3`.
- Sector flags (`m_buffer[0]`): `SP3_FLAG_FULLSECT` (bit 7) starts units at 0; `SP3_FLAG_CONTREC` (bit 6) starts at `spindleCopyCR()`'s returned position.
- Commands: 3-byte bitmap plus flags `SP3_CMD_NEWJOB` (bit 7), `SP3_CMD_NEXTTRACK` (bit 6), `SP3_CMD_ONDEMAND` (bit 5).
- **Init sector:** 18/17, handled specially. Its continuation record carries the command for track 1; the loader sets `s.track = 1` and continues with that record rather than restarting with the command that read 18/17. Next side id is at `0xF9`. `SP3_FLIP_SECTOR` is 5; `SP3_ASYNC_SECTOR` is 6.
- **Async jobs:** the computer can interrupt a transfer to request a job by number: 7 bits, MSB first, clocked on ATN with CLK carrying the data. The loader reads sector 6 of track 18: track is stored as a **half-track** at `m_buffer[0x80-job]` (shifted right by 1 on the way out), and the sector bitmap is at `m_buffer[0x40-job]`. The command is then marked `ONDEMAND`. A request for another job is also accepted right after the postponed units.
- **Encoding:** bits are shuffled `3 1 2 0 4 5 6 7` (`s_sp3Encoding = {1<<3, 1<<1, 1<<2, 1<<0, 1<<4, 1<<5, 1<<6, 1<<7}`) and bytes are XORed with `0x7F` instead of being inverted. PR #113 marks the encoding table `DRAM_ATTR` so timing does not fetch it from flash.
- **Quirk:** CRC `0xebd1` -> 40 ms block delay (mojo, 26th job on side 4, continuation record at `0x19/0x06`).
- **Reset detection without RESET line:** `spindleV3WaitRequest()` waits for the host to pull CLK low while a demo is running; ATN stays low throughout, so ATN high for more than 1 ms ends the session (computer reset). Reset can also end the session at other waits via `isResetPinIdle()`.
- **Timing-sensitive path:** PR #113 (`b488c314`, `9ae1ecae`) rewrote unit sending so the computer reads the status lines in time:
  - `SP3_WRITE_FUNC(name)` expands to plain `name` on `CONFIG_IDF_TARGET_ESP32` and `RAMFUNC(name)` elsewhere (original ESP32 keeps IRAM for the shared transmit side). `s_sp3Encoding` is `DRAM_ATTR`.
  - `spindleV3WriteByte()` has a timeout on both ATN edges (`fastWaitATN(HIGH, timeoutMs)` as well as LOW).
  - `spindleV3WaitComputer(bool &async)` keeps interrupts off, waits ATN high with no timeout, waits 5 µs, resets the timer, and samples the lines. If DATA is still high and CLK is low, the host is requesting another job: it pulls DATA low immediately (the host goes on to clock the job number if DATA is not low within ~40 µs) and sets `async`. DATA high and CLK high means reset -> false.
  - `spindleV3SendUnit()` sends length via `clockedWriteByte()`, then bytes from last to first XOR `0x7F`, waits ATN high (1000 ms), and sets DATA = `!more` and CLK = `!chain` immediately (the computer reads status about 14 µs after the last ATN edge), then waits ATN low, DATA low, CLK high.
  - `spindleSendUnits()` drops interrupts around the timed part, marks job CRC after `interrupts()`, calls `spindleV3WaitRequest()` before postponed units, and exits early when `s.async` is set (both after regular units and after postponed units), diving back to the async sector.
  - `spindleReceiveJobNo()` runs with interrupts off and resets the timer; error paths restore interrupts.
  - `runSpindleV3Loader()` handles the init-sector continuation record directly and accepts an async request after postponed units (`s.track = 18`, fake command for sector 6, continue).

## Current state and history

### PR #113 Spindle 3 work (on `main`)

- `dc0887c7` "take over the command in the init sector":
  - After reading 18/17, the loader restarted with the command that had asked for that sector, so it read sector 17 of track 1 and the computer waited forever. Fix: continue with the init sector's continuation record.
  - No interrupts between the computer releasing ATN and the first bits.
  - End the session when ATN goes high while waiting for a request (setups without RESET).
  - Time out inside a unit instead of waiting forever.
  - Answer a request for another job right after the postponed units.
  - Simulation result: the demo's own loader (lft's *15 Years of Scene Spirit*) leaves the same C64 memory as the original 1541 drive code for all 21 jobs, jobs by number and a disk flip.
- `b488c314` "send units from IRAM, with the status ready beforehand":
  - The computer reads status ~14 µs after the last ATN edge. On a real C64, DATA was sometimes late because that was computed after the edge by code in flash; the computer then took the load as finished. Fix: `spindleV3SendUnit()` with status lines set immediately, `s_sp3Encoding` in DRAM, `SP3_WRITE_FUNC` IRAM rule on S3 only.
- `9ae1ecae` "answer a request for another job in time":
  - The computer signals a request by releasing ATN for ~40 µs and goes on to clock the job number if DATA is not low. The answer previously returned through flash with interrupts on, so the request was lost and CLK (then a data bit) was taken for reset. Fix: `spindleV3WaitComputer()` pulls DATA low at once and `spindleReceiveJobNo()` receives with interrupts off.
- Hardware test (ESP32-S3 N16R8 `freenove-esp32-s3-wroom-1`, real C64, images over HTTP), *15 Years of Scene Spirit*:
  - start: loads, first tune plays;
  - 9 tune changes, 8 different tunes: all loaded;
  - restart while a tune plays without Meatloaf restart: loads again;
  - restart in the middle of a load without Meatloaf restart: old session ends, loads again.
- Simulation: all 21 jobs in sequence with several timings; jobs 1-17 requested by number with the demo's own routine (four with 0-60 µs extra delay, others with 40 µs; without commit 7 the three tried fail from 40 µs); a disk flip.
- Builds: `freenove-esp32-s3-wroom-1`, `lolin-d32-pro`, `fujiloaf-rev0`. IRAM tight on original ESP32: 489 bytes free on `lolin-d32-pro`, 333 on `fujiloaf-rev0`. `test_fastload_detect`: 9 of 9 pass.
- PR #113 explicitly lists as **not tested**: original ESP32 hardware (there `receiveBitfireByte()` and the new Spindle 3 functions run from flash, so the commit 6/7 timing problems may still occur), Krill, Spindle 2, Sparkle, Booze, Ultraboot; Transwarp (detection only); disk changes on real hardware; Bitfire versions other than 1.2; other Spindle 3 demos.

### Local branch `fix/spindle-loader` (unmerged)

Base: old `main` at `9f89f6f8`; not rebased. Commits by Jaime Idolpx, 2026-12-22:

- `0fdad431` "fix: finish Spindle 3.x loader support":
  - Enable Spindle: add `IEC_FP_SPINDLE` to `IECBusHandler::getSupportedFastLoaders()` and `IECFileDevice::begin()`.
  - Handle `IEC_FLV_SPINDLE_SLEEP` in `turbodisk.cpp` by `dev->setActive(false)` (leaving the other sleep variants on `setBusExclusive()`).
  - Add `timer_init()` to `runSpindleLoader()` (2.x) and `runSpindleV3Loader()`.
  - `clocked.cpp`: feed the watchdog in `fastWaitATN()` only when `!haveInterrupts`; give `clockedWriteByte()`'s ATN-high edge a 5000 ms timeout.
  - Mark `spindleV3WriteByte()` and `spindleSendUnits()` `RAMFUNC` unconditionally.
  - Delay 1000 µs at the start of postponed units; change unit-length/pos bookkeeping so both chain heads run; set status lines immediately after ATN high; remove `restart = true` on the init sector.
- `aff35b27` "fix: wait for CLK release before postponed Spindle units":
  - Remove the 1000 µs delay.
  - Add an explicit wait for the open-collector CLK line to rise (up to 20 × 1 µs) before the `while (readPinCLK())` request wait in postponed units. The previous fast poll read the old low level as the host's request and sent the next unit before the host finished checking the chain-head status; the first chain head (`9AFE`) was skipped while the second (`1940`) ran. Tested against `2_years_slackers.d64` (`/tmp/meatloaf_spindle*.log`).

### Local branch vs PR #113 on Spindle 3

| Topic | Local `fix/spindle-loader` | PR #113 (on `main`) |
|---|---|---|
| Enable family | `getSupportedFastLoaders` + `begin()` | same (`876562ea`), plus other newer families |
| Sleep | special-cased Spindle to `dev->setActive(false)` | all four `*_SLEEP` variants use `dev->setActive(false)` |
| Init sector handling | removed `restart = true` on init sector | full fix in `dc0887c7`: continue with continuation record, no restart; comment explains track 1 command comes from it |
| Chain heads / status | removed delay; fixed unitLen/pos order; status set after busy-wait ATN high; added 20 µs CLK-release wait before postponed requests | `spindleV3SendUnit()` (length + reversed bytes + immediate status), `spindleV3WaitComputer()`, `spindleV3WaitRequest()` with ATN-high reset timeout 1 ms; no explicit 20 µs CLK-release loop |
| IRAM | `RAMFUNC` unconditionally on `spindleV3WriteByte` and `spindleSendUnits` | `SP3_WRITE_FUNC` keeps those in flash on original ESP32 (S3 only in IRAM); `s_sp3Encoding` in DRAM; IRAM budget respected (PR reports 489/333 bytes free on original ESP32) |
| Job request (async) timing | not addressed beyond existing `readPinDATA()` check | `spindleV3WaitComputer` detects request, pulls DATA low immediately; `spindleReceiveJobNo` with interrupts off; request accepted after postponed units too |
| Timeouts | `clockedWriteByte` high-edge timeout changed to 5000 ms in `clocked.cpp`; spindleV3WriteByte low edge only | `clockedWriteByte`/`fastWaitATN` use caller `timeoutMs` on both edges; `spindleV3WriteByte` uses timeout on both edges; unit waits time out |
| `timer_init()` | added in `spindle.cpp` and `spindle3.cpp` | not present in `spindle3.cpp` (`timer_reset()` only; ESP32 `timer_*` uses the cycle counter) |
| Disk flips / ATN reset | relies on existing `waitForDiskChange`; no ATN-high reset wait | ATN high >1 ms in `spindleV3WaitRequest` ends session; disk flip tested in simulation |

PR #113 is the hardware-verified implementation for Spindle 3 and should be treated as authoritative. The local branch's overlapping Spindle 3 edits are superseded; keeping its unconditional `RAMFUNC` would exceed the original ESP32 IRAM budget that PR #113 was careful to preserve. If the local branch is retained, rebase it and keep only the parts still absent from `main` — notably `timer_init()` for Spindle 2.x if a 2.x hardware test shows it is needed, and any 2.x-specific fix. The local branch is stale and unmerged; it must not be merged as-is.

## Known issues, fixes tried, and next steps

- **Spindle 2.x is untested on hardware.** Its code is enabled on `main` but PR #113 did not run any 2.x demo. Test at least `2_years_slackers.d64` (used successfully with the local Spindle 3 branch) and a 2.1/2.2/2.3 release from `/sd/loaders/spindle`.
- **Original ESP32 risk:** on `CONFIG_IDF_TARGET_ESP32` the Spindle 3 send functions run from flash (`SP3_WRITE_FUNC`), and PR #113 says the commit 6/7 timing problems may still occur there. Hardware with original ESP32 has not been tested.
- **Not tested:** other Spindle 3 demos, disk changes on real hardware (simulation only), and the interaction with other loaders that share the catch-all since PR #113 enabled all newer families at once.
- **Local branch hygiene:** `fix/spindle-loader` is based on old main (`9f89f6f8`) and conflicts with PR #113 in `spindle3.cpp`, `IECBusHandler.cpp`, `IECFileDevice.cpp`, `clocked.cpp`, `turbodisk.cpp`. Rebase/PR or drop it; do not keep its unconditional `RAMFUNC` on original ESP32.
- **IRAM:** after PR #113, original ESP32 boards have only 489 bytes free on `lolin-d32-pro` and 333 on `fujiloaf-rev0`; adding more `RAMFUNC` code without freeing IRAM will overflow `iram0_0_seg`.

## Test media and references

- Test images under `/sd/loaders/spindle` (all `.d64` unless noted):
  - `2_years_slackers.d64` (local branch test)
  - `Sprite Bukkake.D64`, `rfd.d64`, `disk-release.d64`
  - `Bonzilloscope-disk1_BZ.d64` .. `disk4_BZ.d64`
  - `MeetCrest_Side1.D64`, `MeetCrest_Side2.D64` (196608 bytes)
  - `hexed1.d64`, `hexed2.d64`
  - `Dryfall_Side1_RC5.d64`, `Dryfall_Side2_RC5.d64`
  - `phonics-is-back-0606-temp-final-v2.d64` (196608 bytes)
  - `Amanita_by_Samar_Disk_A.d64`, `Amanita_by_Samar_Disk_B.d64`
  - `defeest-kloten_met_de_broodtrommel.d64`
  - `op_eindhoven.d64`
- PR #113 hardware test demo: *15 Years of Scene Spirit* by lft (not in `/sd/loaders/spindle`; download link in PR #113 description: `https://csdb.dk/release/?id=214552`).
- sd2iec reference: `/tmp/sd2iec/doc/spindle.txt`, `/tmp/sd2iec/src/fl-spindle.c`; local copy of Spindle 3.1 source at `/tmp/spindle_src/spindle-3.1`.
- Meatloaf source: `lib/bus/iec/protocol/spindle.cpp`, `spindle3.cpp`, `clocked.cpp`, `fastload.cpp`, `fastload.h`, `IECConfig.h`, `IECBusHandler.h/.cpp`, `IECFileDevice.cpp`, `lib/device/iec/drive.cpp`, `turbodisk.cpp`.
- Logs: `/tmp/meatloaf_spindle*.log`, `/tmp/meatloaf_spindle_fix.log`, `/tmp/meatloaf_spindle21.log`.
- Commits: local `0fdad431`, `aff35b27` (`fix/spindle-loader`); PR #113 on `main`: `876562ea`, `34ed075b`, `cb4003f5`, `c435ee40`, `dc0887c7`, `b488c314`, `9ae1ecae`.
