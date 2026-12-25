# Epyx FastLoad (and EpyxCart)

| | |
|---|---|
| **Status** | Implemented. The signature matcher is described as hardware-proven in `AGENTS.md`; no fixes were made in the current loader loop. |
| **Family** | Cartridge byte codec / file loader (`IEC_FP_EPYX`, id 2). |
| **Source** | `lib/bus/iec/protocol/epyx.cpp`; matcher in `lib/bus/iec/IECFileDevice.cpp`; dispatch in `lib/bus/iec/IECBusHandler.cpp`. |
| **Branch** | On `main`. No dedicated loader-loop branch. |
| **Test media** | No `/sd/loaders/epyx` directory exists. The Epyx FastLoad cartridge is not in the current `/sd/loaders` loop. |

## Detection

Epyx FastLoad has two independent detection paths:

1. **Signature matcher (`IECFileDevice::isFastLoaderRequest`)**. It matches 32-byte `M-W` blocks
   by XOR checksum:
   - V1: checksums `0x2E`/`0xA5` at `$0180`/`$01A0`; after 12 uploads a `M-E $01A2` reaches the
     detected state.
   - V2/V3: checksums `0x53`/`0xA6`/`0x8F` at `$0180`/`$0199`/`$01B2`; after 23 uploads a
     `M-E $01A9` reaches it.
   The matcher then calls `fastLoadRequest(IEC_FP_EPYX, IEC_FL_PROT_HEADER)`.
2. **CRC backstop (`IECFastLoadDetect`)**. CRC `0x5a01` maps to variant `IEC_FLV_EPYXCART`
   with handler row `$01a9`. `IECFileDevice::startFastLoader()` routes that variant into the
   same `IEC_FL_PROT_HEADER` path instead of `runFastLoader()` (it needs `m_channel`/`m_eoi`).
   This catches an upload variation the byte signatures do not recognise.

## Protocol

- **Header (`receiveEpyxHeader`)**: the computer uploads a 256-byte stage-2 routine; its
  checksum selects the operation:
  - `0x26` (V1), `0x86` (V2), `0xAA` (V3): LOAD FILE. A length byte and the file name follow,
    in reverse order. The loader opens channel 0 with that name and requests
    `IEC_FL_PROT_LOAD`.
  - `0x0B` (V1 sector read), `0xBA` (V1 sector write), `0xB8` (V2/V3 sector read/write):
    sector operations, compiled under `IEC_FP_EPYX_SECTOROPS` (`IECConfig.h`).
- **Block transfer (`transmitEpyxBlock`)**: CLK high signals ready, then a length byte and that
  many data bytes are sent. A zero-length block ends the transfer; the loader closes channel 0
  after the last block.
- **Sector commands (`startEpyxSectorCommand` / `finishEpyxSectorCommand`)**: receive track,
  sector (and command for V2/V3); writes take 256 bytes from the computer, reads send 256
  bytes back through `epyxReadSector`/`epyxWriteSector` (the hooks originally named for Epyx,
  now shared with other loaders). While waiting between operations the loader toggles CLK as a
  heartbeat so the cartridge does not re-upload the routine; it gives up after roughly 500 ms
  if the computer leaves DATA low.
- **Line coding**: bytes in both directions are inverted on the wire. `receiveEpyxByte` shifts
  in LSB first; `transmitEpyxByte` writes bit pairs at 17/27/37/47 us and checks the receiver's
  DATA-low "not ready" acknowledgement.

## Fixes and history

- Detection and loader implementation came in with the fast-loader framework work
  (`b24187fc add fastloaders`, later split into `protocol/epyx.cpp`).
- The CRC row `0x5a01` and the routing in `startFastLoader()` were added with the framework
  detection work; no separate bug-fix branch exists for Epyx.
- The signature matcher is the hardware-proven path and also sets up `m_channel`/`m_eoi`; the
  CRC path is a backstop only.

## Open items

- No hardware run is recorded in the current loader loop; the Epyx FastLoad cartridge path
  should be re-tested if the bus timing changes.
- Sector operations depend on media that exposes sector hooks (`IEC_SUPPORT_SECTOROPS`); a
  non-sector-addressable image will fail those commands as intended.
- `IEC_FP_EPYX_SECTOROPS` is defined in `IECConfig.h`; a board that disables Epyx also removes
  the sector hooks unless another loader needs them.
