# SpeedDOS

| | |
|---|---|
| **Status** | Implemented in code. Parallel-bus loader, only compiled on boards with the parallel pins. The signature matcher is described as hardware-proven in `AGENTS.md`; not run in the current loader loop. |
| **Family** | Parallel fast loader (`IEC_FP_SPEEDDOS`, id 7). Needs the SpeedDOS ROM in the computer and a parallel cable. |
| **Source** | `lib/bus/iec/protocol/speeddos.cpp`, signature matcher in `lib/bus/iec/IECFileDevice.cpp`, transfer dispatch in `lib/bus/iec/IECBusHandler.cpp`, handshake primitives in `lib/bus/iec/protocol/parallel.cpp`. |
| **Branch** | On `main`. No dedicated loader-loop branch. |
| **Test media** | None in `/sd/loaders`. Requires the parallel interface pins (`ENABLE_PARALLEL`). |

## Detection

SpeedDOS **uploads drive code** and is recognised by the signature matcher in
`IECFileDevice::isFastLoaderRequest()`:

- `speedDosLoadSig` is 18 blocks of 0x1E bytes starting at `$0300`, with XOR checksums
  `$c9 $e9 $b9 $4d $5c $96 $39 $de $0d $af $1e $f6 $d2 $1b $5f $96 $53 $16`.
- After 118 uploads (`offset 100` + 18), `M-E $0303` triggers
  `fastLoadRequest(IEC_FP_SPEEDDOS, IEC_FL_PROT_LOAD)` with channel 0.

There is no CRC table row for SpeedDOS; the signature matcher owns it and is the
hardware-proven path.

## Protocol

- SpeedDOS loads the same way as DolphinDOS: the standard protocol sends the beginning of the
  file, then the uploaded fast-loader code takes over and retransmits the pre-buffered bytes.
  `transmitSpeedDosFile()` calls `setParallelBusModeOutput()`, sends the block length byte
  (`n+1`) and `n` data bytes via `transmitSpeedDosParallelByte()`, then a zero length for EOI
  and a final `1` (0 would mean LOAD ERROR), and switches the bus back to input.
- Each parallel byte is placed with `writeParallelData(data)` followed by
  `parallelBusHandshakeTransmit()` / `parallelBusHandshakeReceived()` and waits for the
  receiver's handshake.
- `receiveSpeedDosByte()` and `transmitSpeedDosByte()` handle the IEC-side byte timing before
  the parallel phase; the pre-buffer is `PARALLEL_PREBUFFER_BYTES` when channel is 0x60.
- `IEC_FP_SPEEDDOS` is only defined when `PIN_PARALLEL_PC2` and `PIN_PARALLEL_FLAG2` exist.
  `checkParallelPins()` gates enabling the loader.

## Fixes and history

- SpeedDOS support came from the dhansel bus code (`b24187fc add fastloaders`); later bus
  state-machine commits touched the shared parallel path but there is no SpeedDOS-specific
  fix branch.
- The signature matcher remains the hardware-proven path; the parallel loader code is not
  exercised by the current loader loop.

## Open items

- No hardware run with a SpeedDOS ROM and parallel cable is recorded in this loop.
- The README lists parallel loaders as "still in development".
- The block length is sent as `n+1`; a mismatch with the C64-side receiver would show as a
  wrong first block length, so verify that first on hardware.
