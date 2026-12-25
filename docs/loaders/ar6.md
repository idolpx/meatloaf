# Action Replay 6 (and AR3 image loader)

| | |
|---|---|
| **Status** | Implemented. The signature matcher is described as hardware-proven in `AGENTS.md`; the CRC backstop routes into the same path. No fixes in the current loader loop. |
| **Family** | Cartridge byte codec / file loader (`IEC_FP_AR6`, id 4). |
| **Source** | `lib/bus/iec/protocol/ar6.cpp`; matcher and save-quirk handling in `lib/bus/iec/IECFileDevice.cpp`; transfer dispatch in `lib/bus/iec/IECBusHandler.cpp`; CRC rows in `lib/bus/iec/fastload.cpp`. |
| **Branch** | On `main`. No dedicated loader-loop branch. |
| **Test media** | No `/sd/loaders/ar6` directory exists. |

## Detection

- **Drive type probe**: Action Replay reads `$FFFE` with `M-R $FFFE 01`. Meatloaf answers
  `0x03`, identifying itself as a 1581 drive. The comment in the code explains why: the 1541
  AR6 fast loader copies the whole directory track to the C64 and expects the C64 to find the
  file itself, which cannot work when the file lives outside a D64 directory.
- **Signature matcher**:
  - `ar6LoadSig`: 9 blocks of 0x23 bytes at `$0500`, XOR checksums `$8c $a8 $93 $0f $ea $94 $6a $b2 $bc`;
    `M-E $0500` after 189 uploads -> `IEC_FL_PROT_LOAD`, channel 0.
  - `ar6SaveSig`: 12 blocks of 0x23 bytes at `$059B`, checksums `$e3 $35 $3c $2c $e0 $0e $d7 $03 $b8 $ad $38 $8c`;
    `M-E $05F4` after 202 uploads -> `IEC_FL_PROT_SAVE`, channel 1.
  - `ar3ImageLoaderSig`: 6 blocks of 0x20 bytes at `$0500`, checksums `$f1 $32 $7a $99 $cd $9b`;
    two wildcard writes at `$05C0`/`$05E0` and `M-E $0500` after 218 uploads -> `IEC_FL_PROT_LOADIMG`.
- **CRC backstop**: `0x4870` -> `IEC_FLV_AR6_1581_LOAD` (handler `$0500`), `0x2925` ->
  `IEC_FLV_AR6_1581_SAVE` (handler `$05f4`). `IECFileDevice::startFastLoader()` sets
  `m_channel`/`m_eoi` and calls `fastLoadRequest()` for both.
- **Fast-save header quirk**: before switching to fast-save, AR6 sends two extra bytes `00 01`
  through the normal protocol. `IECFileDevice::fileTask()` watches for the sequence
  `M-R $FFFE 01` -> OPEN with channel > 0 -> WRITE of exactly `00 01` and discards those bytes
  so they do not land in the saved file.

## Protocol

- **`transmitAR6Byte(data, ar6Protocol)`**:
  - AR6 mode: bit pairs at 10/18/26/34 us after DATA high, raw bits.
  - AR3 image-loader mode: inverted bits, pairs at 16/26/36/46 us (receiver samples at
    16/26/36/46 us), matching the AR3 stand-alone loader.
  It then pulls CLK low ("not ready"), releases DATA and waits for the receiver's DATA low.
- **`transmitAR6Block`**: the load address's first two bytes were already sent by the standard
  protocol; the fast loader expects the file from the start, so those bytes are resent and
  discarded by the receiver. Each block is `transmitAR6Byte(n)` followed by `n` bytes; a zero
  length ends the file.
- **`receiveAR6Block`**: reads 256 bytes; byte 0 is the number of blocks still to come, byte 1
  is the valid byte count plus 2 when byte 0 is zero, then data goes to the device channel.
  (`receiveAR6Byte` is currently a stub that returns zeroed data; fast-save has not been
  exercised on hardware in this loop.)
- At LOAD/LOADIMG start the bus handler pulls CLK low and sets the block counter; at SAVE it
  pulls DATA low. A 20 ms timeout gates the block loop.

## Fixes and history

- AR6 and AR3 image support came in with the dhansel bus code (`b24187fc add fastloaders`).
- The CRC rows and `startFastLoader()` routing were added with the software-loader framework
  as a backstop for upload variations.
- The `$FFFE` -> 1581 answer and the `00 01` discard are part of the original matcher logic.

## Open items

- Fast-save (`IEC_FL_PROT_SAVE`) has a stub `receiveAR6Byte`; it should be treated as
  unverified, not as working.
- No loader-loop hardware run exists for AR6; re-test if the bus handler changes.
- The CRC table has no row for the AR3 image loader; only the signature matcher covers it.
