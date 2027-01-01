# Swappable IEC protocols and CBM Fast Serial

Status: merged on 2026-12-30, then extended to the ESP32-S3 on the same day at the owner's request.
Nothing is built in the firmware yet. A throwaway build has shown that the overlay links and loads on
both chips (see "What a trial build showed").

Items marked **[decided]** were decided by the project owner. Items marked **[proposed]** are
calls made while writing this design and can be corrected on review.

## Why

On the original ESP32 (WROVER and WROOM boards) executable internal RAM (IRAM) is 131,072 bytes, and
the last recorded lolin-d32-pro build had 152 bytes left. About 100 timed protocol functions, across
33 files, stay in IRAM permanently, although only one protocol can be active at a time. A new protocol does not fit, and an ESP-IDF update can break the build.

The code also has no common shape for a protocol: `IECBusHandler` declares every protocol's methods,
`task()` and `handleFastLoadProtocols()` choose between them with `if` chains, and standard serial is
part of `IECBusHandler.cpp`.

## Goals

1. Reserve one region of IRAM for the current protocol and load that protocol's timed code into it
   when the protocol is detected. **[decided]**
2. One interface for every protocol, so switching is one operation. **[decided]**
3. A header for each protocol, with its functions declared there. **[decided]**
4. Standard IEC serial in its own protocol file, as the default protocol. **[decided]**
5. CBM Fast Serial: fast bytes over SRQ first, then the `U0` burst commands. **[decided]**
6. All burst commands: fastload, sector read and write, disk queries, format and the utility
   commands. **[decided]**
7. `iec dump`, `iec write` and `iec copy` use burst commands when the physical drive supports them.
   **[decided]**
8. It works on the ESP32-S3 as well as on the original ESP32. **[decided]** This is read as both the
   swapping and the protocol files. On the S3 the IRAM that swapping frees becomes ordinary heap.

**Secondary goal, if possible [decided]:** load protocols from files on SD or flash, so that a
protocol can be added without a firmware build. The other goals do not wait for it, but the region
and the interface are designed so that it stays possible.

## Non-goals

- Foreign MFM disks (IBM or Osborne formats, for example). Meatloaf has no image format that holds
  one, so a burst command for one answers with a format error. **[proposed]**
- Changing how loaders are detected (upload CRCs, signature matcher, JiffyDOS under ATN).
- Rewriting or retuning existing timed code.
- New loaders. WiC64 and the userport are unaffected.

## Anti-goals

These would make the work a failure even if it runs:

- A standard or JiffyDOS transfer that is less reliable or measurably slower than before.
- A timed loop that reads flash, directly or through a virtual call, table or string.
- A build that links although a protocol does not fit, or although it calls code that is not loaded.

## Constraints

- **Test hardware.** No C128 is available. A real 1571 and 1581 are, for the host side of Fast
  Serial. A second Meatloaf board is available, for the device side.
- **IRAM writes on the original ESP32** must be aligned 32-bit words. The code's literals must be
  copied with it, and the instruction stream synchronised after the copy.
- **ESP32-S3 and C3 boards** protect executable memory from writes and lock that setting at start-up
  (`MEMPROT_FEATURE` and its lock are on in all 20 of their sdkconfigs). On the S3 the protection is
  set in areas, and the first 16 KB of IRAM is an area of its own. See "Memory protection on the S3".
- **The image builder places code by its run address.** In esptool 4.8.1 (`bin_image.py`) several
  sections with the same run address cannot go into the app image as they are, so the build needs an
  extra step after the link. See "The build".
- **Flash is off limits in timed code.** Tables are `DRAM_ATTR`. C++ virtual tables are in flash, so
  a virtual call must not happen in a timed path.
- **`noInterrupts()` does not stop every stall.** See the fast-loader notes in `AGENTS.md`.
- **Teardown differs for each loader** in `handleFastLoadProtocols()`: which lines are released, in
  which order, and whether the file is closed. That order must be preserved exactly.
- **Repository rules** (`CONTRIBUTING.md`): no `#if` on a board or platform macro in shared code. Pin
  capabilities belong in the pin map. New source files carry the GPL header.
- **SRQ has another user.** `IECSrqTx` sends progress pulses to the computer on SRQ.

## Approaches

