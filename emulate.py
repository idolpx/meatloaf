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

Usage: emulate.py [--build] [-e ENVIRONMENT] [FIRMWARE.zip]

Without any of them it lists the builds and the firmware zips it finds, to choose from.
The board's serial console is this terminal: press Enter when it asks to, and
Ctrl-A then X to quit.

The emulator has no Wi-Fi radio and no SD card on the SPI bus, so firmware made for
a board has no network, web server or /sd here. It runs from a copy, so nothing it
saves is kept.

--build makes firmware for the emulator from this folder, which does have a network
and an SD card, and starts it. Its flash is kept until the next build, its SD card
until .emulator/sd.img is deleted.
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


def current_environment():
    config = REPO / "platformio.ini"
    found = config.exists() and re.search(r"^environment *= *([\w.-]+)",
                                          config.read_text(encoding="utf-8"), re.M)
    return found[1] if found else None


def board_to_build():
    """Return the environment set in platformio.ini, or a board with the same chip."""
    current = current_environment()
    if current in emulator.BOARDS:
        return current
    settings = REPO / f"sdkconfig.{current}"
    s3 = settings.exists() and 'CONFIG_IDF_TARGET="esp32s3"' in settings.read_text(encoding="utf-8")
    return "esp32-s3-devkitc-1" if s3 else "fujiloaf-rev0"


def choose():
    """Ask what to start, and return it as the options that main() takes."""
    current = current_environment()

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
            choices.append({"zip": path} if path in zips else {"environment": name})
            print(f"  {len(choices):2}  {date}  {name}{note}")
    print("Firmware for the emulator, with network and SD card:")
    if emulator.FLASH.exists() and emulator.BUILT.exists():
        date = datetime.fromtimestamp(emulator.FLASH.stat().st_mtime).strftime("%Y-%m-%d %H:%M")
        choices.append({"built": True})
        print(f"  {len(choices):2}  {date}  {emulator.BUILT.read_text()}")
    choices.append({"build": True})
    print(f"  {len(choices):2}  Build {board_to_build()} from this folder now")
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
            return {"zip": path}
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


def run(command):
    sys.exit(subprocess.run([*command, "-serial", "mon:stdio"]).returncode)


def run_emulator_build(env):
    """Build the firmware for the emulator if env is given, and start the last build."""
    if emulator.running():
        sys.exit("The emulator is running in the background: stop it with emulator.py stop")
    emulator.get_qemu()
    emulator.make_card()
    if env:
        print("The first build takes 10 minutes or more, later ones a few minutes.")
        emulator.build(env)
    print(f"Starting {emulator.BUILT.read_text()}. The console is ready in a minute or two.\n"
          f"Web and WebDAV: http://127.0.0.1:{emulator.WEB_PORT}/  "
          f"TCP console: port {emulator.CONSOLE_PORT}  Ctrl-A then X quits.", flush=True)
    run(emulator.qemu_command())


def main():
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("zip", nargs="?", help="firmware zip")
    parser.add_argument("-e", "--environment", help="take the last build of this environment")
    parser.add_argument("-b", "--build", action="store_true",
                        help="build firmware for the emulator, with network and SD card: "
                             + ", ".join(emulator.BOARDS))
    parser.set_defaults(built=False)
    args = parser.parse_args()
    if args.zip and (args.environment or args.build):
        parser.error("-e and --build do not go with a zip")
    if not (args.zip or args.environment or args.build):
        vars(args).update(choose())
    env = args.environment
    if args.build:
        env = env or board_to_build()
        if env not in emulator.BOARDS:
            parser.error("--build can only make " + ", ".join(emulator.BOARDS))
    if args.build or args.built:
        run_emulator_build(env)

    name, files = from_build(env) if env else from_zip(args.zip)
    emulator.get_qemu()
    chip = make_flash(files)
    delay = "about two minutes" if chip == "esp32" else "a few seconds"
    print(f"Starting {name} ({chip}). The console is ready in {delay}.\n"
          "No network and no SD card. Ctrl-A then X quits.", flush=True)
    psram = emulator.PSRAM[chip]
    if b"quad_psram" in files["main"]:
        psram = psram[:2]
    run([emulator.QEMU, "-display", "none", "-no-reboot", "-machine", chip, *psram,
         "-drive", f"file={FLASH},if=mtd,format=raw", "-nic", "none",
         "-global", f"driver=timer.{chip}.timg,property=wdt_disable,value=true"])


if __name__ == "__main__":
    main()
