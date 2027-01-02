# Meatloaf in VICE: design

Status: approved by Jaime, 2027-01-01. Items marked **[proposed]** are calls made while writing this, not
things Jaime asked for. Findings come from reading both repositories.

Stage 1 is built (2027-01-01). Where it showed something the design did not have, the text says "Stage 1:".
Everything else is still a plan. How to build and use it is in `vice/src/meatloaf/README.md` of `idolpx/vice-emu`.

## What and why

Jaime's request: "we need a way to use Meatloaf in VICE. When enabled it should function like it does
on real hardware down to the wire timing. `iec scan` should detect devices that VICE puts on the bus."

It is for two groups:

- **People working on Meatloaf**, who get repeatable bus tests without a board, and can pause and
  debug both sides together.
- **Ordinary VICE users**, who turn it on and use Meatloaf as their drives.

## Goals

1. A switch in VICE puts Meatloaf on the emulated serial bus. Off means VICE behaves exactly as now.
2. Meatloaf talks through ATN, CLK, DATA, SRQ and RESET on VICE's clock, using its own bus and fast loader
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
9. Meatloaf speaks the WiC64 protocol, in the firmware on boards as well as in VICE, and a board can be built
   without it (Jaime, 2027-01-01: "Include the WiC64 protocol in design and it should be merged into Meatloaf
   firmware as well for use there with a DISABLE_WIC64 guard in platformio.ini").
10. Meatloaf's web server and WebDAV work in VICE too, and the settings page has a button that opens them in the
   browser (Jaime, 2027-01-01).
11. With the user port in serial mode, a C64 terminal program reaches Meatloaf's console as it would a modem, and
   `AT` starts modem mode (Jaime, 2027-01-01).

## Not goals

- Delays caused by the ESP32 itself: flash stalls, interrupts, Wi-Fi load. A loader that works here
  still needs a board test.
- Wi-Fi setup, display, LEDs, buttons, Bluetooth, sound, firmware update.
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

- `idolpx/vice-emu`: everything that exists only for VICE. The PC port and library build are in
  `vice/src/meatloaf/` (Jaime, 2027-01-01: the folder is named "meatloaf", inside VICE). The bus change, the
  loader, settings and console window are in VICE's own files beside it. VICE code stays C.
- `idolpx/meatloaf`: the code shared with the firmware. Its files change only where a seam is needed, and firmware
  behaviour must not change.
- **VICE itself is the newest from its SVN** (Jaime, 2027-01-01). The work starts from trunk r46552, the 3.11 release
  of 2026-12-23, and is compared with SVN again, and brought up to date, before each stage.
- **VICE builds from Meatloaf's own source, not a copy.** `vice/src/meatloaf/firmware` is a git submodule that points at
  one fixed Meatloaf commit **[proposed]**. A newer Meatloaf reaches VICE when that commit is moved. Source
  archives of VICE include it. Without it, VICE still builds, with no Meatloaf library.
- Licences fit: VICE is GPL 2 or later, Meatloaf GPL 3, so the two together are distributed under GPL 3.

## Time

This is the core of the design.

- **Meatloaf has its own clock**, in nanoseconds, tied to VICE's cycle counter. Anything Meatloaf does
  to a line appears at that VICE cycle. Resolution on the wire is one C64 cycle, about 1 us.
- **VICE asks Meatloaf to run until time T** before every computer access to the serial bus and before
  VICE's drives are caught up to T. Since 3.11 the bus code, the C64's burst paths and the binary monitor all do
  that through two functions in `drive.c`, `drive_catch_up_hook()` and `drive_catch_up_one_hook()`, so the call goes
  there. Three other places also move drives and need it: the once-per-frame hook, the hook after every
  computer instruction that moves drives set to "no idle", and saving a snapshot. A repeating VICE alarm does the same when nothing touches the bus, so `iec scan`
  works while the C64 sits at READY.
- **When Meatloaf reads a line at time t, VICE's drives are first run up to t.** So Meatloaf never
  sees a stale line, and a drive never runs past a change that Meatloaf has yet to make. Several drives are
  run forward together, one C64 cycle at a time, which 3.11 already does. VICE's drives
  stop at the end of a 6502 instruction, so they can overshoot by a few cycles, as they do today for
  the C64. That is the accuracy limit of Meatloaf against a VICE drive.
- **Stage 1: the library is called only when it has something to do.** It names the next time it must run. VICE runs
  its drives after every C64 instruction, and a call each time was most of the cost of an idle Meatloaf.
- **Stage 1: switching between PAL and NTSC restarts Meatloaf** with the new number of cycles per second, because its
  nanoseconds are counted from them.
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

- **Meatloaf is another party on the bus** that can read and pull all five lines: ATN, CLK, DATA, SRQ
  and RESET. Each line is low if anyone pulls it. Today `cpu_bus` is the only source of ATN.
- **Every place that computes the lines must include Meatloaf's pulls.** That is not only
  `iec_update_ports()`: the port code of each emulated drive computes them again (`via1d1541.c`,
  `cia1581d.c`, `via4000.c`, `cmdhd.c` in `src/drive/iec/`). Fold the pulls into the fields those files
  already read, so they need not change.
- **One function handles an ATN change**, whoever caused it. It signals each emulated drive's chip (the
  code repeated in `iecbus_cpu_write_conf1` to `conf3` today) and recomputes the drives' automatic ATN
  answer, which also depends on ATN.