**A. Linker overlay (picked). [decided]** Each protocol's timed code is linked to run at the same
IRAM address, and the copies are stored in flash. Switching copies one image into the region. The
linker resolves every address, so the existing C++ is unchanged, and it can report calls between
images. The cost is a custom linker step and a build step that stores the images in flash.

**B. Copy ordinary functions.** Compile the timed code position-independent and copy functions with
`memcpy`. The linker script stays standard, but Xtensa code reads its literals and calls other
functions relative to its own address, so a copied function breaks silently. Rejected.

**C. No swapping.** Do only the interface and the files, and find IRAM elsewhere. This has the least
risk but does not solve the problem that prompted the work. Rejected.

## Design

### What stays in IRAM

Always resident:

- the ATN interrupt and `atnRequest()`
- `receiveIECByteATN()`, where JiffyDOS is detected
- line waits, delays and idle filters: `waitTimeout`, `waitPinDATA`, `waitPinCLK`,
  `delayMicrosecondsISafe`, `isResetPinIdle`, `isATNIdleFiltered`
- the parallel port routines in `parallel.cpp` **[proposed]**. `receiveIECByteATN()` calls them in
  the middle of the second ATN byte to detect SpeedDOS and DolphinDOS, and there is no time to load
  an image there. Only builds with a parallel port pay for this, and they already do today.
- the function that copies an image

The swap region holds exactly one image:

| Image | Contents |
|---|---|
| standard | standard serial send and receive (device side). The default. |
| jiffydos | JiffyDOS device-side byte and block routines |
| fastserial | Fast Serial device side, including burst load |
| host | host-mode byte routines: standard, JiffyDOS and Fast Serial |
| geos | `geos.cpp`, `geos_session.cpp` (GEOS and Wheels) |
| uload3 | `uload3.cpp`, `eload1.cpp` |
| clocked | `clocked.cpp`, Booze, Bitfire, Spindle 2 and 3, Sparkle, Krill |
| n0sd0s | `n0sd0s.cpp`, `n0sd0s_iffl.cpp`, `n0sd0s_snapload.cpp` |
| dolphindos | the DolphinDOS byte routine |
| one each | Epyx, FC3, FC3 old freezer, AR6, Hypra-Load, Turbodisk, DreamLoad, GI Joe, Nippon, MMZak, Nostalgia, NEC IFFL, BKSLoad, Sam's Journey, Transwarp, Ultraboot |

Only code that is in IRAM today moves into an image. **[proposed]** Code that runs from flash today,
such as all of SpeedDOS and the session loops of Booze and Spindle, stays in flash, because moving it
would change its timing. A protocol with no IRAM code of its own has no image, and the region is left
as it is.

The groups come from the calls in today's code: these files share timed routines, and no other
protocol file calls another's. The dispatcher `runFastLoader()` calls every loader. It is flash code
that happens to sit in `turbodisk.cpp`, and it moves to the core. **[proposed]** If one image is much
larger than the rest and sets the region's size, the builder may split it, or keep that protocol out
of the overlay.

### The region

- Its size is the largest image, worked out by the build.
- It comes right after the interrupt vectors, so it starts at the same address in every build for one
  chip (0x40080410 on the original ESP32 and 0x40374410 on the S3 in the trial build). A protocol file
  built for a chip can then run on any board with that chip. A minimum size is published with it, and
  the build fails below that size. **[proposed]**
- A small block of data RAM is reserved with it in the same way, for the data of protocol files,
  because IRAM takes only aligned 32-bit accesses. It exists only in builds that can load protocol
  files. **[proposed]**
- Each image is stored in flash and copied as aligned 32-bit words.
- The build fails if an image does not fit the region, if an image calls or reads another image, or
  if resident code calls into the region other than through the interface below.
- The original ESP32 and the ESP32-S3 swap. On C3, S2 and P4 boards all the images are linked
  permanently in IRAM and the copy does nothing. They use the same interface. **[proposed]** The
  linker setup decides: without the overlay script the images fall into ordinary IRAM and the symbol
  that marks the region does not exist. Protocol code needs no board macros.

### The build

All of this is **[proposed]**. It is what the trial build used.

- Each timed function carries a section name that says which image it belongs to. The name is one that
  ESP-IDF's own linker script already places in IRAM.
