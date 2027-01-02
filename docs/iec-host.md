# IECHost and the IEC bus

Status: 2026-12-16. This document describes the code as it is, not as it is planned.

- Host side: `lib/bus/iec/IECHost.h`, `lib/bus/iec/IECHost.cpp`
- Bus and device side: `lib/bus/iec/IECBusHandler.h`, `.cpp`, `IECDevice.h`
- JiffyDOS: `lib/bus/iec/protocol/jiffydos.cpp`
- Console commands: `lib/console/Commands/IECCommands.cpp`, `IECDiskCommands.cpp`
- Disk transfer: `lib/bus/iec/IECBlockMover.h`, `.cpp`, `iec_disk_image.h`, `.cpp`

The bus code began as David Hansle's IEC implementation for sd2iec-style
devices. `IECHost` is the opposite role: Meatloaf is the bus master, the way a
C64 is, and physical drives are the devices.

## 1. Roles and architecture

One `IECBusHandler` (`systemBus`, `IEC`) owns the three signal lines and can
work in two roles:

1. **Host (bus master).** `IECHost` wraps it. The host drives ATN and both
   data lines, addresses devices with LISTEN/TALK, and owns the byte timing.
2. **Device.** `IECDevice` subclasses sit on the same bus and answer their own
   device numbers. `iecDrive` is a virtual 1541 driven by a 1541 ROM image
   (`/sd/.rom/dos1541`). Printers and network devices are other subclasses.

Both roles are mutually exclusive in time. `IECHost` calls
`IECBusHandler::setHostMode(true)` for a transaction. `IECBusHandler::task()`
returns at once while host mode is set, so the virtual devices stay silent for
the whole transaction. This is why a host transaction must be short, and why a
virtual drive on the same ID as a physical drive is a conflict (section 9).

Host-mode work runs on the console executor task, not on the IEC bus task.
`IECHost` is not a real-time task; its byte loops run with interrupts off and
must be reviewed like any other IEC timing code.

## 2. The bus

Three open-collector lines, active LOW:

- **ATN** - the master asserts it to start a command.
- **CLK** - by the sender under ATN, by the talker in a data phase.
- **DATA** - a data bit, an acknowledge, or a "busy" handshake, depending on
  the phase.

`writePinCLK(true)` and `writePinDATA(true)` **release** a line. `false` pulls
it LOW. A device can hold a line LOW without the board driving it, which is the
source of most stuck-bus failures: the host must wait for the device to release
the line, not assume it has.

The RESET line is input-only on the `lolin-d32-pro` build. The board **cannot
reset a 1541**. Only the 1541's own power cycle clears a wedged drive. ATN can
free a held line (`iec atn <ms>`, `resetBus()` uses a short pulse), but it does
not reset the drive's DOS.

### Host mode entry

`enterHostMode()` does, in order:

1. Wait up to 10 s for ATN, CLK and DATA to all read HIGH. A drive that is
   reading or writing a sector holds DATA (and often CLK) LOW. Starting a
   command in that window produces `listener did not release DATA before the
   byte` and leaves the drive stuck.
2. Start the transaction deadline (`setTimeout(ms)`, default 2000; the console
   file commands raise it to 600000).
3. Save and disable the ATN interrupt, then set `m_hostMode`.

`exitHostMode()` releases both lines and restores the interrupt. Every failure
path in `IECHost` must reach it; a missing call leaves the next transaction in
host mode with a dead interrupt.

## 3. Host side: ATN bytes

An ATN sequence starts with `beginATNSequenceHost()`:

1. Release DATA, wait 50 us. **CLK is left as it is**: after a byte the host
   sent, CLK is LOW and stays LOW until ATN, as the C64 KERNAL keeps it.
   Releasing it first means "talker ready" to a listening 1541, which releases
   DATA and starts its EOI timer; ATN then arrives in the middle of that and
   the drive never answered the UNLISTEN after `OPEN 2,"#"` (capture
   2026-12-14).
2. Refuse if another master already holds ATN LOW.
3. Pull ATN LOW, wait 10 us. `writePinATN()` uses the fast register path; the
   `pinMode()` it used before took 130 us per call, and the host missed the
   1541's 80 us CLK pulse on a TALK turn-around.
4. Pull CLK LOW ("data not valid").
5. Wait up to 1 ms for some device to pull DATA LOW (the ATN acknowledge).
   Record the acknowledge time (`lastAtnAckUs()`).
