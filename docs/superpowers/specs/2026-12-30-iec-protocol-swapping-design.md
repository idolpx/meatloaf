# Swappable IEC protocols and CBM Fast Serial

Status: draft for approval. Nothing is built yet.

Items marked **[decided]** were decided by the project owner. Items marked **[proposed]** are
calls made while writing this design and can be corrected on review.

## Why

On the original ESP32 (WROVER and WROOM boards) executable internal RAM (IRAM) is 131,072 bytes, and
the last recorded lolin-d32-pro build had 152 bytes left. Every IEC protocol keeps its timed code in
IRAM permanently, about 100 functions in 33 files, although only one protocol can be active at a
time. A new protocol does not fit, and an ESP-IDF update can break the build.

The code also has no common shape for a protocol: `IECBusHandler` declares every protocol's methods,
`task()` and `handleFastLoadProtocols()` choose between them with `if` chains, and standard serial is
part of `IECBusHandler.cpp`.

## Goals

1. Reserve one region of IRAM for the current protocol and load that protocol's timed code into it
   when the protocol is detected. **[decided]**
2. One interface for every protocol, so switching is one operation. **[decided]**
3. A header for each protocol, with its functions declared there. **[decided]**
4. Standard IEC serial in its own protocol file, as the default protocol. **[decided]**
5. CBM Fast Serial: fast bytes over SRQ first, then the `U0` burst file load. **[decided]**

## Non-goals

- Burst sector read, write, format, query and the other burst commands. They answer 74, as today.
  **[decided]**
- Changing how loaders are detected (upload CRCs, signature matcher, JiffyDOS under ATN).
- Rewriting or retuning existing timed code.
- Loading protocols from SD or flash files, or adding protocols without a firmware build.
- New loaders. WiC64 and the userport are unaffected.

## Anti-goals

These would make the work a failure even if it runs:

- A standard or JiffyDOS transfer that is less reliable or measurably slower than before.
- A timed loop that reads flash, directly or through a virtual call, table or string.
- A build that links although a protocol does not fit, or although it calls code that is not loaded.

## Constraints

- **Test hardware.** No C128 is available. A real 1571 and 1581 are, for the host side of Fast
  Serial. Whether a second Meatloaf board is available is not known.
- **IRAM writes on the original ESP32** must be aligned 32-bit words. The code's literals must be
  copied with it, and the instruction stream synchronised after the copy.
- **ESP32-S3 and C3 boards** lock executable memory (`MEMPROT_FEATURE` and its lock are on in all 20
  of their sdkconfigs), so code cannot be copied there.
- **The image builder places code by its run address.** In esptool 4.8.1 (`bin_image.py`) several
  sections with the same run address cannot go into the app image as they are, so the build needs an
  extra step.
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
- the parallel port's interrupt handler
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
| parallel | `parallel.cpp` (except its interrupt handler), DolphinDOS, SpeedDOS |
| one each | Epyx, FC3, FC3 old freezer, AR6, Hypra-Load, Turbodisk, DreamLoad, GI Joe, Nippon, MMZak, Nostalgia, NEC IFFL, BKSLoad, Sam's Journey, Transwarp, Ultraboot |

The groups come from the calls in today's code: these files share timed routines, and no other
protocol file calls another's. **[proposed]**: if one image is much larger than the rest and sets the
region's size, the builder may split it, or keep that protocol out of the overlay.

### The region

- Its size is the largest image, worked out by the build.
- Each image is stored in flash and copied as aligned 32-bit words.
- The build fails if an image does not fit the region, if an image calls or reads another image, or
  if resident code calls into the region other than through the interface below.
- On the ESP32-S3 and C3 all the images are linked permanently in IRAM and the copy does nothing.
  They use the same interface. **[proposed]** Which of the two a build uses follows from the chip's
  linker setup, not from board macros in protocol code.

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
2. A switch happens only between bytes, on the bus task, while Meatloaf holds the bus in a state in
   which the computer must wait. It never happens inside timed code.
3. JiffyDOS, detected under ATN, is loaded before Meatloaf lets the computer continue after ATN. If
   the next ATN sequence does not use JiffyDOS, standard serial is loaded at the same point.
4. An uploaded loader is loaded before `startFastLoader()` lets the session begin.
5. Host mode loads its image after it takes the bus, and standard serial is loaded before the bus is
   given back.
6. The ATN interrupt may fire during a copy. It uses resident code only, so it is safe, but nothing
   may enter the region until the copy is complete.

If a loader's image cannot be made current, `startFastLoader()` returns false, as it does for an
unimplemented loader, and the computer falls back to standard serial.

### First step: a proof