- A small linker script puts those sections in an overlay right after the vectors. The linker rejects
  a reference from one image to another, a reference from resident IRAM code into an image, and an
  image that is larger than its slot in flash.
- A script after the link copies each image's bytes into a table in flash, then marks the image
  sections as empty, so the image builder skips them.
- Flash code may refer to an image, because that is how the dispatcher calls it. The linker cannot
  tell a correct call from flash from a wrong one, so all such calls stay in `task()` and in
  `IECHost`, and a test lists them.

### Memory protection on the S3

All of this is **[proposed]**. Protection stays on, and it is still locked before any network service
starts:

- The S3 boards build with ESP-IDF's early lock turned off.
- Early in start-up, before the bus starts, Meatloaf makes the first 16 KB of IRAM writable, and then
  sets the same locks that ESP-IDF would have set.
- The rest of IRAM stays read and execute only, and data RAM still cannot be executed.

This weakens the protection a little. The 16 KB hold the interrupt vectors, the region and the first
part of the resident code, so a stray write there is no longer caught. The original ESP32 has never
had this protection. Turning protection off completely was rejected.

### The protocol interface

Each protocol describes itself with one record in internal data RAM:

- its name and the image that holds its code
- **start**: called once its image is loaded
- **send** and **receive** one byte, for protocols that carry ordinary TALK and LISTEN traffic
  (standard, JiffyDOS, Fast Serial, DolphinDOS, SpeedDOS)
- **run**: one pass of a loader session, for the protocols now in `handleFastLoadProtocols()` and
  `runFastLoader()`
- **end**: the protocol's own teardown

Function pointers in data RAM, not virtual functions, because the byte functions are reached from
timed paths. A protocol leaves out what it does not have.

Each protocol gets `lib/bus/iec/protocol/<name>.h`, which declares its record and functions. The
timed code stays in the matching `.cpp`: code defined in a header would be compiled into every file
that includes it. **[proposed]** The protocol functions leave the private section of
`IECBusHandler.h`. How they reach the pins and the handler's state (friend access, a small context
object, or staying member functions declared through the header) is the builder's choice, as long as
pin accesses stay inlined.

Standard serial moves from `IECBusHandler.cpp` to `protocol/standard.h/.cpp`. `IECBusHandler` keeps
ATN handling, addressing, detection, and the choice of protocol.

### Switching

`IECBusHandler` has one operation, "make this protocol current". It does nothing if the protocol's
image is already loaded. **[decided]**

1. Standard serial is current at boot, after RESET, and when a loader session ends, including a
   session that ends in an error.
   When ATN cancels a session, as `atnRequest()` does today by clearing flags, standard serial is
   restored without running the loader's teardown, so that behaviour does not change.
2. A switch happens only between bytes, on the bus task (or on the host task, see 5), while Meatloaf
   holds the bus in a state in which the computer must wait. It never happens inside timed code.
3. JiffyDOS, detected under ATN, is loaded before Meatloaf lets the computer continue after ATN. If
   the next ATN sequence does not use JiffyDOS, standard serial is loaded at the same point.
4. A loader is loaded before its session begins. There are two ways in today, and both must do it:
   `startFastLoader()` for loaders found by CRC, and `fastLoadRequest()` for those found by signature
   (Epyx, AR6, FC3, Hypra-Load, SpeedDOS) or by the DolphinDOS `XQ` and `XZ` commands.
   Burst commands add a third: the drive's command handler starts a burst session for its own device.
5. Host mode runs on another task, and on core 0 or 1. Today `enterHostMode()` only sets a flag that
   `task()` reads on entry, so a pass already under way is not waited for. With a shared region that
   would overwrite running code. The bus task must therefore confirm that it has left the region
   before the host image is copied, and stay out until standard serial is loaded again. **[proposed]**
   This handover is part of the proof step, since it shapes the switch operation. If the bus task does
   not leave within 2 seconds, the host command fails with a message and nothing is copied.
6. The ATN interrupt may fire during a copy. It uses resident code only, so it is safe, but nothing
   may enter the region until the copy is complete.

A copy cannot fail at run time: the build has already checked that every image fits.

### First step: a proof

Before any other protocol moves, build the region with standard, JiffyDOS and the host-mode routines
only, on an original ESP32 and on an S3, and measure the copy time on both. The host routines are
needed for the handover above.

