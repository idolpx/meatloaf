# Meatloaf in VICE: design

Status: waiting for approval. Items marked **[proposed]** are calls made while writing this, not
things Jaime asked for. Findings come from reading both repositories; nothing was built or measured.

## What and why

Jaime's request: "we need a way to use Meatloaf in VICE. When enabled it should function like it does
on real hardware down to the wire timing. `iec scan` should detect devices that VICE puts on the bus."

It is for two groups:

- **People working on Meatloaf**, who get repeatable bus tests without a board, and can pause and
  debug both sides together.
- **Ordinary VICE users**, who turn it on and use Meatloaf as their drives.

## Goals

1. A switch in VICE puts Meatloaf on the emulated serial bus. Off means VICE behaves exactly as now.
2. Meatloaf talks through ATN, CLK, DATA and RESET on VICE's clock, using its own bus and fast loader
   code, not a rewrite of it.
3. Meatloaf can drive the bus as a computer does. `iec scan` finds VICE's drives.
4. Meatloaf brings all its devices, on any number from 4 to 30 and many at once, as on a board (Jaime,
   2027-01-01: "Meatloaf can emulate many virtual devices. 4 through 30. Not just a single drive.").
5. Parallel mode can be switched on and off, for DolphinDOS, SpeedDOS and WiC64 transfers over the user port
   (Jaime, 2027-01-01: "Meatloaf can also have parallel mode enabled/disabled to support DolphinDOS, SpeedDOS,
   or WiC64 parallel transfers.").
6. Both of a board's consoles, serial and TCP, can be reached from the settings page, for users and for
   automated tests (Jaime, 2027-01-01).
7. An ordinary user needs no compiler, ESP32 tools or editing of files.
8. The same inputs give the same bus traffic, as long as no network is used.

## Not goals

- Delays caused by the ESP32 itself: flash stalls, interrupts, Wi-Fi load. A loader that works here
  still needs a board test.
- Wi-Fi setup, display, LEDs, buttons, Bluetooth, sound, firmware update, modem mode
  on a serial port.
- Devices that VICE itself answers by intercepting Kernal calls (VICE calls them "virtual devices"). They are not on the
  wires, so a scan cannot see them.

What would make this a failure: a second copy of Meatloaf's protocol code that drifts from the
firmware; slowing VICE for people who leave it off; or a pass here being reported as a hardware pass.

## Approaches

| | What | Trade-off |
|---|---|---|
| **A. Build Meatloaf for the PC and run it inside VICE (picked by Jaime, 2027-01-01)** | The firmware's bus, drive and disk image code runs on VICE's clock | Exact and repeatable; the ESP32's own services must be replaced |
| B. Firmware in Espressif's QEMU, linked to VICE | The flashed binary runs unchanged | QEMU's GPIO takes no outside signal today; QEMU does not model instruction time; expected to be slow |
| A real board on the PC | | Ruled out: VICE emulates in bursts, not in real time |

## Shape

```
 VICE (x64sc)                                 Meatloaf library (loaded when enabled)
 +---------------------------+   small C API  +--------------------------------------+
 | C64 CPU  <-> serial bus   | <------------> | PC pins and clock                    |
 | 1541/71/81 <-> serial bus |  run until T   | bus code, fast loaders, host mode    |
 | settings, console window  |  read/set line | drives, disk images, console         |
 +---------------------------+                | PC files and sockets                 |
                                              +--------------------------------------+
```

**Meatloaf is a shared library** (`.dll`, `.so`, `.dylib`) with only its C API visible, loaded with
VICE's existing `vice_dynlib_open()`. Linking it in directly does not work: `lib/vdrive` is a copy of
VICE's own disk code, so `vdrive_command_execute`, `lib_malloc` and others would exist twice. The API
has a version number; VICE refuses a library whose version differs and says so.

**Where things live**

- `idolpx/meatloaf`: the PC port and library build, in one new top-level folder `pc/` **[proposed]**.
  Files shared with the firmware change only where a seam is needed, and firmware behaviour must not
  change.
- `idolpx/vice-emu`: the bus change, the loader, settings and console window. VICE code stays C.
- Licences fit: VICE is GPL 2 or later, Meatloaf GPL 3, so the two together are distributed under GPL 3.

## Time

This is the core of the design.

- **Meatloaf has its own clock**, in nanoseconds, tied to VICE's cycle counter. Anything Meatloaf does
  to a line appears at that VICE cycle. Resolution on the wire is one C64 cycle, about 1 us.
- **VICE asks Meatloaf to run until time T** before every computer access to the serial bus and before
  VICE's drives are caught up to T. That includes the places outside `iecbus.c` that advance drives: the
  once-per-frame hook in `drive.c`, the C64's burst paths (`c64cia1.c`, `c64cia2.c`, `c64fastiec.c`) and
  the binary monitor. A repeating VICE alarm does the same when nothing touches the bus, so `iec scan`
  works while the C64 sits at READY.
- **When Meatloaf reads a line at time t, VICE's drives are first run up to t.** So Meatloaf never
  sees a stale line, and a drive never runs past a change that Meatloaf has yet to make. VICE's drives
  stop at the end of a 6502 instruction, so they can overshoot by a few cycles, as they do today for
  the C64. That is the accuracy limit of Meatloaf against a VICE drive.
- **Only waiting, and touching a pin, takes time.** `timer_wait_until()`, `micros()`, `delay()` and the
  cycle counter use the Meatloaf clock. Each pin access or clock read costs a small fixed amount, so
  that polling loops move forward. All other code takes no time. The fast loaders time their bits from
  absolute points, so their bit times come out as written.
- **The pin cost and the ATN response delay are two named constants**, set from figures measured on a
  board where they exist. Until then: 100 ns per access and 2 us from ATN falling to the handler
  **[proposed]**.
- **ATN interrupts** run the same handler as on a board, checked at every point where time moves, and
  held back while the code has interrupts disabled.

**Tasks.** All Meatloaf tasks (bus, console, background jobs) take turns on VICE's emulation thread,
each with its own stack, switched without the operating system. VICE and Meatloaf would otherwise hand
over through the operating system on every bus access, tens of thousands of times a second. It also
makes runs repeatable. FreeRTOS calls are replaced by a small version of the calls Meatloaf uses,
counting Meatloaf time. The bus task always goes first. An existing small switching library may be used
if it covers Windows, Linux and macOS on both Intel and ARM.

**Slow things**

- Files on the PC are read at once and take no emulated time.
- Network calls never block VICE. A task waiting for a socket or a name lookup gives up its turn and
  emulated time passes, so the C64 waits as it does on a board. Such runs are not repeatable.
- Warp mode works for local files. With network files, a program's own timeouts can run out early in
  warp; the docs say so.
- An idle bus must cost little. Meatloaf skips ahead to the next line change or timer instead of
  polling.

## The bus in VICE

- **Meatloaf is another party on the bus** that can pull ATN, CLK and DATA. Each line is low if anyone
  pulls it. Today `cpu_bus` is the only source of ATN.
- **Every place that computes the lines must include Meatloaf's pulls.** That is not only
  `iec_update_ports()`: the port code of each emulated drive computes them again (`via1d1541.c`,
  `cia1581d.c`, `via4000.c`, `cmdhd.c` in `src/drive/iec/`). Fold the pulls into the fields those files
  already read, so they need not change.
- **One function handles an ATN change**, whoever caused it. It signals each emulated drive's chip (the
  code repeated in `iecbus_cpu_write_conf1` to `conf3` today) and recomputes the drives' automatic ATN
  answer, which also depends on ATN.
