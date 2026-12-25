# Transwarp

**Status:** **Detection of the bus-silence request only.** There is no Transwarp load protocol implementation, no `transwarp.cpp`, no handler row for loading, no fix branch and no test image under `/sd/loaders`.
**Family:** bus-silence (sleep) variant of the modern demoscene loader set; not Krill's IRQ loader | **Source:** detection tables in `lib/bus/iec/fastload.cpp`, dispatch in `lib/bus/iec/protocol/turbodisk.cpp` | **Branch:** n/a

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

There is **no upload CRC entry and no handler row for a Transwarp load**. A real Transwarp load aimed at Meatloaf therefore logs `M-E address[…] crc[…] - no known fast loader` and falls back to the standard protocol instead of hanging.

This matches sd2iec's tables so far: sd2iec's only Transwarp item is also `FL_TRANSWARP_SLEEP` (`0xB20A`, handler `0x030D`, `bus_sleep`). sd2iec's `doc/krills-loader.txt` explicitly notes that Transwarp is "also by Krill, but an entirely different loader" from Krill's IRQ loader; there is no `transwarp` protocol document in `/tmp/sd2iec/doc`.

## Protocol and implementation

- **Sleep request:** a loader that wants the bus to itself uploads this routine to every **other** drive on the bus. When the upload CRC matches `0xB20A` and the `M-E` is at `0x030D`, `IECBusHandler::runFastLoader()` handles `IEC_FLV_TRANSWARP_SLEEP` in the group with `IEC_FLV_KRILL_SLEEP`, `IEC_FLV_SPINDLE_SLEEP` and `IEC_FLV_BITFIRE_SLEEP`:

  ```cpp
  case IEC_FLV_KRILL_SLEEP:
  case IEC_FLV_SPINDLE_SLEEP:
  case IEC_FLV_BITFIRE_SLEEP:
  case IEC_FLV_TRANSWARP_SLEEP:
    dev->setActive(false);
    return true;
  ```

  The drive that receives the request goes quiet until RESET. PR #113 (commit `876562ea`, in `main` at `9ae1ecae`) changed this from `setBusExclusive(dev)` to `dev->setActive(false)`: sd2iec uploads the sleep code to every drive **except** the one it loads from, so the receiver is the drive that must go inactive. The next RESET wakes it and reloads its persisted enabled flag. (`AGENTS.md`'s older sentence saying `*_SLEEP` dispatches straight to `setBusExclusive()` predates PR #113 and is stale.)
- **No load/session code:** there is no `runTranswarpLoader()` and no `lib/bus/iec/protocol/transwarp.cpp`. `IEC_FLV_TRANSWARP_SLEEP` is the only Transwarp variant value defined.

## Current state and history

- Detection (sleep CRC `0xB20A` and handler row `0x030D`) came from the sd2iec `doscmd.c` tables generated during the fast loader framework work (2026-08-24); see `docs/superpowers/specs/2026-08-23-fastloader-framework-design.md` and the AGENTS 2026-08-23/24 fast loader entries.
- AGENTS states in the "modern loaders" note that Transwarp is detected/named; the PR #113 description summarises it as "Transwarp is only recognised; there is no loader code for it".
- PR #113 (merged 2026-12-24, `9ae1ecae`) added `IEC_FP_TRANSWARP` to `getSupportedFastLoaders()` and `IECFileDevice::begin()` (commit `876562ea`), so the sleep handler can now start; it also changed sleep dispatch to `setActive(false)` as described above.
- No `fix/transwarp-loader` branch, no hardware log, no protocol changes since the tables were added.

## Known issues, fixes tried, and next steps

- **No Transwarp loader implementation.** Any Transwarp production that needs the load protocol will fall back to standard CBM loading until a protocol is implemented. There is no reference implementation in sd2iec beyond the sleep variant.
- **No test media.** `/sd/loaders` has no `transwarp` directory (2026-12-24 board listing). A test needs a real Transwarp production; capture the `M-E address[…] crc[…]` line from the board console when it runs with `M-E` logging enabled. That gives the address and CRC to add to the tables before writing any transfer code.
- **Sleep testing:** uploads that include the sleep request (`0xB20A`) will deactivate the receiving drive until RESET; test with at least two virtual drives enabled to verify the drive being loaded from stays active and the other(s) go quiet, as sd2iec expects.
- **Documentation note:** `AGENTS.md` line about sleep dispatch using `setBusExclusive()` is stale after PR #113; update it when touching the fast-loader notes.
- **Catch-all guard (related):** `runFastLoader()`'s `IEC_FLV_NONE` catch-all block is compiled only when `IEC_FP_ULTRABOOT` is defined. That does not affect Transwarp sleep (it has its own case), but it affects Spindle and Sparkle detection.

## Test media and references

- Test media: none present under `/sd/loaders` in the 2026-12-24 board listing.
- `docs/superpowers/specs/2026-08-23-fastloader-framework-design.md`
- `AGENTS.md`: 2026-08-23/24 fast loader entries; Important Notes on `*_SLEEP` and bus-exclusive mode (note: pre-PR #113 wording)
- sd2iec: `/tmp/sd2iec/src/doscmd.c` (`{ 0xb20a, FL_TRANSWARP_SLEEP, RXTX_NONE }`, `{ 0x030d, FL_TRANSWARP_SLEEP, bus_sleep, 0 }`), `/tmp/sd2iec/src/fastloader.h` (`FL_TRANSWARP_SLEEP`), `/tmp/sd2iec/doc/krills-loader.txt` (distinguishes Transwarp from Krill's IRQ loader)
- Commits: `ab1b9c96` (tabulated detection), `876562ea` (PR #113 enable + sleep change), `9ae1ecae` (PR #113 merged into `main`)
