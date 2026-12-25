# Wheels

**Status:** Implemented on `main`: byte layer (all Wheels timing variants) and the stage 1 and stage 2 session loops. Hardware-verified on 2026-12-25 (`fix/all-protocols`, lolin-d32-pro + C64 Ultimate, PAL, 2 MB REU, VDrive off) from `/sd/loaders/wheels/wheelsv4.4-s1.d64`: Wheels 64 boots through stage 1 and stage 2 and all boot dialogs to the Wheels desktop. The stage 1 raw-sector fix (`5d728148`, `fix/wheels-loader`, merged into `fix/all-protocols`) is hardware-verified for this path. Desktop file operations, writes, and native-partition answers are untested; other variants remain untested.
**Family:** software session loader / byte codec | **Source:** `lib/bus/iec/protocol/geos.cpp`, `lib/bus/iec/protocol/geos_session.cpp` | **Branch:** on `main` (detection/timing commits `e40adf5a` and earlier); `fix/wheels-loader` merged into `fix/all-protocols`

## Detection

Wheels shares the GEOS files and family gate: `IEC_FP_WHEELS` (15) depends on `IEC_FP_GEOS`; `IECConfig.h` undefines Wheels when GEOS is not compiled in.

**CRC table** (`s_crcTable`):

| CRC | Variant | Timing (`IEC_FLRX_*`) | Meaning |
|---|---|---|---|
| `0xf140` | `WHEELS_S1_64` (15) | `WHEELS_1MHZ` | Wheels 64 stage 1 |
| `0x737e` | `WHEELS_S1_128` (16) | `WHEELS_1MHZ` | Wheels 128 stage 1 |
| `0x755a` | `WHEELS_S2` (17) | `WHEELS_1MHZ` | Wheels 64 1541 stage 2 |
| `0x2920` | `WHEELS_S2` (17) | `WHEELS_1MHZ` | Wheels 128 1541 stage 2 |
| `0x18e9` | `WHEELS_S2` (17) | `WHEELS_2MHZ` | Wheels 64 1571 |
| `0x9804` | `WHEELS_S2` (17) | `WHEELS_2MHZ` | Wheels 64 1581 |
| `0x48f5` | `WHEELS_S2` (17) | `WHEELS_2MHZ` | Wheels 64 FD native partition |
| `0x1356` | `WHEELS_S2` (17) | `WHEELS_2MHZ` | Wheels 64 FD emulation partition |
| `0xe885` | `WHEELS_S2` (17) | `WHEELS_CMDHD` | Wheels 64 HD native partition |
| `0x4eca` | `WHEELS_S2` (17) | `WHEELS_CMDHD` | Wheels 64 HD emulation partition |
| `0xdbf6` | `WHEELS_S2` (17) | `WHEELS_2MHZ` | Wheels 128 1571 |
| `0xe4ab` | `WHEELS_S2` (17) | `WHEELS_2MHZ` | Wheels 128 1581 |
| `0x6de5` | `WHEELS_S2` (17) | `WHEELS_2MHZ` | Wheels 128 FD native |
| `0x30ff` | `WHEELS_S2` (17) | `WHEELS_2MHZ` | Wheels 128 FD emulation |
| `0x46e7` | `WHEELS_S2` (17) | `WHEELS_2MHZ` | Wheels 128 HD native |
| `0x2253` | `WHEELS_S2` (17) | `WHEELS_2MHZ` | Wheels 128 HD emulation |
| `0xc26a` | `WHEELS44_S2` (18) | `WHEELS44_1541` | Wheels 64/128 4.4 1541 |
| `0x550c` | `WHEELS44_S2` (18) | `WHEELS44_1541` | Wheels 64/128 4.4 1571 |
| `0x825b`, `0x245b`, `0x7021`, `0xd537`, `0xf635` | `WHEELS44_S2_1581` (19) | `WHEELS44_1581` | Wheels 64/128 4.4 1581 |

**Handler rows** (`s_handlerTable`):

| `M-E` address | Variant | Param |
|---|---|---|
| `0x0400` | `WHEELS_S1_64` | 0 |
| `0x0400` | `WHEELS_S1_128` | 1 |
| `0x0300` | `WHEELS_S2` | 0 |
| `0x0400` | `WHEELS44_S2` | 0 |
| `0x0300` | `WHEELS44_S2_1581` | 0 |
| `0x0500` | `WHEELS44_S2_1581` | 0 |