Answering ATN within 1 ms is not affected, because that code is resident. What the copy delays is the
first data byte, while Meatloaf holds CLK (as talker) or DATA (as listener) and the computer waits.
`handleATNSequence()` holds CLK for 80 us there today.

**Pass mark [proposed]:** over 10,000 switches with Wi-Fi traffic running, the slowest copy takes at
most 500 us, no transfer fails, and a standard and a JiffyDOS load each take at most 1% longer. Each
chip is judged on its own.

**Fallback [decided]:** if it misses the mark, standard and JiffyDOS stay resident together and only
the other protocols swap. If writing to the region does not work on a real S3, the S3 boards keep
all the images resident, as the C3 does, and that is reported.

If the overlay itself cannot be built reliably with PlatformIO's ESP-IDF builder, stop and report,
rather than switch to approach B.

### What a trial build showed

A throwaway copy of the full firmware was built with the three images on 2026-12-30. Nothing from it
is in the repository.

| | lolin-d32-pro | esp32-s3-devkitc-1 |
|---|---|---|
| standard / JiffyDOS / host image | 968 / 2,640 / 3,848 bytes | 912 / 2,596 / 3,704 bytes |
| Links with PlatformIO, app image valid | yes | yes |
| Emulator: every image loads and matches, firmware starts | yes | yes |

On the S3, opening the first 16 KB for writing and then setting the locks both succeeded, and every
image still loaded afterwards. A build with an image over its limit failed, naming the image. A build
without the overlay script linked, with the timed functions in ordinary IRAM.

On lolin-d32-pro IRAM use fell from 127,759 to 124,276 bytes with only these three. The protocol
functions take about 36 KB of IRAM today, so roughly 30 KB is expected when all of them have moved.

The emulator has no IEC bus and its timing means nothing. It probably does not enforce the S3's memory
protection either. Copy time, bus behaviour and writing to the region on an S3 need real boards.

### Fast Serial: bytes

All of this section is **[proposed]**, apart from the scope and "off by default".

**Detection.** A C128 clocks 8 pulses on SRQ before it asserts ATN. The ESP32's pulse counter counts
them in hardware, with no interrupt. The bus task reads the counter while it waits and notes when it
last changed. At ATN, a count of 8 or a multiple of 8 whose last pulse is recent means that the
computer can do fast serial. (A fast byte sent just before ATN adds 8 more.) The capability is
forgotten on UNTALK, UNLISTEN, RESET or an error. A burst command runs only after the UNLISTEN that
ends it, so the capability is kept with that command until it has finished.
The counter unit must not be the one the parallel port uses. A chip without a pulse counter (C3)
does not offer Fast Serial.

**False announcements.** Other things pulse SRQ, and answering a C64 with fast bytes would hang it:

- Meatloaf itself: progress pulses, `iec send` and the network device's `sendSRQ()`. The count is
  cleared after each of them. While Fast Serial is current, progress pulses are skipped, `iec send`
  is refused, and the network device's pulse waits until the session ends.
- A real 1571 answers SRQ traffic with 8 pulses of its own just after ATN is released. The count is
  cleared at the end of each ATN session as well, not only at the start.
- A C64's cassette read line shares SRQ. Tape signals can produce any count, so a wrong match is
  possible but unlikely. Pulses more than about 1 ms before ATN are ignored. That limit is an estimate, to
  be checked against the C128's ROM code.

**Byte format.** Data on DATA, clock on SRQ, highest bit first, sampled on the rising edge of SRQ. A
C128 sends a bit in 10 us and a 1571 in about 7 us. Meatloaf sends at the 1571's rate and accepts
both.

**Meatloaf listening.** After ATN, when the computer releases CLK, Meatloaf sends one `$00` byte on
SRQ and then releases DATA. That announces that it is fast. It then accepts either form for each
byte: CLK first means standard, SRQ first means fast. After the 8th rising edge it acknowledges by
asserting DATA, waits for CLK to be released, then releases DATA. The computer sends its EOI byte in
standard form.

**Meatloaf talking.** After the turn-around it sends fast bytes if the computer announced the
capability in this session, and standard bytes otherwise. EOI is signalled as in standard serial.

Because a fast-capable listener must take standard bytes too, the fastserial image contains the
standard byte routines it needs instead of calling the standard image.

