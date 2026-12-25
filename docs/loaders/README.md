# Meatloaf fast loaders — documentation index

This directory documents every fast loader Meatloaf knows about: what it is, how detection works, what the current code does, what has been tested on real hardware, and what remains open. The detailed per-loader documents are the source of truth; this page is the index and shared context.

Last updated: 2026-12-25, after GEOS 64 boot was fixed and hardware-verified on `fix/geos-loader`. ELoad1 was skipped for now; N0SD0S is paused with its history saved; the next loader in the loop is **GI Joe**.

## Loader documents

The loader loop follows the directories under `/sd/loaders` on the test board. Current order:

`samsjourney -> mmzm -> uload3 -> dreamload -> nippon -> spindle -> booze -> wheels -> n0sd0s -> (eload1 skipped for now) -> geos -> gijoe -> turbodisk -> hypraload -> krill -> bitfire -> sparkle` (plus the `gateway` extra at the end).

| Loader | Doc | Source | Status | Branch / notes |
|---|---|---|---|---|
| Sam's Journey | [samsjourney.md](samsjourney.md) | `protocol/samsjourney.cpp` | Implemented and fixed on `main`, worked on at the start of the loop | fix `9f89f6f8` on `main`; tested against the test image |
| Maniac Mansion / Zak McKracken | [mmzak.md](mmzak.md) | `protocol/mmzak.cpp` | Implemented; fixes unmerged | `fix/mmzak-loader` (`8e9b428d`, `d1c30315`), old base; hardware-tested |
| ULoad Model 3 | [uload3.md](uload3.md) | `protocol/uload3.cpp` | Implemented; transmit polarity + `$` directory fix unmerged | `fix/uload3-loader` (`b2d7e1fc` hardware-tested with Ultima III Gold; `7953e32d` unrelated skill file), old base |
| DreamLoad | [dreamload.md](dreamload.md) | `protocol/dreamload.cpp` | Implemented; fixes unmerged | `fix/dreamload-loader` (`ca2e489d`, `d014f07b`), old base; tested 69 positions |
| Nippon | [nippon.md](nippon.md) | `protocol/nippon.cpp` | Implemented; fix unmerged | `fix/nippon-loader` (`68574f73`), old base; hardware-tested |
| Spindle 2.x / 3.x | [spindle.md](spindle.md) | `protocol/spindle.cpp`, `protocol/spindle3.cpp`, `protocol/clocked.cpp` | Spindle 3 fixed in PR #113 and hardware-tested; 2.x enabled, not tested | PR #113 on `main` (`dc0887c7`, `b488c314`, `9ae1ecae`); local `fix/spindle-loader` superseded |
| Booze Design | [booze.md](booze.md) | `protocol/booze.cpp`, `protocol/clocked.cpp`, dispatch in `protocol/turbodisk.cpp` | Family enabled by PR #113; PR says not tested; extra fixes unmerged | `fix/booze-loader` (`5647c97d`), old base; tested with `PartyPaag.d64` |
| Wheels | [wheels.md](wheels.md) | `protocol/geos.cpp`, `protocol/geos_session.cpp` | Implemented; boot to input-driver dialog hardware-verified, desktop/files/writes untested | `main`; `fix/wheels-loader` (`5d728148`) unmerged, old base |
| N0SD0S (N0SDOS) | [n0sd0s.md](n0sd0s.md) | `protocol/n0sd0s.cpp` (renamed from `n0sdos.cpp`), `device/iec/drive.cpp` | Implemented on branch with F128/IFFL/Defender fixes; tested with traces, latest CLK-low fix untested | `fix/n0sdos-loader` (`c715f6a2`, `24d99666`, `1d2cdf1f`, `6f11b7e7`), rebased on `main` |
| ELoad version 1 | [eload1.md](eload1.md) | `protocol/eload1.cpp`, shared `protocol/uload3.cpp` | Implemented on `main`; not hardware-tested; `/sd/loaders/eload1` empty; skipped for now | `main`; shares inverted transmit byte codec with ULoad3 — see doc |
| GEOS | [geos.md](geos.md) | `protocol/geos.cpp`, `protocol/geos_session.cpp`, shared input filters in `IECBusHandler*.h/.cpp` | Implemented; GEOS 64 1541 stage 3 boot to GEOS 2.0 DeskTop hardware-verified 2026-12-25; CMD HD/FD resident path verified 2026-11-27; GEOS 128/1571/1581 and Wheels untested | `fix/geos-loader` (2026-12-25, RESET/ATN glitch fixes); base `main` at `56322b50` (`5242881f`, `b270c87f`, `e40adf5a`); `/sd/loaders/geos/geos64.d64` tested, `geos64.d81` untested |
| GI Joe | [gijoe.md](gijoe.md) | `protocol/gijoe.cpp` | Implemented on `main`; not hardware-verified | no fix branch |
| Turbodisk | [turbodisk.md](turbodisk.md) | `protocol/turbodisk.cpp` | Implemented on `main`; not hardware-verified; first-block 2+254 vs 2+252 open question | no fix branch |
| Hypra-Load | [hypraload.md](hypraload.md) | `protocol/hypraload.cpp` | Implemented via signature matcher (hardware-proven per `AGENTS.md`) | no fix branch |
| Krill | [krill.md](krill.md) | `protocol/krill.cpp`, `protocol/clocked.cpp` | Implemented for 8 revisions + bus-silence variant; not hardware-tested | no fix branch; test images present under `/sd/loaders/krill` |
| Bitfire | [bitfire.md](bitfire.md) | `protocol/bitfire.cpp`, `protocol/clocked.cpp`, dispatch in `protocol/turbodisk.cpp` | Fixed in PR #113 and hardware-tested with Bitfire 1.2 | PR #113 on `main` (`876562ea`, `c435ee40`); no local branch |
| Sparkle | [sparkle.md](sparkle.md) | `protocol/sparkle.cpp`, `protocol/clocked.cpp` | Implemented for 1.0/1.5/2.0/2.1/3.2 incl. high-score saver; not hardware-tested | no fix branch; test images present under `/sd/loaders/sparkle` |
| Transwarp | [transwarp.md](transwarp.md) | detection tables in `fastload.cpp`, dispatch in `protocol/turbodisk.cpp` | Detection of the bus-silence request only; no load protocol implemented | no fix branch; no test image |
| Ultraboot / Ultraboot Menue | [ultraboot.md](ultraboot.md) | `protocol/ultraboot.cpp` | Load half implemented, not hardware-tested; Maker format/write deliberately not implemented | no fix branch |
| Action Replay 6 | [ar6.md](ar6.md) | `protocol/ar6.cpp`, matcher in `IECFileDevice.cpp` | Implemented; matcher hardware-proven per `AGENTS.md`; no loop fixes | on `main` |
| Epyx FastLoad / EpyxCart | [epyx.md](epyx.md) | `protocol/epyx.cpp`, matcher in `IECFileDevice.cpp` | Implemented; matcher hardware-proven per `AGENTS.md`; no loop fixes | on `main` |
| Final Cartridge 3 | [fc3.md](fc3.md) | `protocol/fc3.cpp`, `protocol/fc3oldfreeze.cpp`, matcher in `IECFileDevice.cpp` | Load/snapshot/save via matcher hardware-proven per `AGENTS.md`; older freezed loader untested | on `main` |
| JiffyDOS | [jiffydos.md](jiffydos.md) | `protocol/jiffydos.cpp`, `IECFileDevice.cpp` | Implemented; hardware-verified on IEC host + DOS command path | on `main` |
| DolphinDOS | [dolphindos.md](dolphindos.md) | `protocol/dolphindos.cpp`, `protocol/parallel.cpp` | Implemented in code; parallel-bus build only; not hardware-verified in loop | on `main`; needs parallel pins/ROM |
| SpeedDOS | [speeddos.md](speeddos.md) | `protocol/speeddos.cpp`, `protocol/parallel.cpp` | Implemented in code; parallel-bus build only; matcher hardware-proven per `AGENTS.md`; not run in loop | on `main`; needs parallel cable/ROM |
| CBM Fast Serial (C128 burst) | [cbm-fast-serial.md](cbm-fast-serial.md) | `protocol/fastserial.h`, `IECConfig.h`, `include/cbm_defines.h` | Placeholder only — not implemented | on `main` |