- **"IEC devices" in VICE** (`serial-iec-device.c`) are run up to the same moment and see the same ATN,
  so a scan finds them too.
- **A scan right after power-on is refused, as on real hardware.** The C64 holds CLK low from reset until
  its first serial access, and Meatloaf answers `the bus is not idle (CLK is held low)`. After any disk
  command, such as `LOAD"$",8`, the scan works. This is kept, and the user help says so **[proposed]**.
- **With Meatloaf on, VICE uses the general bus path**, a variant of `conf3`. With it off, the function
  pointers are the ones used today, so there is no cost.
- **RESET:** resetting the machine gives Meatloaf a RESET pulse. Meatloaf pulling RESET resets VICE's
  drives and the machine, as the shared line does on a C64.
- **SRQ** is held high in the first version.

**Meatloaf's devices.** The library attaches what the firmware attaches, with the same code
(`iecFuji::setup()`): today printer 4, drives 8-15, network device 16, clock 29 and the Meatloaf device 30.
Numbers the firmware gains later (5-7, 17-28) appear in VICE without a VICE change, because Meatloaf is one
party on the wires however many devices it answers for. VICE must not assume a list or a limit.

**Each number belongs to one side.** Two devices on one number is a conflict on real hardware. Here, a number
that VICE already uses (drive, IEC device, virtual device or printer) is kept off in Meatloaf and the
settings page shows it as VICE's **[proposed]**. Every other number is Meatloaf's to use. Meatloaf's saved
settings are not changed by this, and its device comes back when VICE's is removed. The page can hand any
number over to Meatloaf, which turns VICE's device on it off.