**JiffyDOS wins** if a computer offers both.

**Turning it on.** Off by default until it has run on a C128. **[decided]** `ES+` and `ES-` on the
command channel switch it for a drive, like `EJ+` for JiffyDOS. It lasts as long as the `EJ` setting
does. A build that cannot do it answers 31: no SRQ pin in the pin map, an SRQ pin used for something
else (the parallel port on lolin-d32-pro shares GPIO 26), or no pulse counter.

### Fast Serial: burst commands

Second step, after fast bytes work. Every command is `U0` followed by a byte whose low five bits
choose it, and whose high bits are flags. `S` is the side and `N` the drive, always 0.

| Command | Low bits | By burst |
|---|---|---|
| Read sectors | `S 0 0 0 N` | per sector: a status byte, then the data |
| Write sectors | `S 0 0 1 N` | takes the data, then sends a status byte |
| Inquire disk | `S 0 1 0 N` | a status byte |
| Format | `x 0 1 1 N` | nothing |
| Sector interleave | `0 1 0 0 N` | the interleave, when asked to return it |
| Query disk format | `S 1 0 1 N` | status, sector count, track, lowest and highest sector, interleave, optional sector table |
| Inquire status | `0 1 1 0 N` | the current status, when asked to return it |
| Dump track cache (1581, CMD FD) | `1 1 1 0 1` | nothing |
| Utility (`U0>`) | `1 1 1 1 0` | nothing, except for memory read and write |
| Fastload | `1 1 1 1 1` | the file, see below |

Two sources give these: the 1571's own ROM source, which numbers its commands 1 to 10, and CMD's
burst reference for the CMD FD. The 1571's command 8 ("backup disk") is an unimplemented placeholder
there, so it answers 74 here too. The flag bits of read, write, format and query differ between the
drives. The builder takes them from the ROM source and the drive manuals.

**Which drive Meatloaf acts as [proposed]** follows the mounted image, because sector sizes and
numbering differ:

- D64 and D71: a 1571, with 256-byte sectors.
- D81: a 1581, with 512-byte physical sectors, or 256-byte logical blocks when the logical flag is
  set.
- CMD FD images: a CMD FD, with its partition rules.
- No image (a folder or a network path), or another image type: fastload, inquire status and the
  utility commands work. Commands that need sectors answer "no drive present" in the burst status.

**Rules [proposed]:**

- Read and write use the block functions the fast loaders use (`epyxReadSector()` and
  `epyxWriteSector()`), not `U1` and `U2`, which need an open `#` channel. Those functions only say
  yes or no today. They have to report why, so that write protection, a bad sector number and a read
  error get their own burst status codes. Reading several sectors follows the interleave the program
  set.
- With VDrive on, `U0` is handled before VICE's DOS sees it, as `GEOS` is. The block functions work in
  both modes.
- Inquire disk logs the image in. After the image is changed, the next read or write answers "disk
  change" until it is logged in again.
