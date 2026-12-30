#!/usr/bin/env python3
# Meatloaf - A Commodore 64/128 multi-device emulator
# https://github.com/idolpx/meatloaf
# Copyright(C) 2026 James Johnston
#
# Meatloaf is free software : you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# Meatloaf is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with Meatloaf. If not, see <http://www.gnu.org/licenses/>.
"""Start compiled Meatloaf firmware in an ESP32 emulator, without a board.

Usage: emulate.py [-e ENVIRONMENT] [FIRMWARE.zip]

Without either it lists the builds and the firmware zips it finds, to choose from.
The board's serial console is this terminal: press Enter when it asks to, and
Ctrl-A then X to quit. The firmware runs from a copy, so nothing it saves is kept.

The emulator has no Wi-Fi radio and no SD card on the SPI bus, so there is no
network, web server or /sd here. For those, build a special version for the
emulator with .claude/skills/esp32-emulator/scripts/emulator.py.
"""
import argparse
import hashlib
import re
import subprocess
import sys
import zipfile
from datetime import datetime
from pathlib import Path

REPO = Path(__file__).resolve().parent
sys.path.insert(0, str(REPO / ".claude/skills/esp32-emulator/scripts"))
import emulator  # noqa: E402

FLASH = emulator.WORK / "emulate.bin"
CHIPS = {0: "esp32", 9: "esp32s3"}

# The flash driver's settings with read mode QIO (5): two pointers to code or
# data, the two CS pins, then the mode
QIO_MODE = re.compile(rb"(?s)(?:..[\xc8-\xcf\xfa-\xff]\x3f\0{4}){2}(\x05)\0{19}")

# Machine code to replace in ESP32-S3 firmware: what it does, the compiled code,
# and the new code, which may be shorter. A .. matches any byte, or keeps it.

# There is no SPI bus behind the S3's registers, so a transfer never ends. With
# this the SD card start fails, as it does without a card
SPI_CODE = (
    ("waits for the SPI bus",            # spi_hal_usr_is_done()
     "364100 8802 c02000 28f8 202c04 1df0",
     "364100 8802 c02000 28f8 22a001"),  # movi a2, 1
)

# The USB port has no host here, so its driver gets to use the first UART
# (0x60000000: +0 data, +0x1c bytes waiting) and a host that is always connected
USB_CODE = (
    ("checks the USB connection",        # usb_serial_jtag_sof_tick_hook()
     "8829 0c2a a08810 0c1b 80b883",
     "8829 0c2a a08a20"),                # or a8, a10, a10
    ("counts the USB input",             # usb_serial_jtag_get_read_bytes_available()
     "366100 92a000 926103 25.... 16ca01 81.... 8808 cb21 fd02 0c0e dd0e",
     "366100 0c68 408801"                # a8 = 0x60000000
     "c02000 2878 202094 1df0"),         # return a8[0x1c] & 0x3ff
    ("reads the USB input",              # usb_serial_jtag_read_bytes(a2 buffer, a3, a4 ticks)
     "366100 0c09 9931 bca3 81.... 8808 dd03 cd04 b2c10c a22801 81.... e00800"
     "4d0a ac6a cb31 c831 bd0a 20a220 81.... e00800 81.... 8808 bd04 a818 81.... e00800",
     "366100 c60500 000000"              # j check
     "81.... 8808 dd03 0c1c b2c10c a22801 81.... e00800"  # wait: one tick for a USB byte
     "0c65 405501 c02000 9875 909094"    # check: a9 = 0x60000000[0x1c] & 0x3ff
     "cc59 8cc4 0b44 06f5ff"             # if none: return 0 if a4-- is 0, else j wait
     "9805 924200 0c12 1df0"             # a2[0] = a5[0], return 1
     "0c02 1df0"),
    ("writes the USB output",            # usb_serial_jtag_write_bytes(a2 buffer, a3 size, a4)
     "366100 7d02 80f240 808541 90f340 909541 908820 ac48 81.... e00800 b1.... 82....",
     "366100 0c68 408801 9d03"           # a8 = 0x60000000, a9 = size
     "9c29 c02000 a878 67faf7"           # next: until a9 is 0: wait while the UART is full
     "a20200 a908 1b22 0b99 46faff"      # a8[0] = *a2++, a9--, j next
     "2d03 1df0"),                       # return a3
)


def choose():
    """Ask which firmware to start, and return the environment or the zip."""
    config = REPO / "platformio.ini"
    current = config.exists() and re.search(r"^environment *= *([\w.-]+)",
                                            config.read_text(encoding="utf-8"), re.M)
    current = current and current[1]

    def newest_first(paths):
        return sorted(paths, key=lambda path: path.stat().st_mtime, reverse=True)

    builds = newest_first(REPO.glob(".pio/build/*/firmware.bin"))
    builds.sort(key=lambda path: path.parent.name != current)
    zips = newest_first(REPO.glob("firmware/*.zip"))
    choices = []
    for title, paths in (("Builds", builds), ("Firmware zips", zips)):
        if paths:
            print(f"{title}:")
        for path in paths:
            name = path.name if path in zips else path.parent.name
            date = datetime.fromtimestamp(path.stat().st_mtime).strftime("%Y-%m-%d %H:%M")
            note = "  (set in platformio.ini)" if name == current else ""
            choices.append((None, path) if path in zips else (name, None))
            print(f"  {len(choices):2}  {date}  {name}{note}")
    if not choices:
        print("Found no build in .pio/build and no zip in firmware.")
    while True:
        try:
            answer = input("Number, or path to a firmware zip (Enter quits): ").strip(" \"'")
        except (EOFError, KeyboardInterrupt):
            answer = ""
        if not answer:
            sys.exit("\nNothing started")
        if answer.isdecimal() and 0 < int(answer) <= len(choices):
            return choices[int(answer) - 1]
        path = Path(answer).expanduser()
        if path.is_file():
            return None, path
        print(f"There is no {answer}")