**On first use** the settings are the board's: 4, 8, 16 and 30 on. VICE has its own drive 8 by default, so the
files shipped for VICE also turn on 9 **[proposed]**. Otherwise a new user would have no Meatloaf drive.

**Virtual devices on other numbers can stay on.** VICE checks the number on each Kernal call
(`device_uses_serial_traps()`), and passes the rest to the real bus.

## The parallel cable

- **On or off, off at first [proposed].** The switch is Meatloaf's `userport` setting in `devices.json`
  (`enabled`, `mode: parallel`). No code reads it today: on a board the cable is a build option
  (`ENABLE_PARALLEL`). The library reads it, and switching takes effect without restarting VICE. Off means
  Meatloaf behaves as a board without the cable: it does not accept the DolphinDOS and SpeedDOS loaders. The per-drive
  loader switches (`E?+/-`) keep working as they do on a board.
- **The wires** are those of a board's cable: PB0-PB7, PC2 (C64 to Meatloaf), FLAG2 (Meatloaf to C64) and PA2
  (direction, used by WiC64).
- **In VICE, Meatloaf joins the existing "parallel drive cable"** (`c64parallel.c`) as one more party.
  A data line is low if the C64, a VICE drive with a cable, or Meatloaf pulls it. That device has no PA2
  today, so PA2 is added.
- **Time works as on the serial bus.** Meatloaf runs up to the current moment before the C64 reads or writes
  the port, before a PC2 pulse, and before the C64 reads the FLAG2 interrupt. VICE's drives on the cable run
  up to the moment Meatloaf reads it. A PC2 pulse is kept until Meatloaf's code asks for it, as the board's
  pulse counter does.
- **One cable serves all Meatloaf devices.** The device being addressed uses it, as on a board.
- **VICE's user port holds one device.** If something else is plugged in, such as a joystick adapter or VICE's own WiC64,
  the page names it and asks before replacing it.
  Meatloaf's switch plugs the cable in. VICE warns when the cable is plugged in and none of its drives uses it
  (`userport.c`); with Meatloaf on the cable that warning must not appear.
- **DolphinDOS and SpeedDOS** run Meatloaf's existing code (`dolphindos.cpp`, `speeddos.cpp`, `parallel.cpp`).
  The C64 needs the matching ROM, which the user supplies.
