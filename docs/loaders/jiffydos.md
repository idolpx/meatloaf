# JiffyDOS

| | |
|---|---|
| **Status** | Implemented. Hardware-verified on the IEC host path and the DOS command path. |
| **Family** | Hardware / cartridge byte codec (`IEC_FP_JIFFY`, id 1). Needs a JiffyDOS ROM in the computer; the drive side is emulated. |
| **Source** | `lib/bus/iec/protocol/jiffydos.cpp`, dispatch in `lib/bus/iec/IECBusHandler.cpp`, command path in `lib/bus/iec/IECFileDevice.cpp`. |
| **Branch** | On `main`. No dedicated loader-loop branch. |
| **Test media** | C64 Ultimate with JiffyDOS ROM, 1541/1571/1581 drives (host path); DOS layer tested against `/sd` media. |

## Detection

JiffyDOS uploads no drive code, so there is no CRC row and no handler table entry.

- During the first address byte under ATN, the computer delays CLK high by more than 200 us
  before the last bit. A device with JiffyDOS enabled answers by pulling DATA low for 80 us.
  The check is in `IECBusHandler.cpp` (the `(i==7) && (bytenum==1)` branch) and sets
  `S_JIFFY_DETECTED` on the device.
- When the computer later TALKs with secondary address `0x61`, the handler switches to the
  JiffyDOS block-transfer mode (`S_JIFFY_BLOCK`) and presents secondary `0x60` to the device.
- The family is enabled by default in `IECFileDevice::begin()` and is present on every board
  (`IECConfig.h`: `IEC_FP_JIFFY`).

## Protocol

Two data bits per clock step in both directions, with fixed sampling points from the C64 and
1541 ROMs:

- **Receive from computer** (`receiveJiffyByte`): samples bits 4/5 at 14 us after CLK high,
  6/7 at 27 us, 3/1 at 38 us, 2/0 at 51 us, EOI at 64 us, then acknowledges with DATA low
  (the sender checks the acknowledge at 83 us).
- **Transmit to computer** (`transmitJiffyByte`): places bits 0+1 at 16.5 us after DATA high,
  2+3 at 27.5 us, 4+5 at 39 us, 6+7 at 50 us, then signals more-data / EOI / error at 61 us
  and waits for the receiver's DATA-low "done".
- `transmitJiffyBlock` sends a byte block after the initial handshake.
- `transmitJiffyByteHost`, `receiveJiffyByteHost` and `receiveJiffyBlockHost` implement the
  host (master) side used by `iec dump` / `iec write` / `iec copy`; `jiffyStats()` counts late
  bytes so the block mover can retry.

## Fixes and history

- **`af0d98ca` — hold EOI long enough for a VIC bad line.** `transmitJiffyByte` used to release
  DATA at 61 us. A VIC bad line can delay the receiver by 40-43 cycles, so it saw CLK high and
  DATA high ("error", ST `$42`), dropped the last byte and still reported success. EOI is now
  held until 110 us and DATA is released at 114 us. Tested on lolin-d32-pro with a C64 Ultimate
  (NTSC, JiffyDOS) and the `libnet_uci` soak: 4563 cycles with 4 failures before, 4594 cycles
  with 0 failures after; directory, LOAD and a file browser checked by hand. **Not tested on
  PAL.**
- **`e28daa33` (PR #102) — hang when ATN arrives while `task()` is busy.** An ATN edge taken
  while `m_inTask` was set was dropped by the interrupt handler; the device then pulled DATA
  low late during `canRead()`, JiffyDOS read that as a Jiffy answer and both sides waited with
  no timeout. The handler now checks for the unhandled ATN right after clearing `m_inTask`,
  before `canRead()`.
- **`d01b6179` — IEC host late-byte handling.** Late bytes are measured on the host clock and
  the block or command is retried; a `U2` that was cut short gets its possible target blocks
  rewritten. JiffyDOS block commands are sent in standard protocol.
- **2026-12-25 — shared ATN glitch filter not used in JiffyDOS.** On combined branch `fix/all-protocols`, routing JiffyDOS ATN abort checks through `isATNIdleFiltered()` appended a spurious `0x5C` (`\`) byte to `OPEN` filenames and let one extra byte be sampled or sent after the computer asserted ATN. ATN low is the normal end of a JiffyDOS receive/transmit transaction, so `jiffydos.cpp` keeps raw `readPinATN()` checks; GEOS and GI Joe then passed on the combined branch.
- **Hardware verification (from `AGENTS.md`)**: lolin-d32-pro, results compared by MD5 with
  the source: 1541 JiffyDOS 5.0 write 419 s / dump 280 s, 1571 D71 write 1113 s / dump 894 s,
  `iec copy 8 9` 1541 -> 1571 785 s, 1581 JiffyDOS 6.0 D81 write 853 s / dump 534 s. The DOS
  layer (`U1`/`U2`, status, directory) was verified 2026-11-27 on fujiloaf-rev0 with a C64
  Ultimate running JiffyDOS, VDrive off.
- The host transfer runs on core 1 (`iec_host`, priority 18) because core 0 with Wi-Fi
  produced 345 late bytes in the same write against 1 on core 1.

## Open items and notes

- The EOI hold fix (`af0d98ca`) has only been tested at NTSC speed; PAL is still unmeasured.
- `noInterrupts()` still leaves level-4/5 ESP32 interrupts enabled; late bytes are handled by
  retry on the host path, not eliminated.
- The IEC host path refuses to talk JiffyDOS to a Meatloaf virtual device at the same ID, and
  waits 700 us for the first standard byte after a turn-around because an unaddressed stock
  1571 pulls DATA around 495 us after an ATN release.
- Reference detail is in `docs/iec-host.md` sections 4, 7 and 8; the capture workflow is the
  `iec-logic-analyzer` skill.