- **"IEC devices" in VICE** (`serial-iec-device.c`) are run up to the same moment and see the same ATN,
  so a scan finds them too. Stage 1: they go one step each time they are run, so Meatloaf runs them only while it is
  the one that talks to them. Run more often than the C64 looks, they lose bits of the C64's `LOAD`.
- **A scan right after power-on is refused, as on real hardware.** The C64 holds CLK low from reset until
  its first serial access, and Meatloaf answers `the bus is not idle (CLK is held low)`. After any disk
  command, such as `LOAD"$",8`, the scan works. This is kept, and the user help says so **[proposed]**.
  Stage 1: a refused scan keeps the devices found before. A scan also waits up to 10 seconds for the end of a
  transfer between the C64 and another device, and is then refused. Both apply to boards too. Lines that do not move for
  2 seconds count as no transfer. The scan is then refused if ATN, CLK or DATA is still low. A C64 that starts to
  use the bus while a scan runs can still end the scan early, and its own transfer can fail. A device without a
  status line counts only if it answers twice, so that the C64 is not taken for a device.
  One that answered only once is shown, and nothing is changed for its number.
- **With Meatloaf on, VICE uses the general bus path**, a variant of `conf3`. With it off, the function
  pointers are the ones used today, so there is no cost.
- **RESET:** resetting the machine gives Meatloaf a RESET pulse. Meatloaf pulling RESET resets VICE's
  drives and the machine, as the shared line does on a C64.
- **SRQ** is a new line in VICE, which has none on the C64 today. It is there from stage 1:
  - On a C64, each time SRQ goes low, CIA 1's FLAG input gets it, the input the datasette also uses. A C64
    can neither pull SRQ nor read its level, as on the real machine. So Meatloaf's SRQ interrupt (`sendSRQ()`) and the
    bytes it sends as SRQ pulses (`sendSRQByte()`, for example the progress of `iec dump`) reach a C64 program.
  - Fast Serial uses SRQ as the clock and DATA for the bits. VICE passes those bytes whole between computer and
    drive, without pulses (`iec_fast_drive_write()`, `c128fastiec_fast_cpu_write()`). Meatloaf needs the pulses, so
    VICE's side translates **[proposed]**. Pulses from Meatloaf go to the 1571's and 1581's CIA, which already
    accepts single edges (`ciacore_set_cnt()`, `ciacore_set_sp()`); the CMD drives get the whole byte after eight
    pulses. A byte from a VICE drive is played to Meatloaf as eight pulses on SRQ with its bits on DATA.
  - The pulses made from a VICE drive's byte follow the speed the drive has set, but are not its exact edges,
    because VICE does not emulate those. This is the one place where the wire timing is not the drive's own.

**Meatloaf's devices.** The library attaches what the firmware attaches, with the same code
(`iecFuji::setup()`): today printer 4, drives 8-15, network device 16, clock 29 and the Meatloaf device 30.
Numbers the firmware gains later (5-7, 17-28) appear in VICE without a VICE change, because Meatloaf is one
party on the wires however many devices it answers for. VICE must not assume a list or a limit.

**Each number belongs to one side.** Two devices on one number is a conflict on real hardware. Here, a number
that VICE already uses (drive, IEC device, virtual device or printer) is kept off in Meatloaf and the
settings page shows it as VICE's **[proposed]**. Every other number is Meatloaf's to use. Meatloaf's saved
settings are not changed by this, and its device comes back when VICE's is removed. The page can hand any
number over to Meatloaf, which turns VICE's device on it off. Stage 1: VICE takes a number, or gives it back, in
several places, so the bridge compares the numbers in use each time before it runs the library.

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
- **WiC64** uses the same cable and is described next.
- **The user port can be in serial mode instead,** see "The user port as a modem". It is serial or parallel, never both.

