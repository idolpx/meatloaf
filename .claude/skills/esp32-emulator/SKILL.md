---
name: esp32-emulator
description: Use when Meatloaf firmware has to be run or tested and no ESP32 board is connected. Covers testing without hardware, checking a change in the cloud or on a computer with no serial port, boot loops, crashes and backtraces, task stack or internal heap measurements, console commands, the web server and WebDAV, disk images on flash or SD, "QEMU", "emulator", "no board". Not for the IEC bus, Wi-Fi, displays, LEDs or speed; those need a real board.
---

# Running Meatloaf in the ESP32 emulator

Builds the firmware from the working tree, uncommitted changes included, and boots it in
Espressif's QEMU with flash, PSRAM and a 256 MB SD card, as an ESP32 or an ESP32-S3. The build
happens in a copy under `.emulator/`, with a few edits only the emulator needs; the working
tree is never changed.

An emulator run is not a board run. Say "tested in the emulator", never "hardware-verified".

## What it can answer

| Works like the board | Does not |
|---|---|
| Boot, crashes, backtraces, exception text | C64 / IEC bus, fast loaders: nothing is on the bus |
| Serial console and TCP console | Wi-Fi: it is replaced by a wired network |
| Web server, WebDAV, WebSocket | Speed and timing: never quote a KB/s from here |
| Flash (LittleFS) and SD card files, disk images, archives | The SPI SD card driver: the card is on SDMMC |
| Drive DOS commands, through `use` and `exec` | LED strip: a send never completes; displays |
| Stack use per task, heap use and leaks | Bluetooth, mDNS and SSDP discovery, buttons |
| Outgoing connections; this computer is `10.0.2.2` | Connections to the board on other ports |
| PSRAM | HIMEM: files cached there go to PSRAM instead |

Pure logic in `lib/meatloaf` is faster to test with the native suites (`pio test -e native`).

## Once per computer

Linux (x86_64, ARM64) and macOS. Needs PlatformIO and `mkfs.fat`; on Linux also libslirp:

```sh
apt-get update && apt-get install -y dosfstools libslirp0      # macOS: brew install dosfstools
python3 .claude/skills/esp32-emulator/scripts/emulator.py setup
```

If `pio` is not on the PATH, set `PIO=/path/to/pio` for `build`. Without PlatformIO:

```sh
python3 -m venv ~/pio && ~/pio/bin/pip install platformio intelhex
export PIO=~/pio/bin/pio
```

## The loop

```sh
E="python3 .claude/skills/esp32-emulator/scripts/emulator.py"
$E stop; $E build && $E start      # build log: .emulator/build.log
$E send "meminfo"
$E send "ls /sd"
$E stop
```

| Command | Does |
|---|---|
| `setup` | Downloads QEMU (checksum checked) and makes the SD card image |
| `build [--env BOARD]` | Builds firmware and file system for one of the boards below |
| `start [--wait 180]` | Boots, returns when the console, web server and TCP console are up |
| `send "CMD" [--wait 2]` | Types a console command, prints the answer up to the next prompt |
| `status`, `stop` | Is it running; switch it off |

| Board | Chip | Flash | PSRAM |
|---|---|---|---|
| `fujiloaf-rev0` (default), `lolin-d32-pro` | ESP32 | 16 MB | 4 MB |
| `esp32-s3-devkitc-1` | ESP32-S3 | 8 MB | 8 MB |

Pick the S3 for code that depends on the chip. Its USB console is moved to the serial port, so the
USB port itself is not tested, and code for an ESP32 only (HIMEM) is not in its firmware.

- Web and WebDAV: `http://127.0.0.1:18080/` (add `--noproxy 127.0.0.1` to `curl` behind a
  proxy)
- TCP console: port 18230
- Everything the board printed since `start`: `.emulator/serial.log`

The first build takes 5 to 10 minutes, later ones about 2. Run it in the background when the
shell has a time limit. The first start after a build takes about a minute, later ones 10
seconds.

`build` writes a new flash image, so settings and files saved to flash are gone after it. The
SD card keeps its files until `.emulator/sd.img` is deleted and `setup` run again.

## Recipes

Put a file on the card and read it back (1 MB takes about 40 seconds):

```sh
curl --noproxy 127.0.0.1 -T game.d64 http://127.0.0.1:18080/sd/game.d64
curl --noproxy 127.0.0.1 -o back.d64 http://127.0.0.1:18080/sd/game.d64 && cmp game.d64 back.d64
```

Use drive 8 as a C64 would. DOS commands are typed in lowercase:

```sh
$E send "use 8"
$E send "cd /sd"
$E send "exec md:new.d64" --wait 10    # creates the image
$E send "cd new.d64"
$E send "exec n0:test,ab" --wait 10    # formats the image the drive is in
$E send "open 2 hello,s,w"; $E send "write 2 some text"; $E send "close 2"
$E send "ls"; $E send "cat hello"
```

Read from a server on this computer (`python3 -m http.server`, port 8000):

```sh
$E send "cd http://10.0.2.2:8000/game.d64"; $E send "ls" --wait 12
```

Stack and heap: `$E send ps` (HWM is the least stack a task ever had free, in bytes) and
`$E send meminfo`, before and after the thing being measured. The numbers include debug builds'
extra use and leave out what Wi-Fi takes (about 70 KB of internal memory), so compare two
emulator runs with each other, not with a board.

A crash or `reboot` ends the emulator, and `send` and `start` say so. The backtrace is at the
end of `.emulator/serial.log`; `start` boots again. Decode it with the toolchain PlatformIO
installed:

```sh
~/.platformio/packages/toolchain-xtensa-esp-elf/bin/xtensa-esp32-elf-addr2line -pfiaC \
    -e .emulator/tree/.pio/build/fujiloaf-rev0/firmware.elf 0x400d1234 0x400d5678
```

On the S3 it is `xtensa-esp32s3-elf-addr2line`, and the board's folder in the path. Run it before
the next build, which replaces the ELF file.

## Common mistakes

- **Testing old firmware.** `start` boots the last successful build. After an edit: `stop`,
  `build`, `start`.
- **Taking normal emulator output for a fault.** These lines are always there: `add mac address
  to filter not supported`, `Failed to add multicast filter`, `gpio_install_isr_service ...
  already installed`, `BUTTON_A: LONG PRESS`, `BUTTON_C: LONG PRESS`.
- **Taking slowness for a hang.** Files on flash read at under 1 KB/s here, so a web page takes
  about 15 seconds. Put test files on `/sd` and give `curl` a long time limit.
- **Ignoring `Flash files left out` from `build`.** The file system tool skips the rest of a folder
  at the first name over 32 characters, so those files are missing on flash.
- **Using `wifi` console commands.** The Wi-Fi driver is not started, so they can crash.
- **`The firmware changed; update EDITS in emulator.py`.** A file the emulator edits was
  changed in the repo. Fix that entry of `EDITS` at the top of `scripts/emulator.py`; do not
  work around it in `.emulator/tree`.
- **Editing `.emulator/tree`.** The next build overwrites it.
- **Calling a bus, timing, Wi-Fi or LED change tested.** Say what still needs a board.
