# Meatloaf as IEC bus master: enumerate, auto-configure, control

## Intent

Meatloaf can talk to the other devices on the IEC bus the way a C64 does: find them, read what
they are, avoid address clashes with the devices Meatloaf emulates, and then send them commands,
read their directory, and write files or single sectors. All of it from `IECHost`.

## Goals

- `iec scan` tells the truth: which IDs answered, and what kind of device each one is.
- A clash between a physical device and a Meatloaf virtual device is resolved automatically, and
  the fix survives a reboot and a bus RESET.
- One command set drives a device, whether it is emulated by Meatloaf or real on the wire.
  `use` chooses which, `exec`/`open`/`read`/`write`/`close`/`channels` drive it.
- A bus transaction never blocks for more than a fixed deadline, and never starts on a busy bus.

## Non-goals

- Automatic scan at boot or on the C64's RESET (chosen: on demand only).
- Fast-loader negotiation. `IECHost` has JiffyDOS send and receive already; wiring the probe into
  `probeDevice()` is a later milestone, not this one.
- Parallel-cable protocols (SpeedDOS, DolphinDOS). No parallel wiring on most boards.
- Moving Meatloaf to a free ID. A clash disables the virtual device; it never relocates it.
- Making a physical device change its own number. Only CMD HD/FD and sd2iec can do that, and the
  user can already do it from the C64.

## Anti-goals

- A scan that can be mistaken for a working one. Today `iec scan` prints an empty status column
  for every device it finds, so "found" is the only real information it gives.
- A conflict fix that a reboot undoes. `restoreActiveFromConfig()` reads `enabled` back from
  `devices.json` on the bus RESET path, so a disable that is not saved is lost.
- A bus transaction that starts while the C64 is talking, or that holds the bus for seconds.
- A second, competing way to drive a device. `exec` must mean the same thing for a real drive as
  for an emulated one.

## Constraints

- ESP32 and ESP32-S3. `IECHost` is already compiled on every board with `BUILD_IEC`; nothing here
  is `RAMFUNC` or IRAM-size critical.
- ESP-IDF builds with `-fno-exceptions`. Parse numbers with `strtol` and check `*end`.
- Config writes use `json_int()`/`json_str()`/`json_object_at()`, never `value()`
  (AGENTS.md: a stale `devices.json` plus `value()` is an `abort()`).
- Console commands run on the 16 KB `console_exec` task. Host-mode bus work runs there, not on
  `bus_iec` (priority 17, core 1).
- `IECBusHandler::task()` returns at once while `m_hostMode` is set, so a host-mode transaction
  silences every virtual device for its duration. Transactions must be short.

## Where we are

`IECHost` (`lib/bus/iec/IECHost.h`, `.cpp`) already has: host mode, ATN ownership with an idle
check, standard send and receive, JiffyDOS send and receive, `probeDevice()`, `scanBus()`,
`initDevice()`, `sendCommand()` on channel 15, `readStatus()`, `openForRead()`/`openForWrite()`,
`readData()`/`writeData()`, `closeChannel()` and `resetBus()`.

`iec scan` (`lib/console/Commands/IECCommands.cpp`) already calls `scanBus()` and disables a
clashing virtual device. Four problems:

1. It does not save. The next bus RESET re-enables the device from `devices.json`.
2. `IECDeviceInfo::status` is never filled: `probeDevice()` memset's the entry and only sets
   `present`, so the scan prints a blank line per device.
3. It does not know what answered. A 1541, a printer and an Ultimate II all look the same.
4. `IEC_HOST_PROT_NONE` is what `probeDevice()` leaves behind, so every transaction is standard IEC.

`use`/`exec`/`open`/`read`/`write`/`close` drive Meatloaf's own virtual drives through the
internal device API (`iecDrive::consoleExecDos()` and friends), not over the wire. There is no
path from the console to a real device.

## Approaches considered

- **A. Grow `IECHost` and route the existing console commands at it (chosen).** One command set,
  two backends behind a small interface in the console layer. The C64-side DOS is untouched.
  - No new vocabulary for the user.
  - Costs one interface with two implementations.