Unlike gateWay (whose CMD HD turbo is resident), Wheels 64 on a CMD HD image **uploads** its drive code: `M-W $0300-$05FF` then `M-E $0300`, CRC `$E885` (HD native) or `$4ECA` (emulation) = `IEC_FLV_WHEELS_S2`. Later re-entries are bare `M-E $0300` with no upload, logged `crc[FFFF]`; they rely on the detector's `previous_loader` fallback.

## Protocol and implementation

### Byte layer (`geos.cpp`)

Wheels timings are separate `IEC_FLRX_*` values because the C64 side differs per drive type and Wheels release:

- `IEC_FLRX_WHEELS_1MHZ` — plain Wheels 1 MHz (1541 stage 2): reads use the shuffling ULoad3-style pattern at 16/26/41/54 us, and the sender is never inverted, sending a nibble at a time (9/23 us, nibble swap, then 37/51 us, hold to 78 us).
- `IEC_FLRX_WHEELS_2MHZ` — plain Wheels 2 MHz (1571/1581/FD stage 2). This is sd2iec's `RXTX_WHEELS_2MHZ = { geos_get_byte_2mhz, geos_send_byte_1581_21 }`: the GEOS 2 MHz receive layout (sd2iec's protocol document gives 15/29/39.5/50.5 us; `s_geos2MHz` in `geos.cpp` uses 30/58/77/99 half-us) and the 1581-2.1 send layout (7/14/24/33 us, hold to 45 us), **not** the Wheels 4.4 1581 routines.
- `IEC_FLRX_WHEELS44_1541` — Wheels 4.4 at 1 MHz: same shuffled read pattern at 17/28/45/61 us; same send shape as `WHEELS_1MHZ` (never inverted).
- `IEC_FLRX_WHEELS44_1581` — Wheels 4.4 at 2 MHz: receives every bit directly at 15/26/37/48 us (CLK carries the even bits), sends inverted pairs at 7/15/26/37 us, hold to 51 us.
- `IEC_FLRX_WHEELS_CMDHD` — Wheels 64's CMD HD drivers. Commands use the `GEOS_CMDHD` receive points (11/24/35/45.5 us: Wheels' C64 send at `SYSTEM1 $5970` writes pairs at cycles 9/22/33/43 after pulling CLK, exactly gateWay's schedule). Blocks go out at points derived from Wheels' C64 receive at `$5826`, which reads pairs at cycles 12/20/30/40 — 12.2/20.3/30.5/40.6 us on PAL, 11.7/19.6/29.3/39.1 us on NTSC — about 2 us later than gateWay's. The sender writes at 1/13/21.5/31.5 us and holds to 43.5 us, leaving 6-8 us before the NTSC read.

The timed byte routines and the GEOS block loops are `RAMFUNC`, and the timing tables are `DRAM_ATTR`. `geosWaitCLK()` must only feed the interrupt watchdog when interrupts are off (see History).

### Stage 1 (`runWheelsStage1Loader`)

Stage 1 is a fixed-filename loader for 1541/1571: `SYSTEM1` for C64, `128SYSTEM1` for C128. It waits for CLK low, pulls DATA low, opens the name with `LISTEN 0xF0` / write bytes / `UNLISTEN`, then reads the file on a `talk(0)` channel and sends each block as a 256-byte GEOS buffer with `wheelsTransmitBuffer()`.

On `main`, the stage 1 loop reads up to 254 bytes with `m_currentDevice->read(m_buffer, 254)`, pads a short read with zeros to 256 and sends it; it breaks on `n < 254`. It therefore sends *file* bytes rather than CBM sector bytes, with no link bytes.

`fix/wheels-loader` commit `5d728148` changes that to send the raw CBM sector layout: `[next track, next sector, 254 data bytes]`, peeks the next 254-byte block so a full final block is still marked final (byte 0 = 0, byte 1 = payload length), pads only the last partial block, and stops when there is no next block. That branch is not merged into `main` directly; it is merged into `fix/all-protocols` (2026-12-25). Its commit message records no hardware test result; it was hardware-verified on `fix/all-protocols` on 2026-12-25 (below).

For `IEC_FLV_WHEELS44_S2_1581`, both `wheelsTransmitBuffer()` and `wheelsTransmitByteWait()` add the extra post-transfer handshake guessed from the protocol: release DATA, wait for CLK low, then assert DATA again.