6. Keep CLK LOW until 1 ms after ATN fell (the KERNAL's `W1MS` in LIST1). A
   listener that just acknowledged a byte still holds DATA, so step 5 returns
   at once; without this the host released CLK 8 us after pulling it.

Each command byte is then sent with `transmitIECByteHost(data, eoi, detectJiffy)`:

1. Release CLK, poll up to 1 s for DATA HIGH (the listener ready). The poll
   runs with interrupts off, in 1 ms slices, so that seeing DATA HIGH and
   pulling CLK LOW happen in one critical section: a task switch in between
   delayed CLK by 421 us in a capture, the drive read an EOI, and took
   `U1 2 0 ` as a complete command.
2. Interrupts stay off.
3. EOI: wait for DATA LOW, then DATA HIGH (the listener's 80 us acknowledge).
   No EOI: wait 80 us between bytes.
4. Hold CLK LOW, set DATA to the bit, wait 60 us, release CLK for 60 us, pull
   CLK LOW again. Eight bits, LSB first.
5. Release DATA and wait up to 1 ms for the listener to pull it LOW. Wait
   100 us of inter-byte gap. Interrupts on.

The JiffyDOS detection marker is inserted **before bit 7** (`i == 7`): release
DATA, wait 60 us, and wait up to 1 ms for the device to pull DATA LOW. If it
does, the device answered. The answer is a ~96 us LOW pulse on a real 1541.
The host waits for the pulse to end, then sends bit 7. The answer is stored in
`m_jiffyDetected` (cleared by each ATN sequence) and `m_jiffyAnswered` (sticky).

`IECHost::atnByte()` is the one place that decides whether a byte carries the
marker:

```cpp
const bool d = wantJiffy(detect) && (address || m_atnJiffy);
```

- The **address byte** (LISTEN/TALK) always asks while the switch is on.
- When the drive answers, `m_atnJiffy` is set and **every later byte in that
  transaction** carries the marker: OPEN/CLOSE/REOPEN secondaries, UNLISTEN and
  UNTALK.
- A drive that does not answer (standard DOS) gets no marker on the later
  bytes. The capture in section 7 shows why this matters: a standard drive
  left holding DATA after a marked UNLISTEN could not start the next command.

`m_atnJiffy` is reset at the start of each data transaction (`sendCommand`,
`cmdOpen`, `writeChannel`, `readChannel`, `readFileToPsram`, `readJiffyBlock`).
It is not a cached device property; the answer is valid for the session only.

Two ATN exits exist:

- `endATNSequenceHost()` releases ATN and both lines.
- `endATNSequenceReceiveHost()` is the turn-around. It sets DATA LOW (receiver
  ready) and CLK HIGH **while ATN is still LOW**, then releases ATN inside the
  no-interrupt block. Doing it in the other order lets the drive release DATA
  and pull CLK LOW first; the drive then holds CLK and the read stops with
  `talker never released CLK`. The handover time is measured
  (`handLastUs()`, `handMaxUs()`).

## 4. Host side: standard data transfer

`receiveIECByteHost()` is the standard receiver:

1. Poll up to 1 s for the talker to release CLK ("ready to send").
2. Release DATA ("ready for data").
3. Wait 300 us for CLK LOW. If it does not come, this is EOI: pull DATA LOW
   for 60 us as the acknowledge, then wait for CLK LOW. (The KERNAL uses
   256 us; this drive read normal bytes as EOI at 256 us in about half the
   scans, so the code uses 300 us.)
4. Eight bits: wait CLK HIGH, sample DATA, wait CLK LOW.
5. Pull DATA LOW ("busy, byte taken").

`transmitIECByteHost()` sends the standard byte in the reverse direction. The
listener acknowledges each byte with a DATA LOW pulse; EOI has its own
DATA-low/DATA-high sequence.

Three timing rules come from captures (2026-12-15):

- **The wait for "ready for data" runs with interrupts off, in watchdog-length
  slices** (`IWDT_FEED_TIME`, 500 ms with the 800 ms watchdog). A listener starts
  its EOI timer the moment it releases DATA; a gap between seeing that and
  pulling CLK reads as EOI. 1 ms slices left ~430 interrupt-enabled gaps per
  U2 wait and one of them was stretched to ~800 us.
- **Even with interrupts off the host can stall.** `noInterrupts()` masks only
  level 1-3; a 244 us gap was captured on a 1571 write (block 46/17) and the
  drive took the byte as EOI. The poll remembers the last time it saw DATA low;
  a byte whose CLK goes low more than 150 us after that is counted
  (`stdTxLate`), and the block mover sends the block or command again
  (section 8).
- **The first standard byte after a turn-around waits until 700 us after ATN
  was released.** An unaddressed stock 1571 pulls DATA low for ~59 us at
  ~495 us after every ATN release. A talker already sending then gets a bit
  forced to 0: the 1581's status `73` read as `53`, and `26`/`66` would read
  as `24`/`46`. The talker waits for DATA with no timeout, so holding DATA
  until the pulse is over costs nothing.

The first status byte can arrive with its bits one cell late: `'0'` (0x30) can
read as 0x60. `readStatus()` corrects this only for the first byte, and only
when the half of the value is a decimal digit. See the note in `IECHost.cpp`
and captures `/tmp/ml_cap_stat5.raw`, `/tmp/ml_cap_stat7.raw`.

## 5. Host side: the command layer

Command constants (`IECHost.h`): `LISTEN = 0x20|id`, `TALK = 0x40|id`,
`UNLISTEN = 0x3F`, `UNTALK = 0x5F`, `OPEN = 0xF0|ch`, `CLOSE = 0xE0|ch`,
`REOPEN = 0x60|ch`.

The high-level operations:

| Function | Wire sequence |
|---|---|
| `sendCommand(id, cmd)` | LISTEN, OPEN 15, data (EOI), UNLISTEN |
| `openCommandChannel(id)` | LISTEN, OPEN 15, UNLISTEN (no name) |
| `sendCommandReopen(id, cmd)` | LISTEN, REOPEN 15, data (EOI), UNLISTEN |
| `cmdOpen(id, ch, name)` | LISTEN, OPEN|ch, name (EOI), UNLISTEN |
| `writeChannel(id, ch, data, eoi)` | LISTEN, REOPEN|ch, data (EOI), UNLISTEN |
| `readChannel(id, ch, ...)` | TALK, REOPEN|ch, turn-around, data, UNTALK |
| `readFileToPsram` | one TALK for the whole file, so no boundary byte is lost |
| `readStatus(id, ...)` | TALK 15, REOPEN 15, status line, UNTALK |
| `resetStatusChannel(id)` | LISTEN, OPEN 15, UNLISTEN, LISTEN, CLOSE 15, UNLISTEN, 20 ms |
| `cmdClose(id, ch)` | LISTEN, CLOSE|ch, UNLISTEN |

Rules learned from the 1541:

- **Open channel 15 once.** Repeated OPEN 15 takes a new drive buffer. Send
  later commands with REOPEN 15, the way `PRINT#15` does.
- **CLOSE 15 closes every open file** (1541 DOS 2.6 branches to CLSALL). Never
  put CLOSE 15 inside a block loop. `resetStatusChannel()` is only for a status
  read that needs a fresh line.
- **A leading CR breaks a JiffyDOS command.** `UI` sent with Jiffy returns
  `73,JIFFYDOS 5.0 1541,00,00`; `\rUI` returns `31,SYNTAX ERROR`. The CR was
  removed from every block command. In a standard session a leading CR is
  accepted, which is why the old code had it.
- **A TALK needs a secondary address.** The TALK address alone makes a 1541
  enter its sender and go idle again; the channel comes from the secondary
  byte. Every TALK sends REOPEN|channel.
- **LISTEN does not keep DATA LOW on every drive.** A measured JiffyDOS 5.0
  1541 does not use the "I am here" hold after LISTEN, so `probeDevice()` has a
  TALK turn-around fallback.

### Status reads

`readStatus()` reads channel 15. A JiffyDOS drive answers a Jiffy status read
with **one byte** (its own byte count says 1) unless channel 15 is reset first.
With `resetStatusChannel()` (OPEN 15, CLOSE 15) the whole line comes. Both
reads return the same `48 6F` prefix.

The default status read therefore stays on the **standard** protocol, even
when Jiffy is enabled. This is the one ATN path that `atnByte()` does not mark.
`forceJiffy` (used by `iec jiffy`) resets the channel and reads with Jiffy.

This is a deliberate exception. The real C64 capture marks the status TALK too
(section 7), so a future change should unify it — but only with a working drive
to test the one-byte behavior and the CLOSE 15 side effect. `readStatus()` is
the one ATN path that does not go through `atnByte()`.

### Class surface

`IECDeviceInfo` (per device): `present`, `initialized`, `protocol`
(`IEC_HOST_PROT_NONE`, `JIFFY`, `EPYX`, `FC3`, `AR6`, `DOLPHIN`, `SPEEDDOS`),
`kind`, `status[256]`, `statusCode`.

`scanBus(from, to)` probes a range and identifies each device. It first waits
until all lines have been high for 20 ms, for up to 10 s: between two bytes, and
while a drive looks for a sector, the lines of a running LOAD look idle or stuck,
and a scan would end it. Lines that do not move for 2 s count as no transfer: a
C64 after power-on, or a device that hangs. If CLK or DATA is low then, one ATN
pulse (`clearBusHold()`) frees a device that hangs. If ATN, CLK or DATA is still
low, `scanBus()` returns `SCAN_REFUSED` and `lastError()` names the line. Nothing
is known about any ID then, and `iec scan` keeps what earlier scans stored.

A computer that starts to use the bus while the scan runs pulls DATA low too, and
that looks like an answer from the ID that is being probed. So a device that
gives no status line, such as a printer, counts only if it answers a second time
when the bus is free again. If it does not, `answeredOnce` is set: it is a drive
that hangs, or the computer. `iec scan` shows it as "answered once, then not
again" with the failure, and changes neither its stored record nor a virtual
device with that ID. The computer can hide a device too, so a range in which
nothing was found is probed a second time.

If the bus does not become free again between two probes, the scan stops: with
`*truncated` when it found something, else with `SCAN_REFUSED`. IDs that it did
not probe have no entry in `getDevices()` and keep their stored record. A scan
can still end a transfer that the computer begins while an ID is probed.

`probeDevice(id)` answers "is this ID present"; it sets `protocol = NONE` and does not negotiate.
`identify(id)` sends `UI` and fills the status. The live protocol choice is the
per-session `m_atnJiffy`, not `IECDeviceInfo::protocol`, so do not read that
field as a negotiated result.

Diagnostics: `lastError()`, `lastLevels()`, `lastAtnAckUs()`, `lastDataTrace()`,
`lastTurnaroundUs()`, `handLastUs()`/`handMaxUs()`.

### Deadlines and idle waits

- Every transaction has `m_deadlineMs` (default 2000). `deadlineExpired()` is
  checked in the read/write byte loops.
- `waitListenerIdle(jiffy)` releases both lines and polls up to 5 s for the
  drive to let go after a Jiffy send. A 1541 can hold the bus while it writes
  the buffer it just received.
- `sendCommand`/`cmdOpen`/`writeChannel` call it before the final UNLISTEN.
- `readChannel` releases DATA and waits 200 us before UNTALK. A block read can
  stop on the byte count instead of EOI, and the drive keeps the talker role
  until it sees DATA HIGH.

## 6. Device side

The device role is an `IECDevice` on the same `IECBusHandler`. The bus handler
answers ATN for every attached device; the subclass handles the command.

### ATN interrupt and command decode

- `atnRequest()` runs on the ATN falling edge. It pulls DATA LOW ("I am here")
  so the master sees a device, releases CLK, and clears the Jiffy/SpeedDOS/
  Dolphin detection flags for every device.
- `handleATNSequence()` receives the primary address with
  `receiveIECByteATN(primary, 1)`, then secondary addresses (byte number 2 and
  later). It stops after a secondary address (`(data & 0x60) == 0x60`), except
  CLOSE, which the 1541 processes immediately.
- LISTEN calls `device->listen(secondary)`. TALK calls `device->talk(secondary)`
  and then waits for the master's CLK HIGH role reversal. UNLISTEN/UNTALK call
  `unlisten()`/`untalk()`.
- With JiffyDOS enabled, TALK with secondary `0x61` switches the device into
  **block transfer** mode (`S_JIFFY_BLOCK`), for `LOAD` of a whole file.

### Device byte receive under ATN

`receiveIECByteATN(data, bytenum)` is the device's mirror of the host sender:

1. Wait CLK HIGH, release DATA, wait for DATA HIGH.
2. Wait up to 200 us for CLK LOW. If it is late, the master is signalling EOI
   under ATN: acknowledge with DATA LOW for 80 us, then continue.
3. Eight bits: wait CLK HIGH, sample DATA, wait CLK LOW.
4. Pull DATA LOW to acknowledge the byte.

The Jiffy detection is checked at bit 7 of **byte 1**, the primary address:

```cpp
if( (i==7) && (bytenum==1) && !waitPinCLK(HIGH, 200) )
```

If the addressed device has Jiffy enabled, it pulls DATA LOW for 80 us. This is
the device's "yes, I am JiffyDOS" answer. The host's marker on later bytes is
not answered by this emulation; the real 1541 runs the detection on every byte
and its answer is visible where the data bit lets it show (section 7). The
real answer is 96 us; this implementation uses 80 us.

### Device data phase

- `receiveIECByte(canWriteOk)`: release DATA, wait for CLK LOW (200 us EOI
  window), read 8 bits, pull DATA LOW to acknowledge, call
  `m_currentDevice->write(data, eoi)`.
- `transmitIECByte(numData)`: pull CLK LOW for 80 us per bit, set DATA, release
  CLK for 70 us; EOI keeps CLK HIGH before the first bit and waits for the
  DATA LOW/HIGH acknowledge. A verify-error case (receiver already ready) also
  sends EOI.
- The device side of the Jiffy data phase:
  - `receiveJiffyByte()` samples the four inverted pairs 14, 27, 38 and 51 us
    after CLK HIGH and EOI at 64 us, then pulls DATA LOW at 80 us.
  - `transmitJiffyByte()` writes pairs at 16.5, 27.5, 39 and 50 us after DATA
    HIGH, then EOI at 61 us; the receiver acknowledges by pulling DATA LOW.
  - `transmitJiffyBlock()` sends a whole LOAD block: it pulls DATA LOW and
    releases CLK to start, writes the pairs at 6, 17, 27 and 39 us after each
    Go, and ends with CLK LOW and DATA HIGH.

### What the device callbacks see

`IECDevice` gives `talk(secondary)`, `listen(secondary)`, `untalk()`,
`unlisten()`, `canWrite()`, `write(data, eoi)`, `canRead()`, `read()` and
`peek()`. All of them must return within the bus timing; `canWrite()` and
`canRead()` may ask for more time by returning a negative value, and the bus
handler retries. `IECFileDevice`/`iecDrive` implement CBM-DOS on top of these.

The virtual 1541 is a separate device from the host. If a virtual drive and a
physical drive share an ID, both answer, and the host's transactions fail. See
section 9.

## 7. JiffyDOS

### Detection principle

The controller marks a byte by holding CLK LOW past bit 6. A JiffyDOS device
checks DATA at a fixed point and answers by pulling DATA LOW for about 96 us.
The marker is a controller action, so the device only answers when the
controller provides it. `IECHost` asks on the address byte, then on all later
ATN bytes of a Jiffy session.

### Real C64 to 1541 capture

The captures are from a C64 Ultimate running JiffyDOS, talking to the 1541.
They are 1 us per sample, stored one byte per sample with bit 0 = ATN, bit 1 =
CLK, bit 2 = DATA (1 = HIGH). Files: `/tmp/ml_c64u_status2.raw`,
`/tmp/ml_c64u_load.raw`.

Every ATN byte has the detection. The gap before the last bit is 488 to 531 us
on each byte; a normal bit gap is 96 to 163 us.

| Byte | Extra gap before the last bit |
|---|---|
| LISTEN 8 | 500 us |
| SA 15 | 531 us |
| UNLISTEN | 488 us |
| TALK 8 | 499 us |
| SA 15 | 531 us |
| UNTALK | 531 us |

The drive's answer is a 96 us DATA LOW pulse where the data bit lets it show.
The status capture shows two pulses: one on the TALK, one on the SA. So the C64
marks the status TALK as well.

After the drive's answer the C64 waits about 115 us before the last bit. The
host does the same: `transmitIECByteHost()` waits 115 us after the answer when
the drive answered (added 2026-12-14).

### Host send byte

`transmitJiffyByteHost()` writes the four pairs at 11, 24, 35 and 48 us after
the Go (release CLK). EOI is sent at 61 us as CLK HIGH and DATA LOW, held to
80 us. The drive acknowledges by pulling DATA LOW about 75 us after the Go and
holds it about 270 us. The acknowledge wait runs with interrupts still off: with
them on, a task switch longer than those 270 us hid the whole acknowledge, the
1 ms wait ran out on a released DATA, and the command was abandoned part way
(`B-` then UNLISTEN; the drive answered 30,SYNTAX ERROR).

A real C64 (JiffyDOS, captured 2026-12-14) writes the pairs at the same times:
11, 24-25, 35-36 and 48-49 us at 1 MHz resolution, against 11-12, 24-25, 35-36
and 48-49 us from Meatloaf. The C64 waits 31-39 us (or longer) after the drive
releases DATA before its Go; Meatloaf waits 4-5 us. Both are taken by the drive
(the acknowledge then comes 69-77 us after the Go for the C64, 74-76 us for
Meatloaf).

After the last byte the host keeps CLK LOW until the UNLISTEN. For an EOI
byte `transmitJiffyByteHost()` pulls CLK LOW itself, after the acknowledge and
with interrupts still off; doing it later in `waitListenerIdle()` left CLK
released for 9.7 ms once when the task was preempted. The drive runs the command at the EOI and then releases
DATA to ask for the next byte; with CLK already released that is a Go, the
drive clocked in a phantom byte, and the next `U1` answered 30 or 32,SYNTAX
ERROR about once in 100 blocks. The C64 sends the UNLISTEN at once instead.

The DATA-high poll before the Go also runs with interrupts off, in 1 ms
slices, so seeing "ready" and the Go are one critical section.

`waitTimeout()`, `waitPinDATA()` and `waitPinCLK()` are `RAMFUNC`. Every byte
routine calls them inside its timed window with interrupts off; from flash, a
cache stall held the host 263 us after a listener's "ready", past the 200 us
EOI timeout, and a TALK byte went out as `0x40` with EOI. Check with
`xtensa-esp32-elf-nm` that they stay at `0x4008…`.

Measured 2026-12-15 on the JiffyDOS 5.0 1541 with all of the above: three
consecutive Jiffy dumps of 683 blocks, the first under repeated HTTP fetches of
a 170 KB file, each with md5 `5c918a05…` (the standard-mode image), 174848
bytes received, 12441 sent (no retried command), 0 anchor misses and 0 missing
acks.

This is an open-loop send: a level-4/5 interrupt of ~4 us can still delay a
pair past the drive's sample, and the send itself cannot detect that. None was
seen in the measurements below.

### Host receive byte

`receiveJiffyByteHost()` waits for the talker to release CLK, waits 36 us after
"ready", checks that CLK is still released (and if not, waits for "ready" and
the 36 us again), releases DATA (the Go), and samples the four pairs at 2, 12, 22 and
33 us after the Go, EOI at 44 us, then pulls DATA LOW at 50 us.

The first pair has no change to anchor on when its bits are both 1. The code
uses a 12 us window to find pair 0's change; if there is none, it uses the
nominal 14 us grid. Anchoring only on the change made ` OK` of
`00, OK,00,00` read a full pair late; anchoring only on the Go broke bytes that
start at 7 us. Both cases are handled. The measured sample set is codified in
the `JR_*` enum.

The re-check after the gap matters at the TALK turn-around: CLK is released
there because the host just let go of it, and the 1541 pulls it LOW only ~36 us
later. Taking that as "ready" put the Go 1 us after the drive's real "ready",
the drive started 63 us late, and the host sampled an idle bus: block 15/0
(which starts with `0F`, so its first two pairs carry no edge) read 0 bytes on
every retry.

Counters: `iec state` prints `jiffy[rx, tx, rx anchor miss, tx no ack, rx late,
tx late] standard tx late`, zeroed by `iec state reset`. An anchor miss is a
receive that found the talker not ready at the Go or read the idle-bus pattern;
a missing ack is a send the listener never acknowledged. A late Jiffy byte is
one where the host's own clock shows a pair sampled or written more than 2 us
off its slot (a stall the drive cannot see; the bits may be wrong); a late
standard byte is one that started more than 150 us after the listener was
ready (section 4).

A JiffyDOS read also waits up to 150 us for the talker's CLK-low turn-around
before the ready check: a 1581 turns at 40 us, after the 36 us check, and byte
0 of 84 of 3200 blocks read as `$AA` until it did.

### Block protocol

`readJiffyBlock()` sends TALK + secondary `0x61`. `receiveJiffyBlockHost()` then
reads one block in escape mode:

- A block starts with DATA LOW and CLK HIGH.
- The host pulls DATA LOW for a short Go (4 us) and reads the block-end flag
  from CLK there.
- The pairs are sampled at 15, 25, 36 and 47 us after the Go (the talker writes
  at 6, 17, 27, 39 us).
- After the block, the talker releases CLK. DATA LOW means another block;
  otherwise a CLK LOW pulse ends the stream.

The dump and write use the **command channel** for block access (`U1`/`U2`),
not the LOAD block protocol. A 1541 with JiffyDOS 5.0/6.01 stayed on the byte
protocol after TALK `0x61` (CLK low + DATA high for ~550 us, then a byte), so
`readJiffyBlock()` has no working path on this drive and is unused by the
console.

### Session rules

- The detection answer is valid for the session only. Do not cache it.
- The status read and channel 15 rules are in section 5.
- `listener did not release DATA before the byte` means the drive holds DATA
  LOW at the start of a byte. Wait, or power-cycle the drive if it stays low.

## 8. Disk access: `iec dump`, `iec write` and `iec copy`

The commands are in `IECDiskCommands.cpp`; the block transfer is an
`IECBlockMover` (`lib/bus/iec/IECBlockMover.h`), so a faster transfer can replace
the standard one without touching the commands.

### Commands

- `iec dump <id> [p<n>] <file>` detects the drive (`IECHost::detectDrive()`,
  M-R `$FEA4`/`$A6E8`/`$E5C5`, each read tried 3 times before the `UI`
  fallback, which resets the drive), picks the image format from the drive or,
  with `p<n>`, from the partition's `G-P` type and size, and prints
  `#8 1541 -> D64 (683 blocks)`. A file name with no extension gets the
  format's. An extension names another format the drive can produce (`.d64` from
  a 1571); one it cannot produce is refused before anything is read.
- `iec write <id> [p<n>] <file>` checks the image against the drive, prints the
  disk's header, counts down 5 s (ESC cancels, nothing is written), writes every
  block and sends `I0` so the drive reads the new BAM.
- `iec copy <src> [p<n>] <dst> [p<n>]` does both, block by block, between two
  drives. A disk error on the source writes zeros and is counted.
- Status 20-29 on a dump is a disk error: the block is written as zeros, the
  error byte is recorded and the image gets the error-info variant
  (D64/D71/D81). On a write it ends the transfer.
- ESC ends any of them; a dump removes its partial file. A failure prints the
  bus levels at the failure and after the cleanup.
- **A whole CMD HD (`.dhd`) cannot be dumped over the bus.** Block commands
  address the selected partition only, and the drive has no IEC command for raw
  LBAs of the system area (HD-TOOLS does it with drive code). `iec dump <id>
  x.dhd` says so; dump partitions with `p<n>`. Not hardware-tested (no CMD HD).

### The 1571's sides

- A 1571 decides single- or double-sided **from the disk**, not from the BAM's
  flag: a single-sided disk with `$80` in BAM byte 3 still answers
  `66,ILLEGAL TRACK OR SECTOR` at 36/0. The check is `U1` of 36/0 in 1571 mode.
- A dump of a single-sided disk dumps the current side as D64; an explicit
  `.d71` is refused.
- A D71 written to a single-sided disk formats it double-sided first
  (`N0:D71,<image id>`, 1-2 minutes); both sides are overwritten.
- A D64 written or copied to a double-sided disk carries a 1541 BAM, which
  makes the disk single-sided; the back side is lost. Both commands warn before
  the countdown. When the check itself fails, the warning says so and gives the
  reason instead of staying silent.
- `U0>M1` drops the `#` buffer (the next `U1` answered `70,NO CHANNEL`): the
  mover reopens both channels after it, with `I0`.

### The standard mover

`IECStandardMover` is OpenCBM's standard transfer: reset channel 15, open
channel 2 with `#` (tried 3 times, 1 s apart: a drive reset by a scan just
before still holds DATA), open 15 once; `U0>M1` for a D71 and `CP<n>` for a
partition; per block `U1 2 0 t s`, the status, `B-P 2 0`, then 256 bytes from
channel 2 (and the reverse with `U2` for a write).

- **U1 does not move the buffer pointer** (1541 ROM $CD5F): without `B-P 2 0`
  the next read starts where the last one ended and returns 0 bytes.
- Reset channel 15 **before** opening channel 2. A CLOSE 15 closes every open
  file, including the block channel.
- Commands always go with the standard protocol: a late JiffyDOS byte can carry
  wrong bits, and a `U2` with a wrong digit writes another block.
- **Resends.** Nothing is on the disk until the `U2`. A block whose data had a
  late JiffyDOS byte (`txLate`/`rxLate`) or a late standard byte (`stdTxLate`)
  is sent or read again, up to 10 times; a data send the drive stopped
  acknowledging reopens the channels first. A command with a late byte is sent
  again (the drive may have run it cut short).
- **A `U2` cut short.** The drive runs whatever command it holds when the host
  gives up: `U2 2 0 46 17` cut after `1` writes the block to 46/1. Only a cut
  that leaves at least one sector digit is a complete command
  (`iecU2StrayTargets()`: sector/10, and sector/100 for a three-digit DNP
  sector). After a `U2` that failed or was late those blocks are queued, and
  write and copy write each again from the image (at `iecBlockIndex()`) or the
  source, until the queue is empty: a repair can queue another. Not seen on
  hardware yet; the rule is unit-tested. That a cut inside the track number is
  refused is not verified on a real ROM.
- A short block or a missing status on a read is retried with both channels
  reopened, up to 3 times. **A read of 256 bytes must end in EOI**: 256 bytes
  without it means a byte was gained at the front and the block is shifted,
  so it is read again.
- A drive at an ID that a Meatloaf virtual device also answers is refused
  (`iec sleep <id>` or `iec scan` first, section 9): the virtual device could
  answer the status of a `U2` the real drive never took.
- `U0>M1` goes only to a drive detected as a 1571. A `.d71` asked of an unknown
  drive is read without it.
- **A wedged drive** (a line held low): once a 10 s wait for an idle bus
  expires, later transactions wait only 100 ms until the bus is idle again, so
  the retries end in seconds, not minutes. ESC is checked inside the retries.

### Where it runs

`iec dump`, `iec write` and `iec copy` run in their own task (`iec_host`, 8 KB,
measured peak 3,920 bytes; priority 18) on **core 1**, beside the IEC bus task, not in the console task on
core 0 with Wi-Fi and lwIP. The priority is above the bus task's 17 because
that task never blocks; it runs whenever the transfer sleeps. If the task cannot
be created the command runs on core 0 as before and says so. The output goes to
the serial console; a TCP console session does not get it (not checked).

The same 1541 JiffyDOS write of `castlewolf.d64` had 345 late bytes on core 0
and 1 on core 1.

### Measured (2026-12-14 to 2026-12-16)

Board lolin-d32-pro; every dump was compared byte for byte (MD5) with the source
image:

| Drive | Operation | Protocol | Time | Result |
|---|---|---|---|---|
| 1541 (JiffyDOS 5.0) | write `castlewolf.d64` | JiffyDOS, core 1 | 419 s | 1 late byte resent; dump identical (`429bb32d`) |
| 1541 | write `castlewolf.d64` | JiffyDOS, core 0 | 473 s | 345 late bytes resent; dump identical |
| 1541 | write `gngarcade.d64` | JiffyDOS, core 0 | 474 s | dump identical (`1003df3f`) |
| 1541 | dump | JiffyDOS | 280 s | |
| 1541 | write scratch disk | standard | 690 s | dump identical |
| 1571 (CBM DOS 3.0) | write `10_years_hvsc.d71` | standard | 1113-1114 s | dump identical (`77417e86`) |
| 1571 | dump D71 | standard | 894 s (core 1), 1096 s (core 0) | |
| 1571 | write `1570_test1.d71` to a single-sided disk | standard | 1113 s incl. format | dump identical (`c667455d`) |
| 1541 -> 1571 | `iec copy 8 9` | JiffyDOS / standard | 785 s (core 1), 798 s (core 0) | 1571 dump identical to the source |
| 1581 (JiffyDOS 6.0) | write `mars saga.d81` | JiffyDOS | 853 s | dump (534 s) identical (`648227fa`) |

- Drive switched off mid-dump (blocks 50 and 501): the dump fails, the partial
  file is removed, all lines are released 1.6 ms after the last CLOSE.
- ESC in the countdown: the capture shows only detection and the header read,
  no `U2`.
- Earlier, a dump of the user's own 1541 disk read 683 blocks three times with
  identical md5 (`5c918a05...`); `c1541 -validate` changes 3 bytes of it
  because the floppy itself is inconsistent (`ML.1.SPR` is one block, its
  directory entry says 2).
- Not hardware-tested: CMD HD/FD partitions, DNP, a 1571 in a disk-error
  case, a `U2` cut short.

### Progress over SRQ

While a dump, write or copy runs, the board sends how far it has got to the
computer on the SRQ line: `IEC_SRQ_PROGRESS` ($01), then the percentage
(0-100), each time the percentage changes. `iec send {text|0xXX}` sends any
bytes the same way (text PETSCII-encoded as `exec` does; type it lowercase).
`apps/srq/srqrecv.s` is a C64 receiver: it prints text, shows control bytes
as `$hh`, and puts the progress at the top right as `nnn%`.

The waveform (`lib/bus/iec/IECSrqTx.h`): a C64 sees SRQ only through CIA1's
FLAG input, which latches falling edges, so each bit is the time between two
falling edges - 200 us for a 0, 400 us for a 1 - after a start pulse, bit 0
first, 8 us pulses, then at least 1000 us released. Measured choices:

- **The unit is set by the receiver.** A C64 IRQ through the KERNAL's $0314
  vector costs ~160 cycles per edge, plus up to ~43 when a bad line delays
  it; FLAG holds one edge, so a second one during the handler is lost. At
  60 us units only 4 of 60 bytes arrived, all $FF.
- **`sendSRQByte()` blocks in the caller** (2-4 ms a byte). The disk
  commands call it from the `iec_host` task on core 1 between blocks, so
  no pulse falls inside a transaction: 0 of 2618 edges had ATN low in a
  1571 dump. The first version sent from its own task on core 0 whenever a
  byte was queued - every edge of a 1541 dump fell while the host held ATN,
  and a 1571 dump hung at block 35 with the drive holding DATA. Interrupts
  are off only around each pulse (`portDISABLE_INTERRUPTS()`, not
  `noInterrupts()`, whose `haveInterrupts` flag the bus task reads). On core
  0 Wi-Fi and lwIP preempted the sender between pulses, edges up to ~240 us
  late; an edge more than 25 us late is not sent, the byte is abandoned (the
  receiver drops the partial byte at the next start) and sent again.
- `writePinSRQ()` runs from flash: the first call after a quiet period was
  ~15 us late from the cache miss, so each pulse first releases the line
  (a no-op) to load it.

**A 1571 answers SRQ bytes.** SRQ clocks its CIA shift register (C128 fast
serial), so our pulses leave a byte in it; at the next ATN addressed to the
1571 it takes that as a fast host and, 50 us after ATN is released, sends
one fast-serial byte on SRQ (8 edges 7 us apart). Meatloaf's host ignores
it and the transfer is unaffected (the flag clears at the following ATN),
but a receiver sees stray edges. The receiver restarts its timer at every
edge in one-shot mode, so an edge after more than 65535 cycles is always a
start and the burst cannot spoil the next byte; with a free-running timer
it did (4 of 202 bytes). The 1581 shows no such burst problem in its runs
below: dumps and a write all passed with the progress intact.

Measured 2026-12-16 (lolin-d32-pro, drives 8 1541, 9 1571, 10 1581, C64
Ultimate running the receiver). 22 bytes sent while idle left all three
answering a scan.

| Operation | Sender | Result | Time | Progress on the C64 |
|---|---|---|---|---|
| `iec dump 8` (1541, JiffyDOS) | own task | PASS, md5 `429bb32d` as before | 286 s (280 s before) | 100 of 101 bytes |
| `iec write 8` | own task | PASS | 468 s (419 s before) | 101 of 101 |
| `iec copy 8 9` | own task | PASS, 0 source errors | 849 s (785 s before) | not read |
| `iec dump 9` (1571) | own task | FAIL at block 35, drive holding DATA | | |
| `iec dump 9` | blocking | PASS, md5 `429bb32d` | 467 s | wire 202 of 202; 4 lost to the burst |
| `iec dump 9` | blocking, one-shot receiver | PASS, md5 `429bb32d` | 469 s | `100%`, nothing stray |
| `iec dump 8` (1541) | blocking | PASS, md5 `429bb32d` | 280 s (280 s before) | `100%` |
| `iec write 8` | blocking | PASS | 419 s (419 s before) | `100%` |
| `iec dump 10` (1581, JiffyDOS) | blocking | PASS, md5 `648227fa` | 510 s (534 s before) | `100%` |
| `iec write 10` (that image back) | blocking | PASS | 843 s (853 s before) | `100%` |
| `iec dump 10` again | blocking | PASS, md5 `648227fa` (unchanged) | 510 s | `100%` |

With the blocking sender the operations take the same time as without
progress; the slower times of the first version came from it. Bytes are
advisory: the encoding has no checksum. `iec progress off` stops
dump/write/copy from sending.

The receiver must release the C64's serial outputs: after a reset the
KERNAL holds CLK low until its first serial operation, which makes every
host command fail as if a drive were wedged.

## 9. The virtual drive conflict

`devices.json` can attach a virtual 1541 at ID 8. The physical 1541 is also
ID 8 by default. Both answer the bus, and every host transaction contends:
`listener did not release DATA before the byte`, `detection answered no`, and
`iec jiffy` reading a status from the wrong device.

The fix used on 2026-12-14:

- After `disable 8` (console), `/.sys/devices.json` showed
  `devices.iec.8.enabled = 0`.
- A board reboot is needed to detach a virtual drive that is already attached.
- After the reboot, `iec dir 8` read the physical drive and the directory
  passed.

The board boot log names the conflict: `Attached drive device #8` alongside
`JiffyDOS protocol supported`. Check the log and `devices.json` before trusting
a failed transfer.

## 10. Console reference

| Command | Effect |
|---|---|
| `iec sleep` | disable the whole IEC bus (`IEC.end()`) |
| `iec sleep <id>` | disable that virtual device until reset/reboot |
| `iec wake` | enable the whole IEC bus (`IEC.begin()`) |
| `iec wake <id>` | enable that virtual device |
| `iec scan [start] [end]` | probe IDs and identify what answers |
| `iec dir [id]` | read the directory |
| `iec load [id] {file}` | load a file to PSRAM |
| `iec save [id] {file}` | save a local file |
| `iec dump <id> [p<n>] <file>` | dump the disk (or partition n) to an image |
| `iec write <id> [p<n>] <file>` | write an image to the disk (or partition n) |
| `iec copy <src> [p<n>] <dst> [p<n>]` | copy a disk between two drives |
| `iec jiffy [id]` | status read forced through Jiffy and channel 15 reset |
| `iec jiffy [id] t` | the same read with the receive trace on |
| `iec jiffy enable\|disable` | the host-wide Jiffy switch |
| `iec atn [ms]` | hold ATN and read the lines |
| `iec state [reset]` | host stage, line levels, timeouts, the code region |
| `iec region [count]` | copy the shared code region `count` times (default 10000) and check each copy |
| `iec send {text\|0xXX}` | send bytes to the computer as SRQ pulses (§8, "Progress over SRQ") |
| `iec progress [on\|off]` | whether dump/write/copy send their progress over SRQ |
| `iec reset` | pulse RESET when wired; on this board (input only) free a held bus |

`iec state` prints `stage[...]`, `bytes`, live ATN/CLK/DATA, `last[...]` and the
hand-over timing. Use it after a failure; it says which wait expired.

The timed code of standard serial, JiffyDOS, host mode and every fast loader shares one region of IRAM
(`lib/bus/iec/iec_region.h`) and is copied in when it is needed. `iec state` shows
what is loaded and how long the copies took: `region[...]`. `iec region` fails when
a copy is wrong or takes more than 500 us. It runs on core 1, where the bus task
copies, and stops with a message when there is no memory for its task. A host command waits up to 2 s for a
transfer with the computer to end, then fails with "the bus is busy".

The registered command help also names `exclusive [id]`, but this build's
parser has no handler for it.

## 11. Open items

### Known differences from the C64

1. **Status TALK detection.** The capture marks it; `readStatus()` does not.
   Changing it needs a drive test for the one-byte Jiffy status line and the
   CLOSE 15 side effect.
2. **Device-side detection on later ATN bytes.** The emulation answers only the
   primary address byte; the real 1541 runs the detection on every byte. This
   matters only if a real C64 host expects an answer on a secondary.

### Open items

4. **No device acknowledged ATN.** One 1571 write failed at block 29/12 with
   `no device pulled DATA low after ATN` while three drives were on the bus. It
   was not captured and has not come back.
5. **Why the 1571 side check met a busy drive** after boot is not captured; the
   check retries and warns either way (section 8).
6. **IRAM on lolin-d32-pro is tight**: `.iram0.text` + vectors are 129,615 of
   131,072 bytes (1,457 free), with the pin accessors inlined and libc's time
   functions in flash (`CONFIG_SPIRAM_CACHE_LIBTIME_IN_IRAM` off).
7. **`readJiffyBlock()`** is implemented and unused. Leave it until the console
   has a caller; do not delete it as part of another change.