- Format goes through the existing `N0:` code. It keeps the image's type and size, and MFM or a
  geometry the image cannot hold answers with a format error. Without a directory ("physical
  format"), the sectors are filled and no directory is written.
- Utility commands: device number, fast serial on and off, side and mode select, retries, sector
  interleave, ROM test, verify, and memory read and write on the emulated drive's memory. Memory
  write (`U0>MW`) is a 1581 command as far as known, and the manual has to confirm it. A setting with no meaning in an emulated drive
  (retries, verify, cache timing) is accepted and does nothing. Turning fast serial off this way lasts
  until RESET and never turns it on when `ES-` is set.
- Dump track cache writes out anything not yet saved, then answers OK.
- Commands that transfer by burst are accepted only when Fast Serial is on and the computer has
  announced it. The others use the ordinary command channel and always work. A burst command that is
  refused answers 74, as now.

#### Fastload

The command is `U0`, a byte whose low five bits are `$1F`, then the file name. Bit 7 allows files
that are not programs. It works for any file Meatloaf can open, not only disk images.

| Sent | Meaning |
|---|---|
| `$00`, then 254 bytes | a full block, more follow |
| `$1F`, count, then that many bytes | the last block |
| `$02` | file not found |
| any other value from 3 to 15 | read error, the transfer ends |

The first data bytes are the file's load address, as in the file. The count is the real number of
bytes. A real drive reports a one-block file's length 2 too short, and that bug is not copied unless
a C128's own LOAD turns out to need it.

Each byte is sent with the Fast Serial byte format, and the computer asks for the next one by
changing the level of CLK. ATN or RESET ends the transfer.

The 1571 ROM source confirms that the drive waits for CLK to change before each byte, and that on a
burst write the drive changes its own CLK line to ask for each byte.

**To confirm before writing the device side:** the exact start levels, the timing after the command,
the direction change for a burst write, and the one-block length. The sources describe the format but
not all of the handshake. The real 1571 and 1581 answer it: the host test below loads a file from
them, and the capture shows what they do.

### Fast Serial: host test

**[proposed]** `iec fast <id> <file>` reads a file from a drive with fast bytes, then with burst
load, and compares both with a standard read. `iec fast <id>` reads one track with the burst sector
read and compares it with `U1`. `iec fast <id> write` does the same for a burst write, on a scratch
disk and only after asking. They are test commands, and they come before the disk commands below use
any of it.

- Against the 1571 and 1581 it proves the host side and settles the burst handshake.
- Against a second Meatloaf board, which is available, it then exercises the device side with live
  transfers: every burst command, and a disk dumped from one board by the other. The host side has to
  pass on the real drives first, or two boards could agree on the same mistake.

Neither replaces a C128. The default changes only after a run on one.

### Burst in `iec dump`, `iec write` and `iec copy`

That these commands use burst is **[decided]**. How is **[proposed]**.

They already move blocks through an interface made for this (`IECBlockMover`), so burst is a second
mover beside the standard one. The commands, image formats and checks stay as they are.

- **When it is used.** Automatically, if the drive is a 1571 or a 1581, the board has an
  SRQ line, and the drive proves it: it announces that it is fast, and one block read by burst equals
  the same block read with `U1`. Otherwise the standard mover is used, with JiffyDOS bytes if the
  drive has them. A 1541 always takes that path. The command prints which one it uses.
- **Copy** chooses for each drive separately, so a 1541 to 1571 copy can read by the standard way and
  write by burst.
- **Switch.** `iec burst disable` and `iec burst enable`, like `iec jiffy`.
- **Whole tracks.** The mover asks for several sectors of a track at once, because one command per
  block would lose much of the gain. The commands still see single blocks.
- **Read errors.** A sector the drive reports as bad is read again with `U1`, so the error number and
  the error information in the image are the same as today.
- **Timing.** On a read the drive makes the clock, about 7 us per bit, so a stall in Meatloaf can lose
  a bit. Late bytes are detected on the host's own clock, as for JiffyDOS, and the sectors are read
  again. On a write Meatloaf makes the clock, so a stall only slows it down.
- **Writes.** The command goes with standard bytes. If any of it was late or not acknowledged, no data
  is sent and the command is ended. The host test has to show that the drive then writes nothing. If
  it does write, `iec write` and the target of `iec copy` keep the standard mover.
- **If burst fails part way**, the rest of the transfer continues with the standard mover, starting
  with the block or track that failed.
- **Progress on SRQ** is not sent during a burst transfer. Both use the same line, and the drive would
  take the pulses as data bits. The console still shows progress. A computer that is running the
  progress receiver may show stray characters.

The speed gain is measured, not promised: the time the drive needs to read and write the disk stays.
The existing times in `docs/iec-host.md` are the baseline, and every result is compared by checksum.
A CMD drive has not been available for testing, so burst stays off for those until one is tested.

### Loading protocols from files

A secondary goal. All of this section is **[proposed]**, unless marked otherwise.

**State (2026-12-31): the first loader runs from a file.** It is Nostalgia, from
`tools/iec_protocols/nostalgia.cpp`. `docs/loaders/protocol-files.md` describes what was built, and where
it differs from the text here:

- Nothing is searched for in fixed folders. A file is added by its path with `iec protocol add {file}`,
  on the serial console only, and may lie anywhere on flash or SD.
- Instead of keeping the network from writing to two folders, the SHA-256 of an added file is kept in
  NVS. A file that was changed since is refused. Without an added file nothing is ever loaded, so
  there is no separate switch to turn it on.
- An added file comes before the loader in the firmware for the same upload. If it cannot be used,
  the one in the firmware runs.
- A file is code only: no data block, no constants outside its functions. The interface is one struct
  that later versions of the firmware may only add to, not a numbered table.
- A file cannot ask for the bus alone yet, as loaders that use ATN as their clock on a bus with
  several drives need.

**State (2027-01-01): a loader that the firmware does not have runs from a file.** It is the Covert Bitops
Loadersystem V3, from `tools/iec_protocols/covertbitops.cpp`, recognized by rows that are only in the
file. It needed no change to the firmware or the interface. It loads but does not save, because the
interface cannot write sectors.

**It is possible on the original ESP32 and the S3, with limits.** The swap region already is
executable memory that code is copied into, so a protocol file is one more image that comes from a
file.

- **A protocol file** holds a header (a magic number, the interface version, the chip, sizes and a
  checksum), the code, its data, and the detection rows (upload CRCs and `M-E` addresses) that choose
  it. It is a separate small build, from a template in the repository.
- **Loading.** Files are in `/.sys/protocols/` on flash and `/sd/.sys/protocols/`. No code goes through
  PSRAM. **[decided, 2026-12-31: "We can block indefinitely between bytes while the host is waiting."]**
  This replaces an earlier version of this section, which read all files into PSRAM at boot. At boot
  and on `iec protocol load` only the headers and detection rows are read. When a row matches, the
  file is read through a buffer of about 4 KB in internal RAM, on the bus task's stack, checked there,
  and copied into the region. A file that is missing or damaged leaves the region alone, and the
  loader is treated as unknown. So boards without PSRAM can load files too.
- **When it is read.** Only while the computer waits: Meatloaf pulls the line that means "busy" in that
  protocol before it opens the file. It never reads with interrupts off, because flash and SD
  drivers need them. "Between bytes" is not every gap. Under ATN the computer gives up after about
  1 ms, so nothing is read there, and that is also why standard serial, JiffyDOS and host mode stay in
  the firmware's own flash table. These already set a busy line before they load their image: AR6,
  BKSLoad, Booze, the older FC3 freezer, FC3 save, Hypra-Load, NEC IFFL, Nostalgia, Snapload,
  Spindle 3 and Ultraboot. The others do not, or not in every case, so each needs its busy state
  looked up before it can come from a file.
- **Measured (2026-12-31, fujiloaf-rev0, `iec region file`).** 4,623 loads from files, 0 bad. Time from
  opening the file to usable code, for images of up to 4 KB:

  | From | Loads | Best | Average | Worst |
  |---|---|---|---|---|
  | firmware image (as now) | 10,000 | | | 0.213 ms |
  | `/sd`, idle | 1,150 | 9.7 ms | 11.0 ms | 14.1 ms |
  | `/.sys` (flash), idle | 1,150 | 17.1 ms | 22.9 ms | 28.7 ms |
  | `/sd` during uploads to it | 1,150 | 12.0 ms | 45.6 ms | 89.9 ms |
  | `/.sys` during uploads to `/sd` | 1,150 | 18.0 ms | 25.4 ms | 31.7 ms |

  The code goes only through 4,112 bytes of internal stack. On a board with PSRAM the file system
  still puts its own buffers there, as for every file (2.4 to 3.6 KB of heap more in use while idle,
  counted over all tasks). An emulated original ESP32 without PSRAM loaded all of its images from
  SD, 120 loads and 0 bad, so PSRAM is not needed. Not tested: whether a computer waits this long
  in each protocol, and the first read from a card that has been idle.
- **One file per chip.** The two chips have different addresses and instructions, so a protocol is
  built once for each, and the header's chip field makes the wrong one be refused.
- **Its data** goes in the reserved data block. The file is linked for the two fixed addresses, and its
  header says how much of each it needs. A file that needs more is refused.
- **All its code must fit in the region.** Built-in loaders keep their untimed session code in flash. A
  file cannot, because the ESP32 runs code only from IRAM and mapped flash. A small protocol fits. A
  large one, such as Krill, probably does not, and is refused with a message.
- **What the code may call.** Only a numbered table of resident functions and data: waits, delays, the
  pin registers and masks of this board, and the device's open, read, write and sector functions.
  Numbers are never reused. A file for another interface version is refused.
- **Precedence.** A built-in protocol wins over a file that claims the same detection row, unless the
  file's name is given in the settings.

**C3, S2 and P4 boards cannot do this**, because they have no region.

**Safety.** A protocol file is native code with full control of the board, and Meatloaf's web server
takes uploads without a password. So:

- Loading is off by default and is turned on with `iec protocol enable`, which works only on the
  serial console. The network console and the web server's command socket have no password either, so
  they are refused. The setting is kept in NVS, not in `config.json`, which can be changed over the
  network.
- Nothing that comes over the network may write to the two protocol folders: not the web server, not
  WebDAV, and not a command from the network console. The C64 may not either. Files get there from the
  serial console, by moving the SD card to a PC, or with the flash filesystem image.
- The checksum finds damage, not malice. The documentation says to load only files you trust.
- The name of a protocol file that is running is noted. If the board restarts while it runs, that
  file is not loaded again until it is enabled by hand.

**Proof first.** One small loader that is already built in is built as a file and must behave the
same, on both chips. Nostalgia is that loader, because it keeps the computer waiting before every
byte. Its transfer with a real computer has not been tried yet, neither from the file nor from the
firmware's image.

## Order of work

Each step leaves the firmware working and can be merged on its own.

1. The proof: region, build step, standard, JiffyDOS and the host-mode image, on both chips.
2. The interface, the per-protocol headers, and standard serial in its own file.
3. The remaining protocols moved into images, a group at a time.
4. The host test for Fast Serial, against the 1571 and 1581.
5. Burst in `iec dump`, `iec write` and `iec copy`, reads first, then writes.
6. Fast Serial bytes, device side.
7. Burst fastload, device side.
8. The other burst commands, device side.
9. Protocol files, starting with their proof.

## Testing

- **Build:** one original ESP32 (lolin-d32-pro) and one S3 (esp32-s3-devkitc-1) for every step, with
  IRAM use recorded before and after. The oversize and cross-image checks are each shown to fail on a
  deliberate mistake.
- **Moved code:** each moved function's disassembly is compared before and after. Only addresses may
  differ.
- **Emulator:** boot, and load every image in turn, checking the region against flash. It cannot
  check bus timing.
- **Native tests:** choice of protocol for each detection result, the return to standard after every
  kind of session end, the burst block format, including empty, one-block and exact-multiple files,
  parsing of every burst command, and the header checks of protocol files (wrong version, chip, size
  and checksum).
- **On a board of each chip:** standard and JiffyDOS loads and saves, switching between the two, RESET during a
  loader session, and `iec dump` and `iec write` compared by checksum with earlier results. Loaders
  that were verified on hardware before are run again after they move. Loaders that never were stay
  marked as unverified.
- **Between two boards:** Fast Serial bytes and every burst command, with one board as host and the
  other as drive.

## Success

- The IRAM recovered on lolin-d32-pro is measured and reported. A rough expectation is everything the
  protocols use today, less the largest image and the copy function.
- A new protocol costs no IRAM unless it is larger than the region.
- Every board that builds today still builds.
- Results that were verified on hardware are the same after the move.

## Left to the builder

- The interface's exact names and signatures, and how protocol code reaches the pins.
- The exact point in each path where the switch is made, within the rules above.
- Which files move together in step 3.

## Documents to update

`AGENTS.md` (IRAM notes), `docs/loaders/README.md`, `docs/loaders/cbm-fast-serial.md`,
`docs/iec-host.md` (the test command and the burst mover), and the README's claim that Fast Serial
works today, which is wrong until step 7. A new page describes how to build a protocol file.

## Sources

- <https://c64-wiki.com/wiki/Fast_serial_bus_protocol>
- <https://github.com/mist64/cbmbus_doc> ("6 Fast Serial")
- <https://a1bert.kapsi.fi/Dev/burst/FD-bcis.txt> (burst commands and status bytes)
- <https://www.commodore-128.org/index.php?msg=3260> (fastload command from the C128's side)
- <https://www.devili.iki.fi/Computers/Commodore/C1571/firmware/fastutl.html> (1571 ROM source, the
  burst commands and their byte handshake)
- 1570/1571 and 1581 User's Guides, burst command chapters (not yet read in full; needed for steps 4, 5 and 8)
