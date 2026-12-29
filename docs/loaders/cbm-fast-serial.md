# CBM Fast Serial (C128 burst)

| | |
|---|---|
| **Status** | **Placeholder only — not implemented.** The README lists CBM Fast Serial under hardware loaders, but there is no runtime implementation in the current tree. |
| **Family** | Hardware burst loader (`IEC_FP_FAST_SERIAL`, id 0). Needs a C128's fast serial shift register. |
| **Source** | `lib/bus/iec/protocol/fastserial.h` (reference links only, 24 lines), `lib/bus/iec/IECConfig.h` (`IEC_FP_FAST_SERIAL` id 0), `include/cbm_defines.h` (`FAST_SERIAL_ACTIVE` bit). |
| **Branch** | On `main`. No dedicated branch. |
| **Test media** | None. |

## Current state

- `lib/bus/iec/protocol/fastserial.h` contains only the project header and a list of reference
  links (c64-wiki, a1bert burst docs, cbmbus_doc "Fast Serial"). It is not included by any
  compiled source file.
- `IEC_FP_FAST_SERIAL` is defined in `IECConfig.h` with value 0, but it is not added by
  `IECBusHandler::getSupportedFastLoaders()`, is not listed in the `IEC_SUPPORT_FASTLOAD`
  convenience macro, and has no enable call in `IECFileDevice::begin()`.
- `FAST_SERIAL_ACTIVE` in `include/cbm_defines.h` is not referenced from the IEC bus code.
- There is no burst state machine, no shift-register timing, and no detection path.

## What is needed

1. A protocol handler for the C128 fast serial burst: the C128 uses its shift register and the
   CLK/DATA lines at a much higher rate than the standard IEC protocol; the drive side must
   match the burst timing and switch back cleanly on the end of a block.
2. Detection/negotiation: fast serial is not an uploaded routine in the same sense as the
   `M-W`/`M-E` software loaders, so it needs its own bus-level signalling/negotiation path.
3. Registration in `getSupportedFastLoaders()` and enabling in `IECFileDevice::begin()`, plus
   a board capability check if the burst needs specific pins or hardware support.
4. Test media and a C128 (or an emulator with a burst-capable drive) to verify the timing.

## Discrepancy to resolve

The README's "Hardware and cartridge loaders, on every board: CBM Fast Serial (C128 burst)"
sentence describes a capability that the code does not yet provide. Either implement the
loader or adjust the documentation/status until it exists.
