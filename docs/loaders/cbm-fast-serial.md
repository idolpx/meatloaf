# CBM Fast Serial (C128 burst)

| | |
|---|---|
| **Status** | **Host side only, not yet tested with a real drive.** Meatloaf can read from and write to a 1571 or 1581 with `iec fast`. The device side (a C128 loading from Meatloaf) is not implemented. |
| **Family** | Fast bytes over SRQ (`IEC_FP_FAST_SERIAL`, id 0), and the burst commands `U0`. |
| **Source** | `lib/bus/iec/protocol/fastserial.h` (the protocol), `protocol/fastserial.cpp` (its IRAM image), `lib/bus/iec/iec_burst.h/.cpp` (the commands), `lib/bus/iec/IECHostFast.cpp` (the transactions), `lib/console/Commands/IECFastCommands.cpp` (`iec fast`). |
| **Tests** | `test/native/test_iec_fastserial` (the protocol against a simulated drive), `test/native/test_iec_burst`. |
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
- https://c64-wiki.com/wiki/Fast_serial_bus_protocol
- https://www.commodore-128.org/index.php?msg=3260
- https://github.com/mist64/cbmbus_doc ("6 Fast Serial.md")

## To confirm on a 1571 and a 1581

- the level of CLK when the burst handshake starts, and how long the first byte takes
- the change of direction before the status of a burst write
- the count of a file with one block
- that a 1581 wants bit 7 of the command for its 256-byte sectors
- that a burst write that ends without data writes nothing

## Not implemented

- the device side, for a C128 (needs one to test with); the README already lists CBM Fast Serial
  as available on every board, which is not true until this exists
- burst in `iec dump`, `iec write` and `iec copy`
- the other burst commands (format, inquire, query)