## WiC64

WiC64 is a Wi-Fi adapter for the user port. C64 programs send it commands such as "fetch this web address" and
read the answer. Meatloaf has the pins and an unused class outline for it (`wic64.h`), but no working code.

**One implementation, in Meatloaf's firmware.** VICE runs that code like the rest. It is new Meatloaf code that
replaces the outline. The reference for its behaviour is the WiC64 team's own firmware
(`WiC64-Team/wic64-firmware`, BSD 2-clause, which fits GPL 3). That firmware cannot be taken over whole: it is built
on ESP-IDF 4.4 and Arduino, Meatloaf on ESP-IDF 5.5. Ported parts name their origin and licence. VICE's own
WiC64 (`userport_wic64.c`), which follows firmware 2.1.0, is a second reference.

**In which builds**

- It is built in wherever the cable includes PA2 (`PIN_PARALLEL_PA2`). Today that is `bcd-s3-meatloaf`, the
  `wic64` board, and `lolin-d32-pro` when built with `ENABLE_PARALLEL`. Other boards lack that wire and get no
  WiC64 code.
- **`-D DISABLE_WIC64` leaves it out**, like the other `DISABLE_` options: whole files, marked `MEATLOAF-GATE`. It
  is listed, commented out, in `platformio.ini.sample`, because `platformio.ini` itself is not in the repository.
  A board where it does not fit sets it in its own section. The entry states the measured size.
- It does not depend on DolphinDOS or SpeedDOS being built in. The shared cable code is built if any of the
  three is.

**Switching it on.** It is a setting of its own beside the cable's, `wic64` under `userport` in `devices.json`, off at
first **[proposed]**. It takes effect at once, on a board and in VICE.

**On the wires**

- PA2 high means the C64 sends, low means it receives. Each port access by the C64 pulses PC2, and Meatloaf
  answers each byte with a FLAG2 pulse. Every byte waits for the other side, so there are no bit times to hit.
- A command starts with `W` (older programs), `R` or `E` (longer data), then command, length and data. Meatloaf
  runs it once the last byte is in, and pulses FLAG2 when PA2 is low and the answer is ready.
- If the C64 stops half way, the command is dropped after the transfer timeout, which a program can change.

**Sharing with disk drives**

- **The serial bus comes first.** The bus task moves WiC64 bytes only between serial transfers. Web and TCP work
  runs in a background task, so a slow server never makes a drive answer late.
- **DolphinDOS and SpeedDOS use the same data lines.** While a drive has the cable, WiC64 ignores it and drops a
  half-received command. Afterwards WiC64 listens again **[proposed]**.

**Commands:** all current ones of firmware 2.1.0.

| Group | In Meatloaf |
|---|---|
| Web: GET, encoded GET, POST | Meatloaf's own HTTP and HTTPS client |
| TCP: open, available, read, write, close | One connection at a time, as WiC64 |
| Default server, time zone, local time, timeouts, status message | As WiC64; the time zone is Meatloaf's own setting |
| Wi-Fi: scan, connect, connected, name, strength, IP, MAC | On a board, Meatloaf's Wi-Fi; connecting changes its saved network, as its console does. In VICE the PC's connection is reported, scan lists one network and connect changes nothing **[proposed]** |
| Version, "is this hardware" | 2.1.0, with Meatloaf named in the version text. "Hardware" is yes on a board, no in VICE **[proposed]** |
| Reboot | Restarts only the WiC64 part, not Meatloaf and its drives **[proposed]** |
| Firmware update | Refused with an error: a WiC64 update must never be written to a Meatloaf board |
| Echo, forced timeout, forced error | As WiC64, for tests |

Commands the WiC64 team has retired get the answer WiC64 2.1.0 gives, except the old update commands, which are
refused too.

**Large answers.** The length is sent before the data. When the server states the length, data is passed on as it
arrives. When it does not, the answer must be held first: in PSRAM, or on a board without it, up to what fits,
beyond which the program gets an error. Meatloaf never restarts for lack of memory.

**In VICE,** PA2 and the other wires arrive with the cable in stage 2, and WiC64 works from stage 3, with the
network. VICE's own WiC64 stays available, but only one of the two can be plugged in at a time.