## Shared infrastructure and rules

- **Detection** (`lib/bus/iec/fastload.cpp`, `fastload.h`): software loaders upload drive code with `M-W` and start with `M-E`. A CRC-16 with reflected polynomial `0xA001`, initial `0xFFFF` (`iecCrc16Update()`) runs over the upload. The CRC table is consulted after every `M-W`, and `memExec()` matches the handler table in two passes (CRC-identified variant first, then `IEC_FLV_NONE` catch-alls). Writes to address `119`, `0x1c06`, `0x1c07` and `0x1802` do not enter the CRC. Multi-stage loaders rely on `previous_loader` for a second `M-E` with no upload in between; GI Joe is matched mid-stream (`0x38a2` + `0x60`).
- **Dispatch**: an `M-E` that resolves to a loader goes to `IECFileDevice::startFastLoader()` (session owner chosen, `runFastLoader()`); an unmatched `M-E` goes to `fastLoaderNotMatched()`, which logs the M-E address and CRC. A recognised-but-unimplemented or disabled loader returns false from `startFastLoader()` so the bus falls back to the normal protocol. `IECFileDevice::isFastLoaderRequest()` runs the CRC feed and `memExec()` before the legacy signature matchers for Epyx, AR6, FC3, Hypra-Load and SpeedDOS.
- **Session loader contract**: a loader that takes over the bus must disable the ATN interrupt (`setATNInterruptEnabled(false)`), restore it on exit, release CLK/DATA, and call `atnRequest()` if ATN is low. Every unbounded wait must feed the watchdog with `interrupts(); noInterrupts(); timer_reset()` (or `timer_less_than(IWDT_FEED_TIME)`). A protocol that uses ATN as a signal cannot treat ATN as its abort condition. `noInterrupts()` masks only up to level 3; level-4/5 interrupts can still stall ~4 us.
- **Timed code**: keep time-critical loops and tables out of flash (`RAMFUNC`, `DRAM_ATTR`, integer half-microsecond waits). Never call `Debug_printv` with interrupts off. Check IRAM/flash budgets with `xtensa-esp-elf-size -A` before moving code; `sendN0SD0SBlock` in IRAM made `tlsf_add_pool` abort at boot, and `#pragma GCC optimize("Os")` makes the gated flash window bigger, not smaller.
- **Build gates**: `EXTRA_FASTLOADERS` gates session-loader implementations, detection stays compiled in. On boards without the flag, loaders are recognised and declined, and the C64 falls back to standard protocol. Family enable masks use `IEC_FP_*` family ids; variant ids are `IEC_FLV_*` and mirror sd2iec's `FL_*` numbering.
- **Shared byte codecs**: `protocol/clocked.cpp` (modern loaders: Bitfire/Spindle/Booze/Krill/Sparkle) and `protocol/uload3.cpp` (ULoad3 + ELoad1). The `uload3_send_byte`/`transmitULoad3Byte` polarity issue on `main` is documented in [uload3.md](uload3.md) and [eload1.md](eload1.md).
- **Sector hooks**: loaders that address blocks directly use `epyxReadSector()` / `epyxWriteSector()` (name is historical; used by Nippon, ULoad3, N0SD0S Defender, MMZak, GEOS/Wheels, N0SD0S IFFL etc.). `sectorsPerTrack()`, `imageType()` and `mediaGeneration()` are available under `IEC_IMPL_SOFTLOAD`.
- **N0SD0S details**: see [n0sd0s.md](n0sd0s.md) for the full issue/fix history, IFFL container format, Defender path, IRAM layout, and capture findings. This info is saved so the N0SD0S work can resume later.
- **ELoad1 details**: see [eload1.md](eload1.md) for the inspection findings, EasyProg test build, and why it was skipped.
- **GEOS details**: see [geos.md](geos.md) for the 2026-12-25 GEOS 64 boot test, the RESET 500 us debounce and non-blocking ATN 25 us filter, and the fx2lafw capture findings (blocking ATN confirmation missed the C64's ~9 us start pulse and shifted the transmitted bytes). Both `lolin-d32-pro` and `fujiloaf-rev0` build cleanly with the out-of-line `isResetPinIdle()`; IRAM free after the refactor is **880 B** on `lolin-d32-pro` (`_iram_end=0x4009fc90`) and **724 B** on `fujiloaf-rev0` (`_iram_end=0x4009fd2c`), 391 B more than the post-PR #113 baseline on each, and the refactored `lolin-d32-pro` image was reflashed and again reached the GEOS 2.0 DeskTop.

## PR #113 comparison (merged locally into `main`)

PR #113 was based on `main` (`39e62ea0`) and was fast-forwarded into local `main` at `9ae1ecae` (7 commits: `876562ea`, `34ed075b`, `cb4003f5`, `c435ee40`, `dc0887c7`, `b488c314`, `9ae1ecae`). It is not pushed from this workspace.

- **Spindle 3**: 3 commits (`dc0887c7`, `b488c314`, `9ae1ecae`) hardware-verified with *15 Years of Scene Spirit*; supersedes the old local `fix/spindle-loader` commits (`0fdad431`, `aff35b27`). Spindle 2.x is enabled but not tested.
- **Bitfire**: PR fixes (`876562ea`, `c435ee40`) were hardware-tested with Bitfire 1.2 on a real C64; no local bitfire branch existed.
- **Booze**: PR enabled the family (`876562ea`) but states it was not tested. Local `fix/booze-loader` (`5647c97d`) still has fixes missing from `main`: Booze catch-all in `turbodisk.cpp`, disk-id matching, and `waitForDiskChange()` ATN polarity.
- **Other PR changes**: HTTP block-read fix (`34ed075b`, `in|out` -> read-only), TCP console output queue/task (`cb4003f5`). IRAM free on original ESP32 reported after PR: 489 B on `lolin-d32-pro`, 333 B on `fujiloaf-rev0`.
- **Local unmerged loader branches** (all based on older `main` before PR #113): `fix/booze-loader` (`5647c97d`), `fix/dreamload-loader` (`ca2e489d`, `d014f07b`), `fix/mmzak-loader` (`8e9b428d`, `d1c30315`), `fix/nippon-loader` (`68574f73`), `fix/spindle-loader` (superseded), `fix/uload3-loader` (`b2d7e1fc`, `7953e32d`), `fix/wheels-loader` (`5d728148`), `fix/n0sdos-loader` (rebased on `main` after PR #113).
- **Documentation branch**: `docs/loaders` contains these docs; it was fast-forwarded into `main` so loader branches inherit them.

## How to test a loader

1. **Board and test media**: board at `192.168.1.102` (HTTP + TCP console port 23; send `\r` terminated commands and wait for the prompt). Use the console to set drive 8 to the loader directory: `use 8`, `cd /sd/loaders/<loader>`, `ls`. `/sd/loaders` contains: `samsjourney`, `mmzm`, `uload3`, `dreamload`, `nippon`, `spindle`, `booze`, `wheels`, `n0sd0s`, `eload1` (empty), `geos` (`geos64.d64`, `geos64.d81`), `gijoe`, `turbodisk`, `hypraload`, `krill`, `bitfire`, `sparkle`, `gateway`.
2. **Firmware build/upload**: `~/.platformio/penv/bin/pio run -e lolin-d32-pro -t upload > /tmp/<log> 2>&1` from the repo root. Never pipe `pio` output through `head`/`tail`; inspect the redirected log. Put `~/.platformio/penv/bin` first in `PATH`: `build_firmwarezip.py` runs `pio run -t buildfs`, and the old `/usr/local/bin/pio` (6.1.19) downgrades `tool-scons` and restarts the environment. `include/version.h` is a build artifact: revert it before committing source changes.
3. **C64 Ultimate** at `192.168.1.64` (firmware 1.2.1): REST endpoints `/v1/machine:readmem`, `/v1/machine:writemem`, `/v1/machine:input`, `/v1/machine:reset`, `/v1/runners:run_prg` (POST binary PRG body), video stream capture via UDP. Avoid polling U64 memory during timed transfers (N0SD0S readmem polling stalled the C64 and corrupted handshakes). A useful capture technique is the debug stream (`/v1/streams/debug:start`) plus screen memory reads only when idle.
4. **Python**: system `python3` lacks `requests`/`serial`; use `/usr/local/bin/python3.12` with `PYTHONPATH=/usr/local/lib/python3.9/site-packages` (requests works; PIL there is broken for py3.12). Numpy analyzers use plain `python3.12` without that `PYTHONPATH`. For screen text, read `$0400` (1000 bytes) from the U64 and decode screen codes.
5. **Logs and temporary captures**: prior N0SD0S logs/traces and scripts are in `/tmp/n0sdos-test/` (temporary; see `n0sd0s.md`). Build logs and driver scripts for other loaders may live under `/tmp/meatloaf_*` and should be copied into persistent storage if they matter.

## Working conventions

- One branch per loader fix (`fix/<loader>-loader`), based on current `main`, surgical changes only.
- New source files start with the GPL v3 header (year 2026 for new files) and no Freebuff/AI attribution; ported code names its origin and GPL v2 license below the Meatloaf header.
- Update the matching doc in this directory with new findings, test results, branch commits and the next steps; keep the issue history for loaders that are paused (especially N0SD0S and ELoad1).
- Do not push. Merge local branches as requested by the user.
