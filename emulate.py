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

Without a zip it takes the last build of the environment set in platformio.ini.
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
from pathlib import Path

REPO = Path(__file__).resolve().parent
sys.path.insert(0, str(REPO / ".claude/skills/esp32-emulator/scripts"))
import emulator  # noqa: E402

FLASH = emulator.WORK / "emulate.bin"
CHIPS = {0: "esp32", 9: "esp32s3"}

# The flash driver's settings with read mode QIO (5): two pointers to code or
# data, the two CS pins, then the mode
QIO_MODE = re.compile(rb"(?s)(?:..[\xc8-\xcf\xfa-\xff]\x3f\0{4}){2}(\x05)\0{19}")

# The S3's spi_hal_usr_is_done(): is the transfer on the SPI bus finished? Then
# the instruction that reads the answer, and one that says yes instead
SPI_DONE = bytes.fromhex("364100 8802 c02000 28f8 202c04 1df0")
SPI_ANSWER = bytes.fromhex("202c04")
SPI_YES = bytes.fromhex("22a001")


def from_build(env):
    """Return the files of the last build, by the name of their partition."""
    if not env:
        config = REPO / "platformio.ini"
        found = config.exists() and re.search(r"^environment *= *([\w.-]+)",
                                              config.read_text(encoding="utf-8"), re.M)
        if not found:
            sys.exit("No environment is set in platformio.ini: use -e, or give a firmware zip")
        env = found[1]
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


def adapt(firmware, chip):
    """Change the two things in the firmware that the emulator cannot run."""
    image = bytearray(firmware)
    if chip == "esp32s3":
        # There is no SPI bus behind the S3's registers, so a transfer never ends.
        # With this the SD card start fails, as it does without a card
        if image.count(SPI_DONE) != 1:
            sys.exit("Cannot tell where this firmware waits for the SPI bus")
        image[:] = image.replace(SPI_DONE, SPI_DONE.replace(SPI_ANSWER, SPI_YES))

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
    if b"/dev/usbserjtag" in firmware or b"/dev/cdcacm" in firmware:
        sys.exit("This board's console is its USB port, which the emulator does not have.\n"
                 "Use a special build instead, see emulator.py in .claude/skills/esp32-emulator")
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
    parser.add_argument("zip", nargs="?", help="firmware zip; default: the last build")
    parser.add_argument("-e", "--environment", help="take the last build of this environment")
    args = parser.parse_args()
    if args.zip and args.environment:
        parser.error("give a zip or an environment, not both")

    name, files = from_zip(args.zip) if args.zip else from_build(args.environment)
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