def from_build(env):
    """Return the files of the last build, by the name of their partition."""
    folder = REPO / ".pio/build" / env
    files = {}
    for part, name, target in (("bootloader", "bootloader.bin", ""),
                               ("partitions", "partitions.bin", ""),
                               ("main", "firmware.bin", ""),
                               ("storage", "littlefs.bin", " -t buildfs")):
        if not (folder / name).exists():
            sys.exit(f"{folder / name} is missing: run pio run -e {env}{target}")
        files[part] = (folder / name).read_bytes()
    return env, files


def from_zip(path):
    try:
        with zipfile.ZipFile(path) as archive:
            files = {Path(name).stem: archive.read(name) for name in archive.namelist()
                     if name.endswith(".bin")}
    except (OSError, zipfile.BadZipFile) as error:
        sys.exit(f"Cannot read {path}: {error}")
    for part in ("bootloader", "partitions", "main", "storage"):
        if part not in files:
            sys.exit(f"{path} is not a Meatloaf firmware zip: it has no {part}.bin")
    return Path(path).name, files


def replace_code(image, what, old, new):
    pattern = b"".join(b"." if byte == ".." else re.escape(bytes.fromhex(byte))
                       for byte in re.findall("..", old.replace(" ", "")))
    found = list(re.finditer(b"(?s)" + pattern, image))
    if len(found) != 1:
        sys.exit(f"Cannot tell where this firmware {what}")
    for pos, byte in enumerate(re.findall("..", new.replace(" ", "")), found[0].start()):
        if byte != "..":
            image[pos] = int(byte, 16)


def adapt(firmware, chip):
    """Change what the emulator cannot run."""
    image = bytearray(firmware)
    if chip == "esp32s3":
        usb = b"/dev/usbserjtag" in firmware
        for code in SPI_CODE + (USB_CODE if usb else ()):
            replace_code(image, *code)

    # Flash read in QIO mode returns wrong data
    modes = list(QIO_MODE.finditer(image))
    if len(modes) > 1:
        sys.exit("Cannot tell where this firmware keeps its flash mode")
    if modes:  # None: it was built for DIO
        image[modes[0].start(1)] = 3

    # The boot loader checks a checksum over the segments and a SHA-256 of it all
    checksum = 0xEF
    pos = 24
    for _ in range(image[1]):
        size = int.from_bytes(image[pos + 4:pos + 8], "little")
        for byte in image[pos + 8:pos + 8 + size]:
            checksum ^= byte
        pos += 8 + size
    end = pos | 15
    image[end] = checksum
    if image[23]:
        image[end + 1:end + 33] = hashlib.sha256(image[:end + 1]).digest()
    return image


def make_flash(files):
    """Write the flash image and return the chip it is for."""
    firmware = files["main"]
    if firmware[:1] != b"\xe9" or firmware[12] not in CHIPS:
        sys.exit("This is not ESP32 or ESP32-S3 firmware")
    chip = CHIPS[firmware[12]]
    if b"/dev/cdcacm" in firmware:
        sys.exit("This board's console is its USB OTG port, which the emulator does not have")
    files["main"] = adapt(firmware, chip)
    # Starting the radio crashes in the emulator
    files["storage"], found = re.subn(rb"(\[WiFi\]\r?\nenabled=)1", rb"\g<1>0",
                                      files["storage"])
    if not found:
        print("Warning: found no Wi-Fi setting to switch off; the firmware may crash at startup")

    image = bytearray(b"\xff" * (1024 * 1024 << (firmware[3] >> 4)))
    offsets = {"bootloader": 0x1000 if chip == "esp32" else 0, "partitions": 0x8000}
    table = files["partitions"]
    for pos in range(0, len(table), 32):
        if table[pos:pos + 2] == b"\xaa\x50":
            label = table[pos + 12:pos + 28].rstrip(b"\0").decode()
            offsets[label] = int.from_bytes(table[pos + 4:pos + 8], "little")
    for part, data in files.items():
        if part in offsets:
            image[offsets[part]:offsets[part] + len(data)] = data
    FLASH.write_bytes(image)
    return chip


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("zip", nargs="?", help="firmware zip")
    parser.add_argument("-e", "--environment", help="take the last build of this environment")
    args = parser.parse_args()
    if args.zip and args.environment:
        parser.error("give a zip or an environment, not both")

    env, path = args.environment, args.zip
    if not env and not path:
        env, path = choose()
    name, files = from_build(env) if env else from_zip(path)
    emulator.get_qemu()
    chip = make_flash(files)
    delay = "about two minutes" if chip == "esp32" else "a few seconds"
    print(f"Starting {name} ({chip}). The console is ready in {delay}.\n"
          "No network and no SD card. Ctrl-A then X quits.", flush=True)
    psram = emulator.PSRAM[chip]
    if b"quad_psram" in files["main"]:
        psram = psram[:2]
    sys.exit(subprocess.run(
        [emulator.QEMU, "-display", "none", "-no-reboot", "-machine", chip, *psram,
         "-drive", f"file={FLASH},if=mtd,format=raw", "-nic", "none",
         "-global", f"driver=timer.{chip}.timg,property=wdt_disable,value=true",
         "-serial", "mon:stdio"]).returncode)


if __name__ == "__main__":
    main()
