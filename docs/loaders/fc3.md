# Final Cartridge 3 (load, snapshot, save, old freezed)

| | |
|---|---|
| **Status** | FC3 load/snapshot/save through the signature matcher is described as hardware-proven in `AGENTS.md`. The older freezed-file loader is implemented but not hardware-tested. |
| **Family** | Cartridge byte codec + software fast loader (`IEC_FP_FC3`, id 3). |
| **Source** | `lib/bus/iec/protocol/fc3.cpp`, `lib/bus/iec/protocol/fc3oldfreeze.cpp`, matcher in `lib/bus/iec/IECFileDevice.cpp`, tables in `lib/bus/iec/fastload.cpp`. |
| **Branch** | On `main`. No dedicated loader-loop branch. |
| **Test media** | No `/sd/loaders/fc3` directory exists. |

## Detection

### Signature matcher (`IECFileDevice::isFastLoaderRequest`)

Three 16-block patterns of 32-byte `M-W` writes matched by XOR checksum:

| Pattern | Blocks | Start | Upload counter | Entry point | Action |
|---|---|---|---|---|---|
| `fc3LoadSig` | 16 | `$0400` | 120 -> 136 | `M-E $059A` | `IEC_FL_PROT_LOAD` |
| `fc3LoadImageSig` | 16 | `$0400` | 140 -> 156 | `M-E $0403` | `IEC_FL_PROT_LOADIMG` (snapshot) |
| `fc3SaveSig` | 16 | `$0500` | 160 -> 176 | `M-E $059C` (PAL) or `$05AF` (NTSC) | `IEC_FL_PROT_SAVE` |

The matcher owns the upload and sets `m_channel`/`m_eoi`; it is the hardware-proven path.

### CRC table / handler table (`fastload.cpp`)

- `0xdab0`, `0x973b`, `0x7e38` (EXOS v3) -> `IEC_FLV_FC3_LOAD`
- `0x1b30`, `0x8b0e` -> `IEC_FLV_FC3_SAVE`
- `0x9930` -> `IEC_FLV_FC3_FREEZED`
- `0x0281` -> `IEC_FLV_FC3_OLDFREEZED` with `IEC_FLRX_FC3OF_PAL`
- `0xc196` -> `IEC_FLV_FC3_OLDFREEZED` with `IEC_FLRX_FC3OF_NTSC`

Handler rows: `$059a`/`$0400` -> LOAD, `$059c`/`$059a` -> SAVE, `$0403` -> FREEZED
(parameter 1), `$057f` -> OLDFREEZED (parameter 0).

## Protocol

### FC3 load / snapshot / save (`fc3.cpp`)

- `transmitFC3Bytes` sends a 4-byte tuple as two bits per step with separate PAL and NTSC
  timing tables (the comment in the file lists the measured C64 read windows; margins are
  about 4-6 us). It is compiled with `#pragma GCC optimize("O2")` because the default code was
  too slow for the timing.
- `transmitFC3Block` sends 65 tuples (260 bytes) per block. The layout is: byte 0 unused,
  byte 1 block number, byte 2 valid data count (0 means a full 254-byte block), bytes 3-256
  data, bytes 257-259 unused. The first block carries 252 new bytes because the load address
  was already sent with the standard protocol; the loader reads one extra byte to detect the
  next block.
- `receiveFC3Byte` samples the computer's bits at 15/25/41/51 us after CLK high.
- `transmitFC3ImageBlock` handles the snapshot variant; `receiveFC3Block` receives a save
  stream and closes channel 1 itself because no CLOSE follows a fast-save.
- On transfer end the loader pulls DATA low for the last block (or releases it for "more") and
  returns to the protocol dispatch.

### Older freezed-file loader (`fc3oldfreeze.cpp`)

This is a separate loader from the FC3 load/save above. The file is already open on channel 0
when its `M-E` arrives.

- PAL timing: bit pairs at 14/22/30/38 us, busy restored at 46 us.
- NTSC timing: 14/24/34/44 us, busy restored at 52 us.
- Which timing applies comes from the CRC table (`IEC_FLRX_FC3OF_PAL`/`NTSC`), not from the
  transfer.
- The byte is **not** inverted: a set bit asserts its line. DATA doubles as the busy signal
  (asserted means not ready), so it is released before each byte and re-asserted after.
- The loader closes the file itself because the older FC3 freezed loader sends no CLOSE. It
  does not drive SRQ (the code notes that not every board wires it).

## Fixes and history

- FC3/EXOS support came from the dhansel bus code (`b24187fc add fastloaders`); the signature
  matcher is the original hardware-proven mechanism.
- FC3 old-freezed was ported from sd2iec `fl-fc3exos.c` and the AVR assembly in the fastloader
  framework work (`efcd1564 add more software fastloaders`); it adds the PAL/NTSC rx/tx variant
  plumbing from the CRC table.
- No fix branch or loader-loop hardware run exists for FC3.

## Open items

- FC3 old-freezed has never been run on hardware. Its timing has the same exposure as other
  software loaders: a flash access or level-4/5 ESP32 interrupt can add up to ~4 us and flip a
  bit pair.
- Only the signature matcher path has historical hardware proof; re-test after any change to
  `fastload.cpp` or the bus handler timing.
- FC3 save sends no CLOSE; the loader depends on its own channel-1 close path.
