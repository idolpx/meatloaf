# Transwarp

**Status:** Implemented on `fix/all-protocols`: boot stream, trampoline stages A/B/C, directory response and payload base/buffer streams. Hardware-tested on `lolin-d32-pro` on 2026-12-29 with Fishbomb Side A: boot and all 166 payload blocks transfer (the 36 KB C64 dump from `$0400` differs from the reference image in 104 bytes: 92 in `$0400-$93E8`, plus 12 at `$93EC-$93F3` and `$93FC-$93FF`). With active virtual devices Fishbomb stops at its mute check; with the other devices slept it starts a Krill r192 session and requests Side B's `,+` file. Meatloaf previously rejected that Krill OPEN with `33,INVALID FILENAME`; the raw-filename fix lets it open `,+` and all 37 Side B stream requests in the first pass after mounting `/sd/loaders/transwarp/fishbomb_sideb.d64`, including the literal `T:` entry inside the image and entry 34 (`: .'-...`, 39 blocks) matched by `: .*`. Full playback is confirmed. The demo faded to black and a second pass began after about 6 minutes instead of returning to BASIC; 25 streams of that pass loaded before the capture ended.
**Family:** bus-silence (sleep) variant of the modern demoscene loader set; not Krill's IRQ loader | **Source:** `lib/bus/iec/protocol/transwarp.cpp`, detection tables in `lib/bus/iec/fastload.cpp`, dispatch in `lib/bus/iec/protocol/turbodisk.cpp` | **Branch:** `fix/all-protocols`

## Detection

There is one Transwarp entry in the `M-W` upload CRC table (`lib/bus/iec/fastload.cpp`, gated by `IEC_FP_TRANSWARP`):

| CRC | Variant | Rx/tx |
|---|---|---|
| `0xB20A` | `IEC_FLV_TRANSWARP_SLEEP` = 64 | `IEC_FLRX_NONE` |

Handler-table row (`lib/bus/iec/fastload.cpp`):

| `M-E` address | Variant | Parameter |
|---|---|---|
| `0x030D` | `IEC_FLV_TRANSWARP_SLEEP` | 0 |

`iecFastLoadName(IEC_FLV_TRANSWARP_SLEEP)` returns `"transwarp sleep"`. `IEC_FP_TRANSWARP` = 27 in `lib/bus/iec/IECConfig.h`; it is included in `IEC_SUPPORT_FASTLOAD` / `IEC_SUPPORT_SOFTLOAD` and enables the family bit in `IECBusHandler::getSupportedFastLoaders()` and `IECFileDevice::begin()`.

Load requests are not in the `M-W` upload CRC table, so they log `M-E/U address[0205] crc[FFFF] - none` and reach the `IEC_FLV_NONE` catch-all in `IECBusHandler::runFastLoader()`. `runTranswarpLoader()` is called from that catch-all, whose compile guard now includes `IEC_FP_TRANSWARP` alongside `IEC_FP_ULTRABOOT`, `IEC_FP_SPINDLE`, `IEC_FP_SPARKLE`, `IEC_FP_BOOZE` and `IEC_FP_KRILL`. It accepts only `M-E $0205` commands with one of these payload signatures:

- Boot stage: `cmd[5]==0xA9 && cmd[7]==0x4C && cmd[8]==0x77 && cmd[9]==0xF3` (`lda #<bootcode; jmp $F377`).
- Trampoline: `cmd[5]==0x78 && cmd[6]==0xA9 && cmd[7]==0x7A && cmd[8]==0x8D && cmd[9]==0x02 && cmd[10]==0x18` (`sei; lda #$7A; sta $1802`).

Unmatched `M-E $0205` commands return false and continue through normal command handling.

## Protocol and implementation

- **Sleep request:** unchanged from the existing table path. A loader that wants the bus to itself uploads this routine to every **other** drive on the bus. When the upload CRC matches `0xB20A` and the `M-E` is at `0x030D`, `IECBusHandler::runFastLoader()` handles `IEC_FLV_TRANSWARP_SLEEP` in the group with `IEC_FLV_KRILL_SLEEP`, `IEC_FLV_SPINDLE_SLEEP` and `IEC_FLV_BITFIRE_SLEEP`:

  ```cpp
  case IEC_FLV_KRILL_SLEEP:
  case IEC_FLV_SPINDLE_SLEEP:
  case IEC_FLV_BITFIRE_SLEEP:
  case IEC_FLV_TRANSWARP_SLEEP:
    dev->setActive(false);
    return true;
  ```

  The drive that receives the request goes quiet until RESET. The next RESET wakes it and reloads its persisted enabled flag.
