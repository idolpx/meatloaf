# Booze Design loader

**Status:** The family is enabled on `main` by PR #113 (commit `876562ea`), but Booze is explicitly listed as **not tested** in that PR. The remaining Booze fixes from `fix/booze-loader` (commit `5647c97d`, tested against `PartyPaag.d64` on 2026-12-22) are merged into combined branch `fix/all-protocols`; the `clocked.cpp` conflict was resolved by keeping PR #113's `feed` guard and Booze's `waitForDiskChange()` polarity fix.

**Family:** software session loader | **Source:** `lib/bus/iec/protocol/booze.cpp`, `lib/bus/iec/protocol/clocked.cpp`, dispatch in `lib/bus/iec/protocol/turbodisk.cpp` | **Branch:** `fix/booze-loader` (merged into `fix/all-protocols`)

## Detection

- Family id: `IEC_FP_BOOZE` = 23 (`lib/bus/iec/IECConfig.h`); variant `IEC_FLV_BOOZE` = 39 (`lib/bus/iec/fastload.h`).
- CRC table (`fastload.cpp`): two CRCs map to `IEC_FLV_BOOZE` with rx/tx `IEC_FLRX_NONE`:
  - `0x0c48`
  - `0x5f66`
- Handler table (`fastload.cpp`): two `M-E` addresses map to `IEC_FLV_BOOZE`, parameter 0:
  - `0x0373`
  - `0x04b8`
- Booze has no `*_SLEEP` variant; its "bus lock" is a protocol command (`0xFF` in the directory protocol), not a drive-sleep upload.
- **Catch-all gap on `main`:** a real upload such as `PartyPaag.d64` logs `M-E address[020B] crc[FFFF] - none`, which reaches the `IEC_FLV_NONE` catch-all case. On `main` that case tries only Ultraboot, Spindle and Sparkle, so Booze is not started. The local `fix/booze-loader` branch adds a Booze catch-all in `turbodisk.cpp` after those three, checking the `M-E` command CRC (init `0xFFFF`, over bytes from index 5 up to, not including, `cmdLen-2`):
  - `cmdLen==0x29` and CRC `0xe711` or `0xab17`
  - `cmdLen==0x27` and CRC `0xf674`
  - `cmdLen==0x26` and CRC `0xf700`
- PR #113 commit `876562ea` added `IEC_FP_BOOZE` to both `IECBusHandler::getSupportedFastLoaders()` and `IECFileDevice::begin()`. Before that the family stopped at Sam's Journey in both places: it was detected but never started.

## Protocol and implementation

Booze is a block server with two addressing schemes, chosen once at session start by `boozeFindDir()`:

- If track 18 has a valid directory sector (checked in order sectors 9, 12, 6; sector 6 is rejected unless `dirBuf[0] == 1`, for Andropolis), the host sends a file index and the loader looks up the track/sector pair in that resident directory buffer.
- If there is no directory sector, the host sends the track and sector directly.

Session flow (`runBoozeLoader()`):

1. Disable the ATN interrupt, assert DATA low as busy, run `boozeFindDir()`, keep `dirBuf[256]` resident because `m_buffer` is used for outgoing sectors.
2. Wait for ATN low, receive one command byte with `receiveBoozeByte()`.
3. Directory protocol: `cmd < 0x80` selects file entry `cmd` (`dirBuf[cmd*2]`, `dirBuf[cmd*2+1]`); `cmd == 0xFF` runs `boozeBusLock()`; any other `cmd >= 0x80` is a disk-id request (`cmd & 0x7F`).
4. Track/sector protocol: command `0` asks for the disk id first. The loader reads 18/0 and sends a block starting at offset `0xFF`, waits for the next command, and repeats while the host keeps sending `0` (wrong disk); a non-zero command is the first track.
5. `boozeSendFile()` walks the block chain through `epyxReadSector()`. A block is sent from `boozeSendBlock()`: byte 255 is the last when link byte 0 is non-zero; otherwise link byte 1 is the last byte. After the block, DATA goes low as busy.
6. After a file has been sent, the loop returns to wait for the next command. A requested first track of 0 ends the session, as do ATN/RESET abort and a cancelled media wait.

