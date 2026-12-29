# Ultraboot / Ultraboot Menue

**Status:** Load half implemented, not hardware-tested. Ultraboot Maker format and write are deliberately not implemented. No fix branch exists and there is no test image under `/sd/loaders`.
**Family:** software session loader (identified from the `M-E` command, not from a CRC of an upload) | **Source:** `lib/bus/iec/protocol/ultraboot.cpp` | **Branch:** n/a

## Detection

Ultraboot has no row in the `M-W` upload CRC table. It is identified in `IECBusHandler::ultrabootDetect()` from the bytes of the `M-E` command:

- `cmd[3] | (cmd[4] << 8)` must be `0x0205` (the load entry).
- CRC-16 (`iecCrc16Update`, initial value `0xFFFF`) is taken over the command bytes from index 5 to the end, **skipping index 6 and index 11** because those carry the variable start track and sector.
- CRC `0xD75A` = Ultraboot proper. It always starts at track 36 sector 0; the speedzone comes from the loader block.
- CRC `0x3E82`, with `cmdLen > 11`, = Ultraboot Menue. Its start block is `cmd[6]` (track) and `cmd[11]` (sector).

Handler-table rows (`lib/bus/iec/fastload.cpp`):

| Address | Variant | Result |
|---|---|---|
| `0x0205` | `IEC_FLV_NONE` (catch-all, parameter 0) | reaches `IECBusHandler::runUltrabootLoader()`, which runs the detection above |
| `0x0417` | `IEC_FLV_NONE` (catch-all) | Ultraboot Maker format code; the catch-all invokes `runUltrabootLoader()`, whose address check rejects it |
| `0x0424` | `IEC_FLV_ULTRABOOT` | Ultraboot Maker write code; it resolves to `IEC_FLV_ULTRABOOT`, but `runFastLoader()` has no case for that variant, so the `default` declines it |

The catch-all dispatch in `lib/bus/iec/protocol/turbodisk.cpp` tries Ultraboot first, then Spindle, then Sparkle. **Catch-all guard note:** the whole `case IEC_FLV_NONE` block is wrapped in `#if defined(IEC_FP_ULTRABOOT) && defined(IEC_IMPL_SOFTLOAD)`, so a build with Ultraboot disabled also compiles out the Spindle and Sparkle catch-all attempts.

`runUltrabootLoader()` also refuses any mounted image whose `imageType()` is not `IEC_IMG_1541`; Ultraboot only exists on an extended 1541 image.

## Protocol and implementation

Ultraboot lives on the normally unused tracks 36-40 of an extended 1541/D41 image. Its extra tracks are formatted in one of four **speedzones**, selected by byte 207 of the loader block at 36/0 (`(byte & ~0x60)` must be zero; speedzone = `byte >> 5`):

| Speedzone | Sectors per track |
|---|---|
| 0 | no remapping (36/0 read directly) |
| 1 | 17 |
| 2 | 18 |
| 3 | 19 |
| 4 | 21 |

The image itself is stored flat at 17 sectors per track. `IECBusHandler::ultrabootMapSector()` remaps tracks 36 and above:

```text
index  = sectors_per_track[speedzone] * (track - 36) + sector
track  = 36 + index / 17
sector = index % 17
```

Getting this mapping wrong does not raise an error; it returns plausible-looking wrong blocks.

Block-chain rules differ from normal CBM DOS sectors: the link is at **byte 254 (next sector) and byte 255 (next track)**, not bytes 0 and 1. Only sectors other than 36/0 are sent. Sector 36/0 is read only to get the speedzone and the start of the payload. The payload is stored pre-bitshuffled and inverted; the sender simply clocks the stored byte out.

Byte transfer (`IECBusHandler::transmitUltrabootByte()`, `RAMFUNC`, in IRAM):

- Waits for the host to release DATA, aborting on ATN or RESET, feeding the interrupt watchdog.
- Drive pulls DATA low at 0 us, releases it at 15 us for host jitter compensation.
- Four inverted bit pairs go out at 19, 27, 35 and 43 us: (b7,b5), (b6,b4), (b3,b1), (b2,b0).
- DATA is released at 51 us; at 56 us the drive reads DATA as the host's acknowledgement.
- There is no per-bit handshake. The session delays 20 ms (about one PAL frame) after the host releases DATA, so the C64 screen is off before transfer starts.

The session disables the ATN interrupt while it owns the bus, restores it, and calls `atnRequest()` on the way out if ATN is asserted.

Only the load half is implemented. Ultraboot Maker's **format** command (`0x0417`) and **write** command (`0x0424`) need image extension to 40/42 tracks and changes to the error-info block, which this layer cannot ask VDrive to do; they are declined so the computer falls back to the standard protocol.

## Current state and history

- Ported from sd2iec's `fl-ultraboot.c` and its AVR assembly (`ultraboot_send_byte`) in commit `ab1b9c96` ("implement demo loaders", 2026-08-24).
- Included in the fast loader framework design (`docs/superpowers/specs/2026-08-23-fastloader-framework-design.md`).
- PR #113 (merged into `main` at `9ae1ecae` on 2026-12-24) did **not** change the protocol; its commit `876562ea` added `IEC_FP_ULTRABOOT` to `IECBusHandler::getSupportedFastLoaders()` and `IECFileDevice::begin()`. Before that PR the loader was recognised in the tables but its family bit was never enabled, so it was never started.
- No `fix/ultraboot-loader` branch, no hardware test log, and no `/sd/loaders/ultraboot` directory exist as of 2026-12-25.

## Known issues, fixes tried, and next steps

- **Not hardware-tested.** Detection, mapping and timing are build-verified only.
- **No test media on the board.** `/sd/loaders` has no `ultraboot` directory. Testing needs an extended D41 image (tracks 36-40, 17/18/19/21 sectors per track speedzone) holding an Ultraboot or Ultraboot Menue payload, plus a real C64 or C64 Ultimate to confirm the 19/27/35/43/51/56 us sample/write points.
- **No known protocol fixes yet.** The usual risks apply: `noInterrupts()` masks only up to level 3, so the ESP32's high-priority interrupts (about 4 us) can still preempt the timed loop; only the byte transmitter is in IRAM, while sector reads and remapping are in flash.
- **Geometry check is strict.** Any image reporting `IEC_IMG_NONE`/1571/1581 is declined. If an extended D41 is mounted through a path where `imageType()` cannot be determined, it will fall back instead of loading. Verify with the sector-stream/VDrive geometry path (`AGENTS.md`, "imageType() has no field to read on that path").
- **Catch-all dependency:** disabling `IEC_FP_ULTRABOOT` also compiles out Spindle and Sparkle catch-all attempts (see above); keep in mind when testing reduced builds.
- **Maker support missing by design:** format (`0x0417`) and write (`0x0424`) are declined; adding them needs image-extension and error-info write support.

## Test media and references

- Test media: none present under `/sd/loaders` in the 2026-12-24 board listing.
- `docs/superpowers/specs/2026-08-23-fastloader-framework-design.md`
- `AGENTS.md` fast loader notes (catch-all rows, image geometry, 2026-08-23/24 entries)
- sd2iec: `/tmp/sd2iec/doc/ultraboot.txt`, `/tmp/sd2iec/src/fl-ultraboot.c`, `/tmp/sd2iec/src/doscmd.c`
- Commits: `ab1b9c96` (porter), `876562ea` (PR #113 enablement)