### Stage 2 (`runWheelsStage2Loader`)

- Handshake: wait for CLK low, pull DATA low, raise CLK, wait 3 us.
- Main loop: wait for CLK high, receive a 4-byte command backwards. `cmd[0]` is the low byte of the function address; `cmd[1]` its high byte; `cmd[2]` and `cmd[3]` are the track and sector the session passes to the sector hooks (this is how the code uses them). The function table is the same for every drive type: `03` QUIT, `06` WRITE, `09` READ, `0c` READLINK, `0f` STATUS, `12` NATIVE_FREE, `15` GET_CURRENT_PART_DIR, `18` SET_CURRENT_PART_DIR, `1b` CHECK_CHANGE.
- `WRITE` receives 256 bytes and writes through `epyxWriteSector()`, then sends status. `READ` reads a sector and sends 256 bytes then status; `READLINK` sends only the two link bytes then status. Status is 1 for success and 2 for failure.
- **Stand-in answers** (documented in the source as places to look first if a native partition misbehaves):
  - `12` NATIVE_FREE returns `FF FF` (maximum free count) because nothing at this layer knows a native partition's free count. sd2iec returns the real count.
  - `15` GET_CURRENT_PART_DIR returns `18 1 1` (standard CBM directory block, partition 1). This is wrong for a native partition, whose root header is `1/1`.
  - `18` SET_CURRENT_PART_DIR receives three bytes and ignores them.
  - `1b` CHECK_CHANGE always returns `00` (unchanged); no disk-change tracking hook is wired up. sd2iec notes that a constant answer fails for some Wheels 4.4 drive modes (FD expects real values; 1571 4.4 expects 0 or `$80` from the disk).
- An unknown function ends the session. The session logs `wheels s2: quit/ended ... after N commands` and the last eight commands after releasing the bus; the print must happen after `interrupts()` because `Debug_printv` with interrupts off aborts in newlib's lock.
- Block transfers use the extra DATA/CLK handshake for `WHEELS44_S2_1581` via `wheelsTransmitBuffer()`/`wheelsTransmitByteWait()`; receive side adds a CLK-low wait before releasing DATA.

Sectors go through `IECFileDevice::epyxReadSector()`/`epyxWriteSector()`; `iecDrive` uses `m_vdrive` when present, otherwise its cached `sectorStream()` for any mounted container. `epyxWriteSector()` notes that there is no extra writability test: the attempt itself decides, and read-only media fails with a short write.

## Current state and history

- **2026-08-23 — byte layer.** All Wheels byte-timing variants were ported from sd2iec's AVR assembly into `geos.cpp`; the session loops (`fl-geos.c`) were not yet ported then.
- **2026-11-27 — shared GEOS flash/timing fixes.** GEOS timing tables were moved to `DRAM_ATTR`, block loops to `RAMFUNC`, waits became integer half-microseconds; without this a PSRAM flash cache miss or a ~4 us high-priority interrupt stall flipped sampled bits. GEOS_CMDHD timing was derived for the CMD HD resident turbo (see `geos.md`).
- **2026-11-28 — `e40adf5a` "feat(cmd): enhance Wheels 64 support with CMD HD timing adjustments and tests".** Three defects stopped Wheels 64 on CMD HD; all were in the session/byte layer, none in detection:
  1. `IEC_FLRX_WHEELS_2MHZ` was wired to the Wheels 4.4 1581 byte routines. sd2iec's `RXTX_WHEELS_2MHZ` is the GEOS 2 MHz receive plus 1581-2.1 send layout, so every command decoded as garbage and Wheels reset the C64. Fixed by moving `WHEELS_2MHZ` onto the GEOS receive/1581-2.1 send cases.
  2. With sd2iec's timing points the kernel loaded but the C64 crashed at a different address each boot (`Error near $0033`, `$04FC`). The HD entries now use `IEC_FLRX_WHEELS_CMDHD` with the timing derived from Wheels' own `SYSTEM1` routines. The FD and Wheels 128 entries keep sd2iec's `WHEELS_2MHZ` timing because their C64 code was not read.
  3. `geosWaitCLK()` fed the watchdog with unconditional `interrupts(); noInterrupts();` even though sessions call it with interrupts on. A session ending in that wait (reset, idle computer) returned with interrupts masked and the IWDT rebooted the board; it now feeds only when `!haveInterrupts`. That also fixed the GEOS session.
  Added the last-8-commands log and detection tests for the two CMD HD CRCs (`test_wheels64_hd_native_uses_cmdhd_timing`, `test_wheels64_hd_emulation_uses_cmdhd_timing`, `test_wheels64_1581_keeps_2mhz_timing`).