## What the user sees

Settings > Peripheral devices > Meatloaf **[proposed]**:

```
 [x] Enable Meatloaf
 SD card folder   [ ~/Meatloaf/sd          ] [Browse]

 User port   (x) Off
             ( ) Parallel cable (DolphinDOS, SpeedDOS)     [ ] WiC64 on the cable
             ( ) Serial, as a modem     Speed [ 2400 ]   [ ] UP9600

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
 Web and WebDAV   [x] On   Port [ 8064 ]   http://127.0.0.1:8064/   [Open in browser]   [Copy address]
 Consoles and web [ ] Allow remote access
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

Stage 1: a command typed while the C64 loads from Meatloaf is answered after the load. On a board the console runs on the
ESP32's other core and answers during it. Stage 2 adds that second core.

- **Serial console:** what the USB port shows on a board: the prompt, the boot messages and the debug log.
  "Open window" opens it in a terminal window in the GTK3 version. Text from before it was opened is kept and
  shown (the last 64 KB **[proposed]**). Closing the window does not stop Meatloaf. There is no baud rate, so
  `baud` answers that, as it does on boards with native USB.
- **Save to file** writes the serial console's output to a file as it happens, with or without the window.
- **TCP console:** what port 23 gives on a board, for any telnet or terminal program. Off at first, port 2323
  **[proposed]**, because port 23 often needs administrator rights. Only this computer (127.0.0.1) can reach it, unless
  "Allow remote access" is on (see "The web server and WebDAV"). If the port is taken, the page says so.
  It works in every version of VICE, SDL and headless included.
- **Web sites cannot type into it.** A page in the browser can send a web request to any port of this computer, and its
  lines would run as commands. So a connection whose first line is a web request is closed **[proposed]**.
- **They run on VICE's clock.** While VICE is paused or stopped in its monitor, a command waits until it
  continues. The page and the help say so.

**For automated tests,** a script starts VICE with command line options that turn Meatloaf on, set its
folders, the TCP port and the log file, and connects to the port. Port 0 picks a free one, so several VICEs can run side
by side; the port in use is written to VICE's log. The port opens once Meatloaf is ready for commands, so connecting is the
"ready" signal. VICE's own binary monitor controls the C64 side at the same time.

## The user port as a modem

With the user port in serial mode (`mode: serial` in the same `userport` setting), Meatloaf is where a modem would be.
A C64 terminal program gets Meatloaf's console prompt and can type its commands, `iec scan` included. Typing `AT` starts
modem mode, `AT+SHELL` goes back to the prompt. Both are Meatloaf's existing code (`lib/console`, `lib/modem`).

- **In VICE** this uses VICE's own "Userport RS232/Modem" device (`rsuser.c`), which turns the bits on the port into
  bytes. Those bytes now go to Meatloaf instead of to a network address or a serial port of the PC. The Kernal's
  serial speeds and the faster UP9600 wiring both work, as VICE already emulates them.
- **The speed** is VICE's setting and must match the terminal program's. Meatloaf has no speed of its own here, so
  `baud` and `AT+IPR` answer that they cannot set it.
- **It is the serial console,** as on a board, whose user port switch (`PIN_MODEM_ENABLE`) is there to put the board's serial
  line on the port. So the C64 and the serial window show the same session, and either can type. The debug log
  goes only to the window and the file, because it would fill a C64 screen **[proposed]**.
- **Carrier:** the C64 sees the carrier line (DCD) on while a call is connected **[proposed]**, as terminal programs
  expect.
- **PETSCII:** bytes pass unchanged, as through a modem. `AT` commands work from a PETSCII or an ASCII terminal. Console
  commands are lower case, so they need the terminal in ASCII mode; the help says so.
- **Dialling** (`ATD`) needs the network, so it works from stage 3. Until then it answers `NO DIALTONE`, as a
  board without Wi-Fi does.
- **On a board,** nothing changes in this design. The firmware has the `userport` setting and the pins on some
  boards, but always leaves the switch off (`src/main.cpp`).

## The web server and WebDAV

These are Meatloaf's own (`lib/www`): the same pages, WebDAV, and live updates as on a board, working on the same
two folders. WebDAV can be mounted in Finder, Explorer or any WebDAV program with the address shown.

- **"Open in browser"** opens the address in the computer's default browser, the way VICE opens its manual. It is
  greyed out while Meatloaf or the web server is off. The SDL version has no such button; the address is in VICE's log.
- **On with Meatloaf, on port 8064 [proposed].** Port 80 often needs administrator rights or is taken. Port 0 picks a
  free one, for tests. If the port is taken, the page says so.
- **"Allow remote access"** (Jaime, 2027-01-01) is one setting that opens the web server, WebDAV and the TCP console to
  other computers. Each still has its own on/off switch. It is also a VICE resource (`MeatloafRemoteAccess`) and command
  line option (`-meatloafremote`).
  - **Off at first [proposed]**, so only this computer (127.0.0.1) can reach them. There is no password, as on a
    board, and anyone who can connect can run console commands and change the files in Meatloaf's two folders. The
    switch's tooltip and the help say so.
  - **On,** both servers listen on all of this computer's IPv4 addresses. The settings page then also shows the addresses to
    type on another computer, such as `http://192.168.1.20:8064/` and `192.168.1.20:2323`, and "Copy address" copies those. With several
    network connections it shows the one with the default route; VICE's log lists them all **[proposed]**.
  - Changing it restarts only the two servers, not Meatloaf. Open connections are closed. In stage 1, which has no settings
    page yet, it applies the next time Meatloaf is switched on, like the TCP port.
  - The computer's own firewall may ask or block; the help says what to allow. VICE does not change the firewall.
  - A player on the network, such as a Chromecast, can fetch a local file from Meatloaf only while this is on. With it
    off, playing a local file answers with an error that says so (stage 3).