- **Boot stream:** `twFindBootTS()` scans the CBM directory for a `TRANSWARP` entry without the `TW` signature bytes at `e[21..22]`, otherwise it uses the first PRG entry. `runTranswarpLoader()` follows the boot sector chain and sends sectors 3..N of the chain as 254-byte blocks (bytes 2..255 of each sector) using the 2-bit pair protocol with fixed half-microsecond delays for the four pairs and the C64 ACK. The first two chain sectors build the 1541-side boot code and are not sent. After the last block, a successful boot sets the drive's `TW` signature at `$0159` via `transwarpSetSignature(true)`.
- **Trampoline:** on the trampoline signature, the handler disables the ATN interrupt and receives Stage A (60 bytes) and Stage B (559 bytes). It matches the 16-byte pattern at `Stage B + $21F` against the directory (with `*`, `?` and `$A0` rules), checks the `TW` signature and the 8-byte metadata checksum, and returns an 8-byte status+metadata directory response. Directory error codes are `0x62` (not found), `0x64` (missing `TW` signature, MISTYP), `0x71` (checksum error, DIRERR) and `0x66` (bad track/sector, BADTS). It then receives Stage C (813 bytes) and runs the payload stream.
- **Payload stream:** the directory load/end addresses give 223-byte logical blocks. Each block is sent as a 192-byte base stream decoded from the GCR-encoded disk sector plus a 31-byte buffer stream; a 23-entry ring holds recently sent blocks. The payload loop uses the CRC table copied from `Stage C + $12F`, streams the base and buffer timing pairs, and reports progress through `twRunPayload()`. `twPackBufferBlock()` models the C64's per-block decode with `A=0`, storing reverse-order byte states and keeping `twBufCarry` across bytes, blocks and tracks. Offline, all 166 Fishbomb blocks decode back to the expected plain buffer bytes with a continuous carry.
- **IRAM use:** all timed loops are in IRAM (`RAMFUNC`). On ESP32, selected functions use `TW_SIZE_OPT` (`-Oz`), `twDelayHalf` is out-of-line, `twWaitHalf` is inline, and the boot pair helper is shared. The `lolin-d32-pro` build `1.4.114bf7d3` ends IRAM at `0x4009ff68`, leaving 152 bytes free.

## Hardware results

Firmware: `lolin-d32-pro` build `1.4.114bf7d3`, flashed 2026-12-29. Test image: `/sd/loaders/transwarp/fishbomb_sidea_bugfixed_easter_egg.d64` (Side A). Board log:

```text
transwarp: boot TS[18/10] done blocks[29] where[0] blk[30] byte[0] lines[03] t[...]
transwarp: trampoline A[0:60] B[0:559] dir[1:98:00 11 ED 00 04 E8 93 A6] C[0:813] post[1:0:166] fname[2A A0 BD 04 0A 9D 0C 08 E8 D0 F7 EE A1 26 EE A4]
```

