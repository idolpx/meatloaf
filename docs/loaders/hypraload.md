# Hypra-Load (64er Magazin)

| | |
|---|---|
| **Status** | Implemented. Signature matcher described as hardware-proven in `AGENTS.md`; CRC rows added for upload variants. No dedicated fix branch. |
| **Family** | Software fast loader (`IEC_FP_HYPRALOAD`, id 9). Uploads drive code with `M-W` and starts with `M-E`. |
| **Source** | `lib/bus/iec/protocol/hypraload.cpp`, matcher in `lib/bus/iec/IECFileDevice.cpp`, protocol start/handlers in `lib/bus/iec/IECBusHandler.cpp`, CRC rows in `lib/bus/iec/fastload.cpp`. |
| **Branch** | On `main`. No dedicated loader-loop branch. |
| **Test media** | `/sd/loaders/hypraload` exists but is empty. |

## Detection

- **Signature matcher**: 19 blocks of 0x1E bytes starting at `$0300`, XOR checksums
  `$6d $bc $4a $bf $e3 $4c $38 $82 $43 $31 $34 $c1 $46 $5b $78 $a4 $b4 $68 $7f`.
  The final two segments vary between uploads, so `M-W` commands with `m_uploadCtr` 237 or 238
  are accepted as part of the sequence. At counter 239, `M-E $048B` triggers
  `fastLoadRequest(IEC_FP_HYPRALOAD, IEC_FL_PROT_LOAD)` with channel 0.
- **CRC backstop**: `0xd2f2` -> `IEC_FLV_HYPRALOAD` with `IEC_FLRX_HYPRALOAD_10`; `0x5983` ->
  `IEC_FLV_HYPRALOAD` with `IEC_FLRX_HYPRALOAD_21`. Handler rows exist for `$0401` and `$048b`.
  `IECFileDevice::startFastLoader()` routes those variants into `fastLoadRequest()` with
  `m_eoi=false`, `m_channel=0`.
- **ATN is part of the protocol**: Hypra-Load clocks data on ATN transitions. `atnRequest()`
  ignores ATN while the device is in `(IEC_FP_HYPRALOAD << 3) | IEC_FL_PROT_LOAD`.

## Protocol

- **`transmitHypraLoadByte(data)`**: inverts the byte, waits for ATN low, pulls DATA high as
  "ready", waits for ATN high, then sends bit pairs at 45/75/100/130 us after ATN high (the C64
  reads at 40/64/89/113 us); finally pulls DATA low ("not ready").
- **Block framing (`transmitHypraLoadBlock`)**: the first two bytes of the file (load address)
  are sent with the standard protocol; the fast loader then expects a full 254-byte block. The
  drive reads one extra byte ahead so it knows whether another block follows. The first byte of
  each block is a status (0 = OK), the next two are the next-track/next-sector marker:
  track 0 means final sector and the second byte is the last valid byte position; otherwise the
  track is 1 and sector is unused. Then 254 data bytes follow. The exception is the first
  block: bytes 1-2 of the marker are replaced by reading 253 new bytes because the load
  address was already sent via standard protocol.
- **Startup**: when `fastLoadRequest()` selects Hypra-Load, the bus handler pulls DATA low,
  clears `P_ATN`, sets `m_buffer[0] = 0` (first-sector flag), and waits 15 ms so the C64 screen
  is off before timing-sensitive transfer. AR6 and Hypra-Load also use `peek()` for the third
  byte after open so a ready pulse is not consumed as data.

## Fixes and history

- Signature matcher and byte timing are from the dhansel bus code (`b24187fc add fastloaders`).
- The CRC rows (`0xd2f2`, `0x5983`) and handler rows were added with the fast-loader framework
  (`efcd1564`/framework work) as a backstop for upload variations.
- No loader-loop branch or recent hardware run exists for Hypra-Load.

## Open items

- No test program is currently present in `/sd/loaders/hypraload`.
- The timing has the same exposure as other software loaders: keep timed code in IRAM and
  avoid flash accesses or long ISRs between the 45/75/100/130 us writes.
- The signature matcher only checks `M-E $048B`; `$0401` is covered only by the CRC path.