- **Other web sites are kept out.** The pages can run console commands and change files, and a board lets any site call
  it. On a PC, any site open in the browser could then reach the SD folder. In VICE, a request that
  comes from another site, or uses a host name other than `127.0.0.1` or `localhost`, is refused. With "Allow remote access" on,
  this computer's own addresses and its name (also with `.local`) are accepted too, and other sites are still
  refused. Boards stay as they are **[proposed]**.
- **The pages come from `/.www` in Meatloaf's own file system, the same as on the ESP32** (Jaime, 2027-01-01). They are
  part of the files copied to the flash folder on first use, taken from `data/BUILD_IEC.16m/.www`, and a `.www` folder on
  the SD card is used instead when there is one, as on a board.
- **Two addresses in those pages change.** The live connection (`/ws`), which the console page uses, and the WebDAV
  address are built without the port, so they would go to port 80. Both are in the shipped `index-*.js.gz` and are changed
  there to use the page's own port. On a board, where the port is 80, nothing changes. Boards and VICE keep
  the same files. A later build of the pages must carry the same two changes, or this breaks again; a test checks it.
- **On VICE's clock,** like the consoles: while VICE is paused, a page waits. In warp mode the server's own time limits
  are counted in real time, so that a browser is not cut off.
- The `/proxy` address, which fetches other web sites, works from stage 3.
- The server underneath is ESP-IDF's `esp_http_server`. Its source is built for the PC if it can be, because WebDAV
  relies on its inner behaviour. Otherwise a replacement offers the same calls. Stage 2 tries this first.

## What Meatloaf includes

Files shared with the firmware are compiled for the PC as they are. What they call is replaced:

| On the board | In VICE |
|---|---|
| Pins, cycle counter, timers, ATN interrupt | VICE bus and clock (`IECBusHandlerInternal.h` already separates these by platform) |
| FreeRTOS tasks, locks, queues | Turn-taking version above |
| SD card, flash | Two PC folders |
| PSRAM allocation | Ordinary memory |
| Saved settings in NVS | A file in the flash folder |
| Sockets | PC sockets (TCP console in stage 1, web server in stage 2, the rest in stage 3) |
| Web server (`esp_http_server`) | The same server built for the PC (stage 2) |
| TLS, HTTP client | PC libraries (stage 3) |
| `IRAM_ATTR`, shared IRAM region | Nothing; all protocols are simply present |

All fast loaders, the parallel ones included, and all disk image formats are built in, since there is no
space limit. Some of this code already builds for the PC in the native tests.

## Stages

Each stage is usable and gets its own plan and pull requests.

1. **Bus and scan.** VICE's bus change with all five lines (SRQ as far as the C64 sees it), the clock and tasks, the library, both consoles without the
   settings page (TCP port and log file, set on the command line). Minimal devices on several numbers at once. Done when `iec scan` finds VICE's drives and the C64
   finds every Meatloaf device that is on.