Before any other protocol moves, build the region with standard and JiffyDOS only, on an original
ESP32, and measure the copy time and the time available between detection and the first byte. The
limits are the bus's own: `handleATNSequence()` already holds CLK low for 80 us before the first byte
of a turn-around, and a listener must answer ATN within 1 ms.

**Fallback [decided]:** if the copy does not fit in that time with margin, standard and JiffyDOS stay
resident together and only the other protocols swap.

If the overlay itself cannot be built reliably with PlatformIO's ESP-IDF builder, stop and report,
rather than switch to approach B.

### Fast Serial: bytes

All of this section is **[proposed]**, apart from the scope and "off by default".

**Detection.** A C128 clocks 8 pulses on SRQ before it asserts ATN. The ESP32's pulse counter counts
them in hardware, with no interrupt. At ATN the count is read and cleared: 8 or more means that the
computer can do fast serial. The capability is forgotten on UNTALK, UNLISTEN, RESET or an error. A
C64 never sends the pulses and sees no change.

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

**SRQ progress pulses** pause while Fast Serial is current.

**Turning it on.** Off by default until it has run on a C128. **[decided]** `ES+` and `ES-` on the
command channel switch it for a drive, like `EJ+` for JiffyDOS. It lasts as long as the `EJ` setting
does. A board with no SRQ pin in its pin map answers 31.

### Fast Serial: burst load

Second step, after fast bytes work.

The command is `U0`, a byte whose low five bits are `$1F`, then the file name. Bit 7 allows files
that are not programs. It works for any file Meatloaf can open, not only disk images. It is accepted
only when Fast Serial is on and the computer has announced it. Otherwise it answers 74, as now.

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

**To confirm before writing the device side:** the exact CLK handshake, the timing after the command,
and the one-block length. The sources describe the format but not all of the handshake. The real 1571
and 1581 answer it: the host test below loads a file from them, and the capture shows what they do.

### Fast Serial: host test

**[proposed]**, and easy to leave out. `iec fast <id> <file>` reads a file from a drive with fast
bytes, then with burst load, and compares both with a standard read. It is a test command.
`iec dump`, `iec write` and `iec copy` do not use Fast Serial.

- Against the 1571 and 1581 it proves the host side and settles the burst handshake.
- Against a second Meatloaf board it then exercises the device side. **This depends on a second
  board.** Without one, the device side is checked by native tests of the burst format and by
  comparing captures, not by a live transfer.

Neither replaces a C128. The default changes only after a run on one.

## Order of work

Each step leaves the firmware working and can be merged on its own.

1. The proof: region, build step, standard and JiffyDOS.
2. The interface, the per-protocol headers, and standard serial in its own file.
3. The remaining protocols moved into images, a group at a time.
4. The host test for Fast Serial, against the 1571 and 1581.
5. Fast Serial bytes, device side.
6. Burst load, device side.

## Testing

- **Build:** one original ESP32 (lolin-d32-pro) and one S3 (esp32-s3-devkitc-1) for every step, with
  IRAM use recorded before and after. The oversize and cross-image checks are each shown to fail on a
  deliberate mistake.
- **Moved code:** each moved function's disassembly is compared before and after. Only addresses may
  differ.
- **Emulator:** boot, and load every image in turn, checking the region against flash. It cannot
  check bus timing.
- **Native tests:** choice of protocol for each detection result, the return to standard after every
  kind of session end, and the burst block format, including empty, one-block and exact-multiple
  files.
- **On a board:** standard and JiffyDOS loads and saves, switching between the two, RESET during a
  loader session, and `iec dump` and `iec write` compared by checksum with earlier results. Loaders
  that were verified on hardware before are run again after they move. Loaders that never were stay
  marked as unverified.

## Success

- The IRAM recovered on lolin-d32-pro is measured and reported. A rough expectation is everything the
  protocols use today, less the largest image and the copy function.
- A new protocol costs no IRAM unless it is larger than the region.
- Every board that builds today still builds.
- Results that were verified on hardware are the same after the move.

## Left to the builder

- How the linker script is changed under PlatformIO, and how the images reach flash.
- The interface's exact names and signatures, and how protocol code reaches the pins.
- The exact point in each path where the switch is made, within the rules above.
- Which files move together in step 3.

## Documents to update

`AGENTS.md` (IRAM notes), `docs/loaders/README.md`, `docs/loaders/cbm-fast-serial.md`,
`docs/iec-host.md` (the test command), and the README's claim that Fast Serial works today, which is
wrong until step 6.

## Sources

- <https://c64-wiki.com/wiki/Fast_serial_bus_protocol>
- <https://github.com/mist64/cbmbus_doc> ("6 Fast Serial")
- <https://a1bert.kapsi.fi/Dev/burst/FD-bcis.txt> (burst commands and status bytes)
- <https://www.commodore-128.org/index.php?msg=3260> (fastload command from the C128's side)
