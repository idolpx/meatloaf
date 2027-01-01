# CBM Fast Serial (C128 burst)

| | |
|---|---|
| **Status** | **Not yet tested with a real drive or a C128.** As the host, Meatloaf can read from and write to a 1571 or 1581 with `iec fast`. As a drive it takes and sends fast bytes for a C128; that is off until `ES+`. Of the burst commands it knows only the utility commands, `U0>`. |
| **Family** | Fast bytes over SRQ (`IEC_FP_FAST_SERIAL`, id 0), and the burst commands `U0`. |
| **Source** | `lib/bus/iec/protocol/fastserial.h` (the protocol), `protocol/fastserial.cpp` (its IRAM image), `protocol/fastserial_device.h/.cpp` (the drive side), `protocol/fastserial_pins.h`, `lib/bus/iec/iec_burst.h/.cpp` (the commands), `lib/bus/iec/IECHostFast.cpp` (the transactions), `lib/console/Commands/IECFastCommands.cpp` (`iec fast`). |
| **Tests** | `test/native/test_iec_fastserial` (the protocol against a simulated drive), `test/native/test_iec_fastserial_device` (the drive side against a simulated C128), `test/native/test_iec_burst`. |
| **Design** | `docs/superpowers/specs/2026-12-30-iec-protocol-swapping-design.md` |

It needs a board with an SRQ line that Meatloaf can drive and read.

## The commands

`iec fast` is a test. It uses standard bytes, not JiffyDOS, for its reference read.

- `iec fast <id> <file>` reads the file with standard bytes, then with fast bytes, then with
  burst load, prints the time of each and compares them.
- `iec fast <id>` reads track 1 with `U1`, with one burst command per sector and with one command
  for the whole track, and compares them. On a 1571 it sets the sector step of burst commands to
  5; the drive keeps that until it is reset.
- `iec fast <id> write` is for a scratch disk. After a 5 s countdown it starts a burst write of
  block 1/0 and ends it without data, checks that the block did not change, writes a pattern,
  checks it with `U1`, and puts the original block back with `U2`.

A drive that does not answer to Fast Serial is named as such, and a file test then stops after the
standard read. A failure prints how many bytes came, how long the first took, the last burst
status and the line levels.

## The protocol

**A fast byte.** Data on DATA, clock on SRQ, highest bit first. The receiver samples DATA when SRQ
rises. A C128 takes about 10 us for a bit, a 1571 about 7 us.

**Asking for it.** The host sends eight clocks on SRQ before ATN. That holds until UNTALK or
UNLISTEN. Bytes under ATN are always standard bytes. A fast listener answers with eight clocks of
its own when the host releases CLK, before it releases DATA. A fast talker sends the bytes of a
file over SRQ with CLK held low; if it releases CLK, the byte is a standard one.

**Burst read.** After the command and UNLISTEN the host changes CLK each time it wants a byte.
Each sector is a status byte and, if that is good, 256 data bytes.

**Burst write.** The drive changes CLK each time it wants a byte. After the 256 bytes the host
pulls CLK low to say that it now listens, takes the status byte and releases CLK.

**Burst load (`U0` $9F, name).** Blocks of a status byte and 254 data bytes. Status $1F marks the
last block, and a count follows it. When the file has only one block, the count is two too small;
the code asks for the two extra bytes and goes by the count if they do not come.

**Errors in timing.** A byte whose sample came too late counts as failed, never as good. The burst
commands themselves go out as standard bytes; when one of those was late, the command is ended
before any data, because the drive may have understood another one.

Sources:

- https://www.devili.iki.fi/Computers/Commodore/C1571/firmware/fastutl.html
- https://a1bert.kapsi.fi/Dev/burst/FD-bcis.txt
- https://c64os.com/post/sd2iecdocumentation (the device number with `U0>`)
- https://c64-wiki.com/wiki/Fast_serial_bus_protocol
- https://www.commodore-128.org/index.php?msg=3260
- https://github.com/mist64/cbmbus_doc ("6 Fast Serial.md")

## As a drive for a C128

`ES+` on the command channel switches it on for that drive, `ES-` off. It is off by default. It
lasts until the board restarts. `ES+` answers 31 on a board whose SRQ line is missing, is shared
with the parallel cable (lolin-d32-pro with `ENABLE_PARALLEL`), or that has no pulse counter.

The pulse counter of the ESP32 counts the clocks on SRQ. Eight or more shortly before ATN mean a fast
computer. Its drive then answers with eight clocks at the first byte it is sent, and sends its own
bytes on SRQ. It takes each byte in either form. UNTALK, UNLISTEN, RESET or a failed byte ends it.
A computer that says nothing gets standard bytes, and JiffyDOS wins if both were seen.

While a computer is fast, SRQ carries only its bytes: `sendSRQ()` waits until the transfer is
over, `sendSRQByte()` (progress of disk commands, `iec send`) is refused.

### Utility commands: `U0>`

They use the ordinary command channel, so they work from any computer, with or without `ES+`, and
with VDrive on or off.

| Command | What Meatloaf does |
|---|---|
| `"U0>"+CHR$(n)`, n from 4 to 30 | The drive answers to device number n until the next bus RESET. The saved settings keep the old number. 74 when another active device of Meatloaf has the number; an inactive one takes the old number. |
| `U0>B0`, `U0>B1` | `B0` turns Fast Serial off until RESET, `UJ` or `I`. `B1` turns it back on, and answers 74 when `ES+` was not given. |
| `U0>M0`, `M1`, `H0`, `H1`, `V0`, `V1`, `U0>T` | Mode, head, verify, ROM test: answers 00 and does nothing. |
| `"U0>R"+CHR$(n)`, also `S` and `I` | Retries, interleave, cache delay: answers 00 and does nothing. |
| `U0>MR`, `U0>MW` | 74, because the memory goes by burst. |

A wrong argument answers 30. Meatloaf does not check whether a real drive on the bus already has the
new device number. Every other burst command answers 74.

## To confirm on a C128

- that the clocks come within 1 ms before ATN, and that eight is the number
- that the answer comes at the right moment, and that the C128 notices it
- the 40 us between CLK low and the first bit of a byte sent, and the speed of 7 us a bit
- that the last byte from a C128 comes in standard form

## To confirm on a 1571 and a 1581

- the level of CLK when the burst handshake starts, and how long the first byte takes
- the change of direction before the status of a burst write
- the count of a file with one block
- that a 1581 wants bit 7 of the command for its 256-byte sectors
- that a burst write that ends without data writes nothing

## Not implemented

- burst commands as a drive, `U0` file load first: they wait for a look at a real 1571 and 1581
- burst in `iec dump`, `iec write` and `iec copy`
- the other burst commands as a drive: read, write, inquire, query, format, interleave, status and
  track cache. The last four send no data by burst, but they only matter to a program that also
  reads or writes that way.