2. **Local files.** All devices except the network device: printer, drives, clock and 30. Disk
   images, fast loaders, a second core so that the console answers during a transfer, the parallel cable with DolphinDOS and SpeedDOS, the user port as a modem (without dialling), the settings page with the serial
   console window, the web server and WebDAV with "Open in browser", and Windows,
   Linux and macOS downloads. Fast Serial between Meatloaf and VICE's 1571 and 1581 (`iec fast`), once
   that command (pull request 245) is merged **[proposed]**. This is the first release for ordinary users.
3. **Network.** Dialling with `ATD`, HTTP and HTTPS first, then the other file servers, using the PC's own connection, and
   Meatloaf's network device (16), and WiC64 in VICE.
4. **Other machines.** VIC-20 (own bus code), Plus/4, C128 in its native mode, and Fast Serial
   between a C128 and Meatloaf (`ES+`, pull request 248), using the same translation. The VIC-20's SRQ goes to VIA 2's CB1.

**WiC64 in the firmware** is a separate piece of work with its own plan and pull request into Meatloaf. It needs
nothing from VICE, so it can be built before, between or beside stages 1 and 2, and must be done before stage 3's
WiC64 part. Starting it after stage 1 is **[proposed]**.

Stages 1-3 cover x64sc first, then x64. The order of 2 to 4 is **[proposed]**.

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
- SRQ: the C64 program `apps/srq/srqrecv.s` receives every byte Meatloaf sends as SRQ pulses, and with Meatloaf
  on and quiet the datasette still loads. From stage 2, `iec fast` exchanges bytes with VICE's 1571 and 1581.
- Parallel cable: a small C64 test program exchanges bytes with Meatloaf both ways, and sees each handshake, without any ROM.
  Off, the user port behaves as if nothing of Meatloaf's is there.
- User port as a modem: a small C64 test program, at a Kernal speed and with UP9600, gets the prompt, runs a command, gets `OK` to
  `AT` and returns with `AT+SHELL`. From stage 3 it dials a server on the test computer, and every byte arrives both ways.
- The automatic tests use the TCP console themselves. Two VICEs at once get different ports, and a second
  program cannot reach the port from another computer.
- WiC64: the command handling is tested on the PC without VICE, including cut-off and oversized commands. In VICE, the
  WiC64 team's own test suite (`WiC64-Team/wic64-testsuite`) gives the same results with Meatloaf as with VICE's own
  WiC64, apart from the differences listed above. Web and TCP tests use a server on the test computer.
- Web server: a page loads, a file put over WebDAV is in the SD folder and loads on the C64, and the console page runs
  `iec scan`. A request from another site is refused, with the network setting on or off. Off, the port cannot be reached
  on the computer's network address; on, a page loads and a file is put over WebDAV through that address.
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

Measured in stage 1, on a virtual machine with a Xeon at 2.10 GHz and without picture and sound: an idle Meatloaf adds 1.1
points of one core (1.3 with a VICE IEC device), so the target is met. A standard `LOAD` from Meatloaf runs at full speed, but adds
about 50 points: Meatloaf reads the lines up to once per cycle then, and each read switches tasks twice. JiffyDOS was
not measured, because its ROM is not at hand. If stage 2 needs a cheaper load, fewer switches per
cycle is where to look.

Board builds must still compile after every change to shared files.

WiC64 on a board: `bcd-s3-meatloaf` and `wic64` are built with and without `DISABLE_WIC64`, and the sizes recorded. A
board with the cable then runs the test suite and one real program, and repeats a disk load while WiC64 is switched on.
Until someone has done that, WiC64 counts as untested on hardware.

## Risks, hardest first

1. **Running drives from inside a Meatloaf line read.** VICE's drives have only been
   advanced from the computer's side. Advancing them from Meatloaf must not re-enter drive code, including
   3.11's loop that moves several drives in step. Stage 1 proves this first.
2. **Code that waits without touching a pin or the clock** would hang VICE. A watchdog stops Meatloaf
   and reports the task if it runs for 2 seconds of real time without moving its clock.
3. **The amount of ESP32 code under the drive layer.** Stage 2 is the largest stage for this reason.
4. **WiC64 and the parallel loaders on one cable.** A drive transfer also pulses PC2, and must never be taken for a
   WiC64 command, or the reverse. The tests switch back and forth between them.
5. **Open pull requests 240, 245-248** change the bus code. Work starts from `main` and takes those in
   as they merge.

## Left to the builder

File layout inside `vice/src/meatloaf/`, the API's exact functions, the task switching library, the PC build system
for the library, how the alarm interval is chosen, log format, and the wording of messages.