- **WiC64:** Meatloaf has the pins and a class outline (`wic64.h`), but no working WiC64 code yet, so there is
  nothing to run in VICE today. This design carries all the wires it needs. Writing the WiC64 protocol is a
  Meatloaf feature for boards and VICE alike, with its own design **[proposed]**. Once it exists, it works
  here from stage 3, because it needs the network.

## What the user sees

Settings > Peripheral devices > Meatloaf **[proposed]**:

```
 [x] Enable Meatloaf
 SD card folder   [ ~/Meatloaf/sd          ] [Browse]

 [ ] Parallel cable on the user port (DolphinDOS, SpeedDOS)

 Nr   Device            Used by
  4   Printer           [x] Meatloaf
  8   Drive             [ ] Meatloaf   VICE: 1541
  9   Drive             [x] Meatloaf
 10   Drive             [ ] Meatloaf
 ...
 16   Network           [x] Meatloaf
 29   Clock             [ ] Meatloaf
 30   Meatloaf          [x] Meatloaf
 Serial console   [ Open window ]   [ ] Save to file [ ~/Meatloaf/console.log ] [Browse]
 TCP console      [ ] On   Port [ 2323 ]   127.0.0.1:2323   [Copy address]
```

- The SD folder appears as `/sd`. Meatloaf's internal flash (`/`) is a folder in VICE's user data
  directory, filled on first use from the files that ship with Meatloaf. Meatloaf's settings are saved
  as they are on a board. Paths cannot leave these two folders, and names ignore case as on a card.
- The settings also exist as VICE resources and command line options, for scripts, the consoles included.
- If the library is missing, the switch stays off and VICE says why.
- **Snapshots do not contain Meatloaf.** Loading one, or rewinding, releases Meatloaf's lines and resets
  it. The docs say so.
- A crash in Meatloaf takes VICE down with it; this is accepted.

## The consoles

Both are Meatloaf's own consoles, with a board's commands, `iec scan` included. Both can be open at once, and
commands then run one at a time, as on a board.

- **Serial console:** what the USB port shows on a board: the prompt, the boot messages and the debug log.
  "Open window" opens it in a terminal window in the GTK3 version. Text from before it was opened is kept and
  shown (the last 64 KB **[proposed]**). Closing the window does not stop Meatloaf. There is no baud rate, so
  `baud` answers that, as it does on boards with native USB.
- **Save to file** writes the serial console's output to a file as it happens, with or without the window.
- **TCP console:** what port 23 gives on a board, for any telnet or terminal program. Off at first, on this
  computer only (127.0.0.1), port 2323 **[proposed]**, because port 23 often needs administrator rights.
  There is no password, so the page does not offer other addresses. If the port is taken, the page says so.
  It works in every version of VICE, SDL and headless included.
- **They run on VICE's clock.** While VICE is paused or stopped in its monitor, a command waits until it
  continues. The page and the help say so.

**For automated tests,** a script starts VICE with command line options that turn Meatloaf on, set its
folders, the TCP port and the log file, and connects to the port. Port 0 picks a free one, so several VICEs can run side
by side; the port in use is written to VICE's log. The port opens once Meatloaf is ready for commands, so connecting is the
"ready" signal. VICE's own binary monitor controls the C64 side at the same time.

## What Meatloaf includes

Files shared with the firmware are compiled for the PC as they are. What they call is replaced:

| On the board | In VICE |
|---|---|
| Pins, cycle counter, timers, ATN interrupt | VICE bus and clock (`IECBusHandlerInternal.h` already separates these by platform) |
| FreeRTOS tasks, locks, queues | Turn-taking version above |
| SD card, flash | Two PC folders |
| PSRAM allocation | Ordinary memory |
| Saved settings in NVS | A file in the flash folder |
| Sockets, TLS, HTTP client | PC sockets and libraries (stage 3) |
| `IRAM_ATTR`, shared IRAM region | Nothing; all protocols are simply present |