- The full `$0400-$93E8` payload was delivered without a `postErr`. The 36 KB C64 dump from `$0400` differed from the reference Fishbomb image in 104 bytes: 92 in `$0400-$93E8` and 12 at `$93EC-$93F3` and `$93FC-$93FF`.
- With the default active virtual devices (`#4 printer`, `#16 network`, `#29 other`), Fishbomb displayed `ERROR: Failed to mute device #16.`; with `#16` inactive the screen showed `ERROR: Failed to mute device #29.`
- With the other virtual devices slept from the console (`iec sleep 4,9,10,11,12,13,14,15,16,29,30`), Fishbomb passed its mute/check stage, started a Krill r192 session (`M-E $0209 crc[B1F6]`) and requested `iecDrive::open(#8, 0, ",+")` while Side A was mounted. Fishbomb is asking for Side B's first file, named literally `,+`; the loader is not at fault. Meatloaf's Krill server sent the raw Krill name through the CBM OPEN parser, which split at the comma and answered `33,INVALID FILENAME` because the name was empty. With the fix that marks Krill named opens as raw directory names, Side A answers `62,FILE NOT FOUND` for `,+`, and after mounting the official Side B image (`/sd/loaders/transwarp/fishbomb_sideb.d64`) the log shows `name[,+]`, `pathInStream[,+]` and a stream created for `,+`. Fishbomb then opened Side B streams in the first pass (including `%` and other raw names) with no `33,INVALID FILENAME` lines. Raw-name lookup stays inside the mounted directory, so the literal Side B entry `T:` opened as a 4,064-byte image file (`pathInStream[t:]`) instead of a host `t:/` path. Raw lookups use `MFSOwner::FileRawName()`, which skips the CBM `/ :` cleanup (moved to `PeoplesUrlParser::normalizeLookupPath()`) so leading colons such as `: .*` are kept; normal lookups keep the cleanup.
- After mounting Side B, Fishbomb opened all 37 Side B stream requests in the first pass (from `,+` at board log 37.03 to the last request, `\xf4  *` (4,826 bytes), at 365.88), with no `FILE NOT FOUND` replies after the mount and no `33,INVALID FILENAME`, `block send failed`, `request wait failed`, `transfer failed` or `read(): Error` lines. The wildcard request `: .*` at 327.58 matched entry 34 (`: .'-...`) with `pathInStream[: .*]`, `seekPath(): blocks[39] size[9906]`, and a 9,906-byte stream.
- After the last first-pass file the demo did not return to BASIC. The next pass started at board log 401.64, 35.8 s after the last first-pass request and about 6 minutes after the first pass began, and opened 25 streams before the capture ended. Sampled frames across the loop boundary showed normal graphics, a pure black frame at 09:05:23 (about 22 s after the last request), and new monochrome then green graphics at 09:05:48 and 09:05:58 after the second pass began. The earlier continuous capture showed the fade through dim fragments to black over about 20 s (with brief bright green/white bands).
- Sleeping a virtual device from the console keeps it inactive until reset/reboot.
- VDrive-enabled opens (`VD+`): the raw-name bypass is also implemented for VDrive (`vdrive_iec_open_raw()`), but a hardware run on 2026-12-29 did not reach the Krill `,+` open. Side A's VDrive opened `*` and the Transwarp boot ran (`boot TS[18/10] done blocks[29]`), then the 41-byte drive-memory command (`M-R $0159 ...`) was routed to VDrive (log: `M-R 0159 77 (might need TDE)`) instead of the Meatloaf drive-memory path, and the C64 stopped. The VDrive raw open is not hardware-verified.

## Known issues, fixes tried, and next steps

- **Other productions untested.** Only Fishbomb has been run with the Transwarp loader.
- **Sleep request:** the existing `0xB20A` / `0x030D` sleep handler is present, but no separate Transwarp sleep upload hardware test is recorded.
- **Platforms:** payload timing uses ESP32 cycle counters; non-ESP builds were not hardware-tested.

## Test media and references

- Test media: `/sd/loaders/transwarp/fishbomb_sidea_bugfixed_easter_egg.d64` (Side A, moved from `/sd/loaders/krill` on 2026-12-26) and `/sd/loaders/transwarp/fishbomb_sideb.d64` (Side B, MD5 `38b26421906c35301ece285187b4c50d`); see [transwarp/fishbomb.md](transwarp/fishbomb.md).
- `docs/superpowers/specs/2026-08-23-fastloader-framework-design.md`
- `AGENTS.md`: 2026-08-23/24 fast loader entries; Important Notes on `*_SLEEP` and bus-exclusive mode
- sd2iec: `/tmp/sd2iec/src/doscmd.c` (`{ 0xb20a, FL_TRANSWARP_SLEEP, RXTX_NONE }`, `{ 0x030d, FL_TRANSWARP_SLEEP, bus_sleep, 0 }`), `/tmp/sd2iec/src/fastloader.h` (`FL_TRANSWARP_SLEEP`), `/tmp/sd2iec/doc/krills-loader.txt` (distinguishes Transwarp from Krill's IRQ loader)
- Commits: `ab1b9c96` (tabulated detection), `876562ea` (PR #113 enable + sleep change), `9ae1ecae` (PR #113 merged into `main`); Transwarp loader work is on `fix/all-protocols`