- **B. New `bus-*` commands beside the existing ones.** Nothing existing changes, but the user
  must learn a second set, and `exec` would mean two different things depending on a prefix.
  Rejected.
- **C. Emulate the far side: read a real drive's directory through Meatloaf's own MStream layer.**
  Attractive, because `ls`/`cat`/`cp` would then work on a real drive for free. But it means a
  new filesystem whose block source is the wire, and every read is a 300-byte round trip with no
  caching. Too much for the first step; a possible later layer on top of milestone 4.

## How it works

### Identification

`IECHost::identify(devnr)` opens channel 15, sends `UI`, and reads the status line. A CBM drive
answers `73,CBM DOS V2.6 1541,00,00`; a CMD unit names itself; sd2iec answers with its own
version string. The raw string goes into `IECDeviceInfo::status`, the numeric part into
`statusCode`, and a coarse `kind` is derived.

**A printer never gets the command.** A CBM printer prints whatever arrives on its data channel,
so a probe written into one would appear on paper. Only addresses in the disk range (8 and up) are
sent `UI`; anything below is reported as a printer and left alone. The cost is that a drive on a
printer address is not identified, which is noted in the code:

```cpp
enum IECDeviceKind : uint8_t {
    IEC_KIND_UNKNOWN = 0,
    IEC_KIND_DRIVE,     // answered UI with a DOS name
    IEC_KIND_PRINTER,   // answered, but sent no DOS name
};
```

`scanBus()` calls `identify()` for every ID that `probeDevice()` found. Any error leaves the entry
present with `kind = IEC_KIND_UNKNOWN` and an empty status; the scan still reports it, because a
device that answers LISTEN is a conflict whether or not it will talk.

### Conflict resolution

Physical wins. For each present ID, the scan looks for a virtual device at the same number and
calls `setActive(false)`. It then writes `devices.iec.<id>.enabled = 0` and calls
`mlConfig.save()` once, at the end of the scan, not per device.

The write goes through `json_object_at()` on `mlConfig.data()`, not through
`iecDrive::persistConfig()`, because a clash can be with a printer, a network device or the
Meatloaf drive itself, and `persistConfig()` exists only on `iecDrive`.

Nothing re-enables automatically. When the physical device is unplugged, the user runs
`enable <id>`. This is deliberate: a scan that also switches things back on cannot tell a
device the user turned off from one it turned off itself.

### Bus safety

Two rules, both in `IECHost`:

- **Start only on an idle bus.** `hBeginATN()` already refuses when ATN or CLK is low. `scanBus()`
  also checks the lines before every probe and stops with `bus busy` if they are low — but only
  after at least one device has answered. The lines are open-collector and `IECBusHandler` leaves
  them high-Z, so on a bus with nothing on it and no pull-up they can read low by themselves, and
  aborting on that would break every scan of a C64-less bus. One answered device proves the
  pull-ups work, so from then on a low line really is another master.
- **Per-transaction deadline.** `setTimeout(ms)`, default 2000, stored in `m_deadlineMs`. Every
  byte loop (`hSendByte`, `hRecvByte`, `readStatus`, `readData`, `writeData`) checks
  `millis() - m_started > m_deadlineMs` and fails out. The per-wait timeouts stay as they are;
  they bound one handshake, not one command.

### One command set, two backends

The console keeps a single "selected device" (`s_use_device`) and, behind it, one of two
implementations:

```cpp
class ConsoleDeviceTarget {
public:
    virtual bool   exec(const std::string& command, std::string& status) = 0;
    virtual bool   open(uint8_t channel, const std::string& name) = 0;
    virtual size_t read(uint8_t channel, uint8_t* buf, size_t len, bool& eoi) = 0;
    virtual bool   write(uint8_t channel, const uint8_t* buf, size_t len, bool eoi) = 0;
    virtual bool   close(uint8_t channel) = 0;
    virtual const char* describe() const = 0;   // "#8 (virtual drive)" / "#9 (physical, 1541)"
};
```