- **Hardware-verified 2026-11-28** (fujiloaf-rev0 + C64 Ultimate, PAL, 2 MB REU): `LOAD"STARTER",8` / `RUN` reaches the input-driver dialog after 66 + 159 + 12 clean commands. **Not tested:** the desktop itself, file operations, writes, and the stand-in answers to `NATIVE_FREE` / `GET_CURRENT_PART_DIR` (`$FFFF`, `18/1/1` — wrong for a native partition, whose root header is `1/1`).
- **Wheels needs an REU.** Without one it stops at `Wheels requires ram expansion`; enabling the U64's REU took a full `machine:reboot` before Wheels saw it.
- **2026-12-22 — `fix/wheels-loader` commit `5d728148`.** Stage 1 raw-sector fix (described above). Branch is based on `2eb0b923` and is **not merged** into `main` directly; it predates the PR #113 merge and was merged into `fix/all-protocols` on 2026-12-25. Nothing else in the Wheels files changed on that branch.
- **2026-12-25 — combined-branch hardware pass (lolin-d32-pro + C64 Ultimate, PAL, 2 MB REU, VDrive off).** After enabling the U64 REU (2 MB, full `machine:reboot`), `LOAD"STARTER",8` / `RUN` on `/sd/loaders/wheels/wheelsv4.4-s1.d64` produced three `startFastLoader()` entries: `wheels s1 64` (`F140`), `wheels44 s2` (`4BD6`) and a bare re-entry `wheels44 s2` (`FFFF`). `runWheelsStage2Loader()` ended cleanly (`wheels s2: quit after 60 commands`) with zero errors or aborts. U64 REST keyboard input worked on the Wheels boot dialogs: space accepted `Select Ram Expansion` (option 1, 17xx REU), return accepted `Bootup Settings`, `n` rejected the C1351D driver, and `y` accepted the `JOYSTICK` driver; Wheels then opened its desktop with the `WHEELS MASTER` icon. Desktop file operations and writes were not tested.

## Known issues, fixes tried, and next steps

- **Stage 1 raw sectors** — fixed in `5d728148` and verified on `fix/all-protocols` with `/sd/loaders/wheels/wheelsv4.4-s1.d64` (Wheels desktop reached, 2026-12-25).
- **Stage 2 native-partition stand-ins** — `NATIVE_FREE` and `GET_CURRENT_PART_DIR` return made-up values; if Wheels misbehaves on a native CMD partition, implement real answers from the image's partition header/BAM (the root header is `1/1`). `SET_CURRENT_PART_DIR` is ignored.
- **Disk change** — `CHECK_CHANGE` always returns 0; no `mediaGeneration()`/disk-change integration is present in Wheels stage 2. sd2iec notes constant answers break some Wheels 4.4 modes.
- **Extended 1581 handshake** — implemented for `WHEELS44_S2_1581` only, as described; not hardware-tested.
- **Untested variants** — Wheels 128, 1571, 1581, FD (native and emulation), CMD HD emulation timing, Wheels 4.4 (1 MHz, 1571, 1581), NTSC, and the CMD HD path beyond detection/boot-to-dialog. The C64 code for FD and Wheels 128 was never read, so their `WHEELS_2MHZ` timing is still sd2iec's.
- **Detection test coverage** — `test/native/test_fastload_detect` covers the CMD HD Wheels CRC timing selection; session/byte layers are hardware-only.
- **REU requirement** — document/check on every test setup.

## Test media and references

- `/sd/loaders/wheels/wheelsv4.4-s1.d64`, `/sd/loaders/wheels/wheelsv4.4-s2.d64` — Wheels 4.4 test disks on the development board's SD card.
- `/sd/wheels64en.dhd` — CMD HD Wheels 64 image used for the CMD HD path (also `/sd/wheels128en.dnp` for DNP tests).
- sd2iec documentation: `doc/wheels-protocol.txt`, `doc/geos-protocol.txt`; reference implementation `src/fl-geos.c` (local copies at `/tmp/sd2iec`).
- `AGENTS.md`: Important Notes under "Wheels 64 on a CMD HD image" and the GEOS timing/flash entries; commit `e40adf5a`.