Low-level details:

- `receiveBoozeByte()`: one bit per ATN transition taken from CLK, least significant bit first, byte assembled right-to-left; DATA is left asserted.
- Sending uses `clockedWriteByte()` from `clocked.cpp` (shared with Bitfire): two bits per ATN transition, CLK gets the low bit and DATA the next bit, set bits release their lines, LSB pair first. The last pair is deliberately left unacknowledged; `boozeSendBlock()` waits for the closing ATN high edge.
- `boozeBusLock()`: ignores the bus until ATN shows low/high/low/high with each phase at most 30 µs, then asserts DATA for 18 µs as the answer.
- Per-release block delays are keyed on the CRC of the **previous** file (straight from sd2iec):
  - `0x3562` -> 120 ms (the elder scrollers)
  - `0x19b2` -> 120 ms (uncensored)
  - `0xd41b` -> 240 ms (smart girls hate booze)
  - `0xe529` -> 240 ms (andropolis)
  - Every file also gets a 60 ms delay before its first block (needed by Neon, Edge of Disgrace, The Elder Scrollers).
- Disk flips use `IECBusHandler::waitForDiskChange()` (`clocked.cpp`), which samples `IECDevice::mediaGeneration()`. The local branch matches the requested disk id at 18/0 offset `0xFF` before acknowledging and reloading the directory.
- Booze has no custom drive-code path here; the loader does not use the sector bitmap or async jobs of Spindle.

## Current state and history

### Local branch `fix/booze-loader` (merged into `fix/all-protocols`)

Commit `5647c97d` "fix: finish Booze loader support" (Jaime Idolpx, 2026-12-22) touches three files:

- `booze.cpp`:
  - Changes host-reset detection after a received command from `if (!readPinATN()) break;` to `if (readPinATN()) break;` (ATN high means the host gave up/reset).
  - Implements disk-id matching: a disk request (`cmd & 0x7F`) loops reading 18/0 until `m_buffer[0xFF] == diskId`, waits with `waitForDiskChange()` while it does not match, reloads the directory sector if one is in use (or calls `boozeFindDir()` again), then acknowledges with DATA high, waits for ATN high, and pulls DATA low.
  - Updates the header comment: disk flips are now supported using the device's media generation counter.
- `clocked.cpp`:
  - `fastWaitATN()` feeds the interrupt watchdog only when `!haveInterrupts`.
  - `waitForDiskChange()` fixes the ATN polarity: "ATN high means the computer has given up waiting" (`if (readPinATN() || !isResetPinIdle()) return false;`).
- `turbodisk.cpp`:
  - Adds the Booze catch-all inside the `IEC_FLV_NONE` case (conditions listed under Detection), so an `M-E 0x020B` upload with an unrecognised CRC can enter `runBoozeLoader()`.

Evidence from the 2026-12-22 hardware runs (`/tmp/meatloaf_booze*.log`, `PartyPaag.d64`): before the catch-all the log shows `startFastLoader(): M-E address[020B] crc[FFFF] - none`; after the fixes `runBoozeLoader()` starts with `dirSector[9]`, receives commands (`B1`, `0A`..`0E`) and reports a CRC for each file. The run captured in `meatloaf_booze5.log` completed the file request sequence.

### PR #113 comparison

PR #113 (`bitfire-real-c64` by katyapaki, merged into `main` at `9ae1ecae`) and the local Booze branch overlap in `clocked.cpp` and `turbodisk.cpp`, but cover different parts:

- Both enable Booze (PR #113 does it in `getSupportedFastLoaders()` and `IECFileDevice::begin()`).
- `fastWaitATN()` watchdog feed: local branch adds `!haveInterrupts`; PR #113 adds an explicit `feed = !haveInterrupts` and also marks `fastWaitATN()` and `clockedWriteByte()` `RAMFUNC`. PR #113's version supersedes the local `fastWaitATN()` edit.
- `clockedWriteByte()`: PR #113 adds `timeoutMs` on the ATN-high edges too (local Booze branch left that edge at timeout 0).
- `*_SLEEP`: PR #113 changes all four sleep variants (`KRILL`, `SPINDLE`, `BITFIRE`, `TRANSWARP`) to `dev->setActive(false)`. Booze has no sleep variant, so this does not change Booze itself. The local branch has no such change.
- PR #113 does **not** include the Booze catch-all in `turbodisk.cpp`, the `waitForDiskChange()` ATN polarity fix, or the `booze.cpp` disk-id matching. Those remain only on the local branch.
- PR #113 lists Booze under "Not tested" (enabled but not run). The local fixes therefore still need to be rebased and verified on the merged firmware.

### Related PR #113 infrastructure changes

- `34ed075b` opens HTTP images read-only for block access (the first sector read previously lost its seek and returned 1/0). This affects any loader walking sectors from an HTTP-mounted image.
- `cb4003f5` queues TCP console output through a `tcp_tx` task to avoid deadlocking lwIP when printing.
- `876562ea` also changed `*_SLEEP` in `turbodisk.cpp` from `setBusExclusive(dev)` to `dev->setActive(false)` for the four sleeping families.

## Known issues, fixes tried, and next steps

- **Main still lacks the Booze catch-all.** Without it, titles whose `M-E` is accepted only through the `IEC_FLV_NONE` catch-all (as `PartyPaag.d64` was) do not start on `main`, even though the family is now enabled.
- **Main still has the old `waitForDiskChange()` ATN polarity** and the old `booze.cpp` disk-change loop (`if (!readPinATN()) break;`). Disk swaps on main will not behave as tested locally.
- **Local branch is stale.** It is based on `2eb0b923` (old `main`), not rebased. Rebase onto current `main`; drop the `fastWaitATN()` duplicate now covered by PR #113; keep the skip-safe parts: Booze catch-all, disk-id matching, `waitForDiskChange()` polarity fix. Re-test the build (`lolin-d32-pro` and an S3 environment) and `test_fastload_detect`.
- **Hardware coverage is thin.** Only `PartyPaag.d64` was exercised in the local logs. At least one quirk-table title (e.g. `ad_astra_per_alas_porci.d64`, `TRIAD-Kinetics.d64`) and a multi-disk title should be tried. Disk flips, `bus lock`, and the directory-less track/sector protocol have not been tested on hardware from what is recorded.
- **Catch-all ordering:** the Booze catch-all runs after Ultraboot, Spindle and Sparkle. Keep that order so none of those loaders loses its command; verify with the detection test.
- The `boozeFindDir()` implementation has a harmless-looking dead local variable (`padded` assigned but unused); do not treat that as a functional issue.

## Test media and references

- Test images under `/sd/loaders/booze`:
  - `PartyPaag.d64` (used in the local hardware logs)
  - `30years(Bugfixed).d64`
  - `ad_astra_per_alas_porci.d64`
  - `TRIAD---WateringAFlower-Fjalldata2025-Compo.d64`
  - `TRIAD-Kinetics.d64`
  - `TRIAD-Zeitgeist.d64`
  - `CodeboysAndEndians_1.d64`, `CodeboysAndEndians_2.d64`
  - `LoaderTest.zip`, `BoozeLoader_1.0.zip`
- sd2iec reference: `/tmp/sd2iec/src/fl-booze.c`, `/tmp/sd2iec/doc/boozeloader.txt`.
- Meatloaf source: `lib/bus/iec/protocol/booze.cpp`, `clocked.cpp`, `fastload.cpp`, `fastload.h`, `IECConfig.h`, `IECBusHandler.h`, `IECFileDevice.cpp`, `turbodisk.cpp`.
- Local logs: `/tmp/meatloaf_booze.log` .. `/tmp/meatloaf_booze_final.log`.
- Commits: local `5647c97d` (`fix/booze-loader`); main PR #113 commits `876562ea`, `34ed075b`, `cb4003f5`, `c435ee40`, `dc0887c7`, `b488c314`, `9ae1ecae`.