- `VirtualDeviceTarget` wraps the existing `iecDrive*` calls. It is the current code moved, not
  rewritten.
- `PhysicalDeviceTarget` wraps `IECHost`. `exec` is `sendCommand()` plus `readStatus()`; `open` is
  `openForRead()`/`openForWrite()` by channel; `read`/`write` are `readData()`/`writeData()`;
  `close` is `closeChannel()`.

`use <id>` picks the target: an **active** virtual device at that ID wins, otherwise a physical
device that the last scan found. After a clash has been resolved the virtual device is inactive,
so `use 8` reaches the real drive with no extra syntax. `use` prints which one it picked.

### Directory listing and sectors

Later milestones, sketched here so milestone 1 does not paint them into a corner:

- **Directory (milestone 3).** `openForRead(devnr, 0, "$")` then `readData()` to EOI, then parse
  the CBM directory: link pointers, file type byte, `,<type><closed/locked>` suffix, `"NAME"`,
  ID, and the block count in ASCII. A 1541 `$` listing has no size in bytes, only blocks, so the
  parsed records carry blocks and the 1541 sector count.
- **Sectors (milestone 4).** `U1:<channel> 0 <track> <sector>` reads a block into the drive's
  buffer, then `M-R` reads the buffer and a following `M-W` rewrites the link bytes, because
  `U1` strips them. `U2:<channel> 0 <track> <sector>` writes back. Both the buffer address and the
  link-byte handling differ per drive model, so this needs the identification from milestone 1 to
  choose the right constants. Without it, sector access is 1541-only guesswork.

## Milestones

1. **Scan, identify, persist.** `identify()`, `IECDeviceInfo::kind`, filled `status`, scan-side
   save of the conflict fix, `busy` handling, deadline. — verify: builds; on hardware `iec scan`
   with a real drive on 8 prints its DOS string, disables virtual 8, and `iec` still shows it
   disabled after a power cycle.
2. **Physical target.** `ConsoleDeviceTarget` plus `PhysicalDeviceTarget`; `use` routing;
   `exec`/`open`/`read`/`write`/`close`/`channels` over the wire. — verify: `use 9`,
   `open 0 $`, `read 0` prints a real drive's directory, `exec i9:` returns `73,CBM DOS...`.
3. **Directory parse.** — verify: a listing of a known disk matches a recorded expectation.
4. **Sector read/write.** — verify: read 18/0, flip a byte, write it back, read again.
5. **Protocol negotiation.** JiffyDOS probe in `probeDevice()`; `IEC_HOST_PROT_JIFFY` on the
   found devices. — verify: a JiffyDOS drive reads faster than a stock one.

## Verification for milestone 1

- Build: `./build.sh -e lolin-d32-pro -cb` (or the board on the bench).
- Unit-testable without hardware: the `UI` status parser (`73,CBM DOS V2.6 1541,00,00` →
  code 73, kind drive; `73,` → kind printer; garbage → unknown). It belongs next to the existing
  native tests, not in the device tree.
- On hardware: a 1541 on 8 while `devices.json` has 8 enabled. Scan, then `iec`, then power
  cycle, then `iec` again. The second `iec` must still show 8 inactive.
- On hardware with nothing attached: `iec scan` must report no devices and change nothing.

## Open questions

- **Where does "on demand" live?** Milestone 1 exposes it as `iec scan` from the console only. A
  C64-side command (via `dos_host`) would need a new DOS command, which is a bigger change to
  `meatloaf_dos.cpp`. Recommending console only until milestone 2 shows what the physical path
  feels like.
- **Scan range.** `iec scan` defaults to `BUS_DEVICEID_PRINTER`..`BUS_DEVICEID_SYSTEM`. 27 IDs
  times 1-2 ms is short but not free on a shared bus. If that proves too long, the default
  becomes 4-15, the range a stock C64 ever uses.
- **A physical device that answers LISTEN but not TALK.** Printers do this. `identify()` must not
  turn that into "not present"; the `kind` stays `UNKNOWN` and the conflict fix still applies.