All fast loaders, the parallel ones included, and all disk image formats are built in, since there is no
space limit. Some of this code already builds for the PC in the native tests.

## Stages

Each stage is usable and gets its own plan and pull requests.

1. **Bus and scan.** VICE's bus change, the clock and tasks, the library, both consoles without the
   settings page (TCP port and log file, set on the command line). Minimal devices on several numbers at once. Done when `iec scan` finds VICE's drives and the C64
   finds every Meatloaf device that is on.
2. **Local files.** All devices except the network device: printer, drives, clock and 30. Disk
   images, fast loaders, the parallel cable with DolphinDOS and SpeedDOS, the settings page with the serial
   console window, and Windows, Linux and macOS downloads. This is the first release for ordinary users.
3. **Network.** HTTP and HTTPS first, then the other file servers, using the PC's own connection, and
   Meatloaf's network device (16).
4. **Other machines.** VIC-20 (own bus code), Plus/4, C128 in its native mode, and the C128's Fast
   Serial, which VICE passes as whole bytes rather than pulses on SRQ.

Stages 1-3 cover x64sc first, then x64. The order of 2 to 4 is **[proposed]**. Meatloaf's own web pages
and WebDAV are left out, because the SD card is already a folder on the PC **[proposed]**.

**Downloads** come from `idolpx/vice-emu`'s builds, with the library included. Its release workflow
has no macOS job today, only the snapshot workflow does, so one is added.
Offering the change to the VICE team comes later, if at all **[proposed]**.

## How we know it works

Automatic tests, run with headless VICE:

- Meatloaf off: VICE's bus results are identical before and after the change.
- `iec scan` finds a 1541, 1571, 1581 and an IEC device on different numbers, and does not list an
  unused number. It works with the C64 idle at READY after one serial access, and right after power-on it
  gives the "bus is not idle" answer a board gives.
- Meatloaf devices on 4, 9-15, 29 and 30 all answer at once, next to a VICE drive 8.
- The C64 loads, saves and lists from Meatloaf with the standard Kernal, comparing every byte.
- Parallel cable: a small C64 test program exchanges bytes with Meatloaf both ways, and sees each handshake, without any ROM.
  Off, the user port behaves as if nothing of Meatloaf's is there.
- The automatic tests use the TCP console themselves. Two VICEs at once get different ports, and a second
  program cannot reach the port from another computer.
- `iec dump` of an emulated 1541 equals its disk image.
- Two identical runs give identical line changes at identical cycles. VICE gets a log of line changes
  for this.
- **Wire timing:** logs from VICE are compared with logic analyzer captures of a board for a standard
  transfer and a JiffyDOS transfer. Sent bit edges must lie within 2 us of the board's. This needs
  captures from a board. Until then, edges are checked against the times in the source.

By hand: one real program for each fast loader for which one is at hand. JiffyDOS, DolphinDOS and
SpeedDOS need the user's own ROMs, so their tests do not run on GitHub.

Speed target **[proposed]**: on a current PC, VICE still runs at full speed during a JiffyDOS load, and
an idle Meatloaf adds under 5% of one core. Stage 1 measures this before stage 2 starts.

Board builds must still compile after every change to shared files.

## Risks, hardest first

1. **Running drives from inside a Meatloaf line read.** VICE's drives have only been
   advanced from the computer's side. Advancing them from Meatloaf must not re-enter drive code. Stage 1 proves this first.
2. **Code that waits without touching a pin or the clock** would hang VICE. A watchdog stops Meatloaf
   and reports the task if it runs for 2 seconds of real time without moving its clock.
3. **The amount of ESP32 code under the drive layer.** Stage 2 is the largest stage for this reason.
4. **Open pull requests 240, 245-248** change the bus code. Work starts from `main` and takes those in
   as they merge.

## Left to the builder

File layout inside `pc/`, the API's exact functions, the task switching library, the PC build system
for the library, how the alarm interval is chosen, log format, and the wording of messages.
