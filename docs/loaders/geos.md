# GEOS

**Status:** Byte layer and session loops are implemented on `main` for GEOS 64/128 stage 1 and stage 2/3 (1541, 1571, 1581) and for the CMD HD/FD resident 1581-compatible turbo. Hardware-verified only on the CMD HD/FD resident path (gateWay on `/sd/hdbackup.dhd`, PAL, 2026-11-27). The uploaded (CRC-detected) GEOS paths and GEOS on D64/D81/DNP have no recorded hardware test in the repo notes.
**Family:** software session loader / byte codec | **Source:** `lib/bus/iec/protocol/geos.cpp`, `lib/bus/iec/protocol/geos_session.cpp` | **Branch:** on `main` (commits `5242881f`, `b270c87f`, `e40adf5a`; PR #113 does not touch these files)

## Detection

GEOS has five variants and seven transfer-timing values.

**CRC table** (`s_crcTable` in `lib/bus/iec/fastload.cpp`):

| CRC | Variant | Timing (`IEC_FLRX_*`) | Meaning |
|---|---|---|---|
| `0xb979` | `IEC_FLV_GEOS_S1_64` (10) | `GEOS_1MHZ` | GEOS 64 stage 1 |
| `0x2469` | `IEC_FLV_GEOS_S1_128` (11) | `GEOS_1MHZ` | GEOS 128 stage 1 |
| `0x4d79` | `IEC_FLV_GEOS_S23_1541` (12) | `GEOS_1MHZ` | GEOS 64 1541 stage 2 |
| `0xb2bc` | `IEC_FLV_GEOS_S23_1541` (12) | `GEOS_1MHZ` | GEOS 128 1541 stage 2 |
| `0xb272` | `IEC_FLV_GEOS_S23_1541` (12) | `GEOS_1MHZ` | GEOS 64/128 1541 stage 3 (Configure) |
| `0xdaed` | `IEC_FLV_GEOS_S23_1571` (13) | `GEOS_2MHZ` | GEOS 64/128 1571 stage 3 (Configure) |
| `0x3f8d` | `IEC_FLV_GEOS_S23_1581` (14) | `GEOS_2MHZ` | GEOS 64/128 1581 Configure 2.0 |
| `0xc947` | `IEC_FLV_GEOS_S23_1581` (14) | `GEOS_1581_21` | GEOS 64/128 1581 Configure 2.1 |

**Handler rows** (`s_handlerTable`):

| `M-E` address | Variant | Param |
|---|---|---|
| `0x0457` | `GEOS_S1_64` | 0 |
| `0x0470` | `GEOS_S1_128` | 1 |
| `0x03e2` | `GEOS_S23_1541` | 0 |
| `0x03dc` | `GEOS_S23_1541` | 0 |
| `0x03ff` | `GEOS_S23_1571` | 0 |
| `0x040f` | `GEOS_S23_1581` | 0 |

**Stage 1 key capture.** GEOS stage 1 XOR-encrypts every sector chain after the first with a 256-byte key that only exists in the uploaded code. `s_captureTable` keeps the window `0x042a` (GEOS 64, 256 bytes) or `0x044f` (GEOS 128, 256 bytes) while the `M-W` stream goes past. `IECFastLoadDetect::capturedData()` returns the key, and `IECFileDevice::startFastLoader()` passes it to `IECBusHandler::runFastLoader()`. The detector only opens the window after the CRC has identified the stage 1 variant; a later `M-W` starts a new upload. A second `M-E` with no upload in between resolves through `previous_loader`, which GEOS needs because stage 1 uploads once and then re-enters.

**CMD HD/FD resident turbo.** CMD HD/FD drives keep the 1581 GEOS turbo in their DOS, so CMD's GEOS drivers upload no code. gateWay's `HardDrive` and `HD1581` drivers (disassembled from `GEOBOOT`) send `GEOS\0` on the command channel once per drive, then `M-E $040F` on every turbo entry, and use the 1581 GEOS command set (`$049B` init, `$04CC` read, `$047C` write, `$032B` status, `$031F` transmit, `$04B9` flush, `$0457` quit).

- `CmdHdDos::cmdGeos()` calls `DosHost::dosArmResidentFastLoader(IEC_FLV_GEOS_S23_1581, IEC_FLRX_GEOS_CMDHD)`, which calls `IECFileDevice::armResidentFastLoader()` -> `IECFastLoadDetect::setResident()`. `setResident()` makes the variant the previous-round loader and sets the timing; it does not touch the CRC. The following `M-E $040F` then runs through the normal `previous_loader` fallback and `0x040f` handler row into `runGeosLoader()`.
- `GEOS` is answered `31,INVALID COMMAND` by every other DOS. On a CMD image it also answers 31 when no session can run (no `EXTRA_FASTLOADERS`/`IEC_IMPL_SOFTLOAD`, GEOS family disabled, or arming refused).
- Any later `M-W` clears the armed state, as does a bus RESET (`IECFastLoadDetect::reset()`, called from `IECFileDevice::reset()`). GEOS re-sends `GEOS` after a reset.
- With `VD+`, `iecDrive::executeData()` intercepts `GEOS` on a CMD image before VICE's DOS, because a CMD image bypasses `CmdHdDos` in VDrive mode (not hardware-tested).

## Protocol and implementation

### Byte layer (`geos.cpp`)

Seven transfer variants are written as one table-driven pair of routines, from sd2iec's AVR assembly:

- `IEC_FLRX_GEOS_1MHZ` — 1541 GEOS 64 stage 1/2/3.
- `IEC_FLRX_GEOS_2MHZ` — 1571 and 1581 Configure 2.0.
- `IEC_FLRX_GEOS_1581_21` — 1581 Configure 2.1 send; receives with the 2 MHz layout.
- `IEC_FLRX_WHEELS_1MHZ`, `IEC_FLRX_WHEELS_2MHZ`, `IEC_FLRX_WHEELS44_1541`, `IEC_FLRX_WHEELS44_1581` — Wheels variants (see `wheels.md`).
- `IEC_FLRX_GEOS_CMDHD` — the 1581-2.1 bit layout with sample/write points derived from gateWay's HardDrive driver, not from sd2iec. The C64 driver stores pairs at 9.1/22.3/33.5/43.6 us after its start edge on PAL (×0.963 on NTSC). The code samples at 11/24/35/45.5 us and writes at 1/11.5/19.5/29.5 us. sd2iec's points left 3-4.5 us of margin and failed one boot in two to three against the ESP32's ~4 us high-priority interrupt stalls.

Timing tables are `DRAM_ATTR`, sample points are integer half-microseconds (`geos_wait_halfus`), and the byte and block loops are `RAMFUNC` so a flash cache miss cannot delay a sample. `geosWaitCLK()` feeds the interrupt watchdog only when `!haveInterrupts`; feeding unconditionally while a session ran with interrupts on left them masked and rebooted the board through the IWDT.

Bit conventions that differ by variant (all copied from the original): GEOS 1 MHz and 2 MHz send the first four bits asserted-for-one and invert the last four; 1581-2.1, CMD HD, and Wheels 4.4 invert up front; plain Wheels never inverts. `receiveGeosByte()` always inverts at the end. The bit-to-line layout at each sample point is in the `GeosSample` tables and the per-variant cases.

### Session layer (`geos_session.cpp`)

Every data block travels **backwards** — the last byte of the 256-byte buffer goes out first, and received blocks fill from the end towards the front. A command transfer starts with a one-byte length (0 means 256), followed by that many bytes. The first two bytes of a command block are a 16-bit address naming a routine inside the uploaded drive code; the switch in `runGeosLoader()` is a list of those addresses.

**Stage 1** (`runGeosStage1Loader`, `geosSendChain`):

- GEOS 64 chains: `19/13` (plain), `20/15`, `20/17` (XOR key).
- GEOS 128 chains: `19/12` (plain), `20/15`, `23/6`, `24/4` (XOR key).
- Each sector is read through `epyxReadSector()`; chains after the first XOR bytes 2..255 with the captured key — 254 bytes. A chain ends when the track byte is 0; the number of data bytes is `sector[1]-1` when track is 0, otherwise 254. After the chains, one 0 byte is sent.
- Without a captured key, stage 1 returns false rather than sending undecryptable chains.

**Stage 2/3** (`runGeosLoader`) command addresses:

| Address | Operation |
|---|---|
| `0x0320` | 1541 stage 3 transmit (256 bytes) + status |
| `0x031f` | 1571 / 1541 stage 2 status; 1581 transmit (256 bytes, or 2 bytes when track bit 7 is set) |
| `0x0325`, `0x032b` | status (1541 stage 3 / 1581) |
| `0x0432` | 1541 stage 2 transmit (0 length + 256 bytes, or status after failure) |
| `0x058e`, `0x04cc` | read sector (1581 masks track bit 7 before reading) |
| `0x04af` | 1571 read and send (256 bytes) + status |
| `0x057c` | 1541 stage 2/3 write (length-prefixed block) |
| `0x047c`, `0x05fe` | 1581 / 1571 write (256 bytes) + status |
| `0x049b`, `0x04b9`, `0x04dc`, `0x0504`, `0x057e` | 1581/1541/1571 init and flush — accepted, nothing to do |
| `0x0439`, `0x04a5` | set device address — accepted and ignored (Meatloaf's device number is configuration) |
| `0x0000`, `0x0412`, `0x0420`, `0x0457`, `0x0475` | quit |

Status is `1` for success and `2` for failure; write protection (`8` in the original) is not distinguished. An unknown command address ends the session rather than guessing. Sectors are read and written through `IECFileDevice::epyxReadSector()` / `epyxWriteSector()`; `iecDrive` uses `m_vdrive` when it exists, otherwise it walks the drive's cached `sectorStream()` for whatever container is mounted (D64, D81, DHD partition, image reached over the network or nested in an archive), so a session works without VDrive. A non-sector medium fails the hook cleanly.

### Known limits and failure modes

- **Native partitions over 127 tracks are unverified.** The CMD HardDrive driver's "read link bytes only" sets bit 7 of the track byte in a `$04CC` read; the following `$031F` transmit carries no track of its own and sends 2 bytes when it sees that byte. The session masks bit 7 off before reading, as sd2iec does, so a full read of track 130 looks the same as a link-only read of track 2. How a real CMD HD resolves this is unknown; partition 20 has 13 tracks, so it does not arise there.
- **High-priority interrupt stalls remain.** `noInterrupts()` masks only up to level 3; level-4/5 interrupts (for example the DPORT access workaround) can stall the bus task by up to ~4 us even with all flash accesses gone. The GEOS_CMDHD points leave room for one such stall per byte, not two. Only PAL was tested.
- **Test coverage.** `test/native/test_fastload_detect` covers the detector half of the resident arming (arm, repeated re-entry, `M-W` clears, reset clears, CRC rearm, and CMD HD Wheels timing). The DOS and session halves are hardware-only.
- **VDrive path untested.** With `VD+`, `GEOS` is intercepted before VICE's DOS and the session reads blocks through `m_vdrive`; this path is not hardware-tested.
- **Opening and saving inside gateWay untested.** GEOS reads the keyboard and mouse itself, so neither can be injected over the U64 REST API; only the boot to the desktop was verified.

## Current state and history

- **2026-08-23 — framework groundwork.** CRC-16 detection tables and the GEOS/Wheels byte layer (`protocol/geos.cpp`) were ported from sd2iec; at that point the session loops were not yet ported. The note in that entry is superseded: the session loops are now in `geos_session.cpp`.
- **2026-11-27 — CMD HD/FD resident GEOS turbo** (commits `5242881f` "feat(cmd): boot GEOS from CMD HD images", `b270c87f` "fix(cmd): tighten resident GEOS arming").
  - Found the CMD turbo is resident (no upload, so no CRC), leaked unmatched `M-E` logging, and that the 2 MHz variant died at the first status byte. Added `setResident()`, the `GEOS` command, `IEC_FLRX_GEOS_CMDHD`, `fastLoaderNotMatched()` logging, and bus-RESET clearing.
  - Fixed the timed-loop flash exposure found with a cycle-count probe: tables made `DRAM_ATTR`, block loops and `isResetPinIdle()` made `RAMFUNC`, integer half-microsecond waits; measured normally 12 cycles late, sometimes ~960 cycles (4 us), which flipped command bits (`$04CC` -> `$044C`, `$031F` -> `$831F`).
  - **Hardware-verified 2026-11-27** (fujiloaf-rev0 + C64 Ultimate, PAL, VDrive off): `/sd/hdbackup.dhd` partition 20 (`HardDrive` driver, native) reached the gateWay desktop 3/3, partition 38 (`HD1581`, 1581-type) 2/2, each a 462-command turbo session.
- **2026-11-28 — `e40adf5a`** (Wheels CMD HD timing commit) also fixed `geosWaitCLK()`'s watchdog feed so it only feeds with interrupts off; that applies to the GEOS session as well.
- **PR #113** (merged into `main` 2026-12-25) touches Bitfire, Spindle 3, clocked I/O, HTTP images and the TCP console; it does not change the GEOS files.

## Test media and references

- `/sd/loaders/geos/geos64.d64`, `/sd/loaders/geos/geos64.d81` — uploaded GEOS test images; no recorded hardware run in the repo notes.
- `/sd/loaders/gateway/gateway64.d64` — gateWay (CMD HD GEOS desktop); the verified test used `/sd/hdbackup.dhd` partitions 20 and 38.
- sd2iec protocol documentation: `doc/geos-protocol.txt`; reference implementation `src/fl-geos.c` (see `/tmp/sd2iec` on the development host).
- Design and plan: `docs/superpowers/specs/2026-11-27-cmdhd-geos-design.md`, `docs/superpowers/plans/2026-11-27-cmdhd-geos.md`.
- Durable rules: `AGENTS.md` Important Notes under GEOS/Wheels and the 2026-11-27/28 entries.
