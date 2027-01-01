# Protocol files

A fast loader can come from a file on flash or on the SD card, so it can be added or changed without
building and flashing the firmware. The file is read when the computer starts that loader, checked,
and copied into the IRAM region that all protocols share (see [README.md](README.md)).

Two loaders are there as files:

| file | loader | in the firmware too |
|---|---|---|
| `nostalgia.cpp` | Nostalgia | yes, the file replaces it |
| `covertbitops.cpp` | [Covert Bitops Loadersystem V3](https://github.com/cadaver/c64loader), also in [c64gameframework](https://github.com/cadaver/c64gameframework) | no, only the file knows it |

Status, 2027-01-01: both are recognized, loaded and started in the emulator, and both transfer files to
a simulated computer. No protocol file has been used with a real computer yet.

`covertbitops.cpp` loads files but does not save: what the computer saves is taken and dropped. It finds
the directory of a D64 or D71 (track 18), not of a D81. Games that changed the loader have another CRC
and need a row of their own.

## Using one

On the **serial** console (not over the network):

```
iec protocol add /sd/nostalgia.mlp
iec protocol
iec protocol remove nostalgia
```

- Up to four files. They stay added after a restart. Adding one with the same name replaces it.
- An added file comes before the loader that the firmware has for the same upload. If the file is
  missing, damaged or changed, the log says so and the loader in the firmware runs. If the firmware has
  none, the drive goes on as with any unknown loader.
- Turning a loader off (`E-...`) also turns off a file for the same upload.
- **A protocol file is machine code with full control of the board. Add only files you trust.** Because
  files can be written over the network, the firmware keeps the SHA-256 of what you added and refuses
  the file when it has changed. Add it again after you have replaced it.
- If the firmware crashes while a file runs, that file is not used again until you add it again.
- It needs an ESP32 or ESP32-S3 with `EXTRA_FASTLOADERS`. PSRAM is not needed.

## Building one

```
python3 tools/iec_protocols/build.py tools/iec_protocols/nostalgia.cpp --chip esp32 --out nostalgia.mlp
```

`--chip` is `esp32` or `esp32s3`; each needs its own file. The compiler is the one PlatformIO has
installed. The file is made for the address of the shared region, which is the same in every build so
far. With `--elf .pio/build/<board>/firmware.elf` it is taken from your build. A file for another
address is refused, not run.

## Writing one

`tools/iec_protocols/nostalgia.cpp` is the short example, `covertbitops.cpp` the one for a loader that the
firmware does not have. `lib/bus/iec/iec_protocol.h` is all that a file and
the firmware share. A source has two parts:

- `info`: the name, up to four rows that say how the loader is recognized (the CRC of the upload and
  the address it is started at; the firmware logs both for an unknown loader as
  `M-E address[...] crc[...]`), and the lines to hold.
- `run()`: the whole session. It gets the bus lines, a 256-byte buffer, and functions to read sectors,
  find the last opened file, look at RESET, and switch interrupts.

To add a loader that the firmware does not have, load something with it once. The drive logs the address
and the CRC of the upload; they are the row for `info`. No firmware change is needed.

Rules:

- **The computer must be kept waiting while the file is read**: 10 to 30 ms, up to 90 ms during an
  upload to the SD card. `hold` names the line that means "busy" in that protocol, and the firmware
  pulls it as soon as the loader is recognized. A loader without such a line cannot come from a file.
- Only code, at most 4096 bytes. IRAM cannot be read by the byte, so no constant arrays, strings or
  static variables; keep data on the stack. `build.py` refuses a source that has them.
- Switch interrupts off only around a byte, and on again at least every `maxOffUs`, or the watchdog
  restarts the board. Read sectors with interrupts on: flash and SD need them.
- Return when RESET is low or the computer has gone. The firmware then releases both lines and looks at
  ATN.
- A change to `iec_protocol.h` that moves or changes a field needs a new `IEC_PROTOCOL_INTERFACE`. Files
  for the old one are then refused.

Not possible yet: writing sectors, opening files by name, and taking the bus from the other drives.

`test/native/test_protocol_files` and `test/native/test_protocol_covertbitops` each run a source against a
simulated computer, without a board.
