# DolphinDOS

| | |
|---|---|
| **Status** | Implemented in code. Parallel-bus loader, only compiled on boards with the parallel pins. Not hardware-verified in the current loader loop. |
| **Family** | Parallel fast loader (`IEC_FP_DOLPHIN`, id 6). Needs the DolphinDOS ROM in the computer and a parallel cable wired to the board's `PIN_PARALLEL_*` pins. |
| **Source** | `lib/bus/iec/protocol/dolphindos.cpp`, command hooks in `lib/bus/iec/IECFileDevice.cpp`, burst dispatch in `lib/bus/iec/IECBusHandler.cpp`, handshake primitives in `lib/bus/iec/protocol/parallel.cpp`. |
| **Branch** | On `main`. No dedicated loader-loop branch. |
| **Test media** | None in `/sd/loaders`. Requires hardware with the parallel interface (`ENABLE_PARALLEL` / `PIN_PARALLEL_PC2`, `PIN_PARALLEL_FLAG2`). |

## Detection / enabling

DolphinDOS does not upload drive code, so there is no CRC table entry. Its commands are sent on
the IEC command channel and intercepted by `IECFileDevice::isFastLoaderRequest()`:

- `XQ` with channel 0 -> `fastLoadRequest(IEC_FP_DOLPHIN, IEC_FL_PROT_LOAD)`.
- `XZ` with channel 1 -> `fastLoadRequest(IEC_FP_DOLPHIN, IEC_FL_PROT_SAVE)`.
- `XF+` -> `enableDolphinBurstMode(true)` and OK status.
- `XF-` -> `enableDolphinBurstMode(false)` and OK status.

`IEC_FP_DOLPHIN` and `IEC_FP_SPEEDDOS` are only defined when the board pinmap has
`PIN_PARALLEL_PC2` and `PIN_PARALLEL_FLAG2` (`IECConfig.h`). `checkParallelPins()` is called
when the loader is enabled; the README lists the parallel loaders as "still in development".

## Protocol

- **Byte layer**: `receiveDolphinByte(bool canWriteOk)` and `transmitDolphinByte(uint8_t)`
  implement the IEC-side byte timing for the pre-burst phase (prebuffering a few bytes on the
  standard IEC lines).
- **Burst mode**: `transmitDolphinBurst()` / `receiveDolphinBurst()` use the parallel data bus
  and the PC2/FLAG2 handshake (`parallelBusHandshakeTransmit`,
  `parallelBusHandshakeReceived`, `waitParallelBusHandshakeReceived`). The bus is switched
  between input and output with `setParallelBusModeInput()` / `setParallelBusModeOutput()`.
- When loading a file, DolphinDOS sends `XQ` after the standard transmission has already begun
  (after the first two bytes for the KERNAL, or after one byte for MultiDubTwo). The handler
  keeps the pre-buffer (`m_bufferCtr`) and `transmitDolphinBurst()` retransmits those bytes,
  then streams the rest; a 1 ms delay lets the host print the load address before the next
  handshake.
- **Track/sector support**: the drive handles 40-track D64 BAMs using the DolphinDOS layout
  (`BAM_EXT_BIT_MAP_1` in `lib/meatloaf/media/disk/d64.cpp`, per `AGENTS.md`).
- **Flags**: `S_DOLPHIN_BURST_ENABLED` enables the burst path at TALK; `S_DOLPHIN_DETECTED`
  records the regular-mode detection path.

## Fixes and history

- The DolphinDOS/parallel implementation came from the dhansel bus code
  (`b24187fc add fastloaders`), with bus-handler changes in later commits.
- No loader-loop fix branch exists for DolphinDOS.
- `AGENTS.md` records that parallel loaders are enabled only where pins exist and are not
  hardware-verified.

## Open items

- Not tested on a real C64 with a parallel cable; the README status remains "still in
  development".
- Timing-sensitive parallel handshake code runs on the bus task; a second device answering or
  an unhandled ATN during burst is a risk.
- The `XQ`/`XZ`/`XF+`/`XF-` commands assume the DolphinDOS ROM is present on the computer.
