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

"""Build a protocol file: python3 build.py nostalgia.cpp --chip esp32 --out nostalgia.mlp

The file has to be made for the place where the firmware keeps its shared code. That
is the same on every board with that chip, but give the firmware.elf of your build
with --elf to be sure. See docs/loaders/protocol-files.md."""

import argparse
import pathlib
import struct
import subprocess
import sys
import tempfile
import zlib

REPO = pathlib.Path(__file__).resolve().parents[2]
# 32 bit words only in IRAM, so no tables; the flag about PSRAM is as in the firmware
FLAGS = ["-std=gnu++17", "-Os", "-Wall", "-Wextra", "-Werror", "-ffreestanding", "-nostdlib", "-fno-exceptions",
         "-fno-rtti", "-fno-jump-tables", "-fno-tree-switch-conversion", "-fno-threadsafe-statics",
         "-fno-stack-protector", "-mlongcalls", "-mtext-section-literals"]
CHIPS = {"esp32": (0x40080410, ["-mfix-esp32-psram-cache-issue"]), "esp32s3": (0x40374410, [])}
MAX_BYTES = 4096
HEADER = struct.Struct("<7I16s")

LINK = """
ENTRY(run)
SECTIONS
{
  .text ADDRESS : { *(.literal .literal.* .text .text.*) . = ALIGN(4); }
  .info 0 : { KEEP(*(.iec_protocol_info)) }
  .data 0x1000 : { *(.data .data.* .sdata* .rodata .rodata.* .bss .bss.* .sbss* COMMON .init_array* .ctors*) }
  /DISCARD/ : { *(.xt.* .xtensa.info .comment .eh_frame* .debug*) }
}
"""


class BuildError(Exception):
    pass


def tool(chip, name):
    folder = pathlib.Path.home() / ".platformio" / "packages" / "toolchain-xtensa-esp-elf" / "bin"
    return str(folder / f"xtensa-{chip}-elf-{name}")


def run(*command):
    done = subprocess.run([str(part) for part in command], capture_output=True, text=True)
    if done.returncode:
        raise BuildError(done.stderr or done.stdout)
    return done.stdout


def symbol(chip, elf, name):
    for line in run(tool(chip, "nm"), elf).splitlines():
        parts = line.split()
        if parts[-1] == name and len(parts) == 3:
            return int(parts[0], 16)
    raise BuildError(f"{elf} has no {name}")


def finish(info, code, address, entry, crc=None):
    """The header from the source, with what only the build knows, and the code"""
    code += bytes(-len(code) % 4)
    if not code or len(code) > MAX_BYTES:
        raise BuildError(f"the code has {len(code)} bytes, 4 to {MAX_BYTES} fit")
    magic, interface, _, _, _, _, hold, name = HEADER.unpack_from(info)
    rows = bytearray(info[HEADER.size:])
    if crc is not None:
        struct.pack_into("<H", rows, 0, crc)
    return HEADER.pack(magic, interface, address, len(code) // 4, entry - address,
                       zlib.crc32(code), hold, name) + bytes(rows) + code


def build(source, chip, elf=None, crc=None):
    address, flags = CHIPS[chip]
    if elf:
        address = symbol(chip, elf, "_iec_region_start")
    with tempfile.TemporaryDirectory() as folder:
        work = pathlib.Path(folder)
        (work / "link.ld").write_text(LINK.replace("ADDRESS", hex(address)))
        out = work / "protocol.elf"
        run(tool(chip, "g++"), *FLAGS, *flags, "-I", REPO / "lib" / "bus" / "iec",
            "-I", REPO / "tools" / "iec_protocols", "-T", work / "link.ld", "-o", out, source, "-lgcc")
        parts = {}
        for section in ("text", "info", "data"):
            part = work / section
            run(tool(chip, "objcopy"), "-O", "binary", "-j", "." + section,
                "--set-section-flags", f".{section}=alloc,load,contents", out, part)
            parts[section] = part.read_bytes() if part.exists() else b""
        if parts["data"]:
            raise BuildError("the source has constants or variables outside its functions, "
                             "and only code can be loaded: keep them on the stack")
        return finish(parts["info"], parts["text"], address, symbol(chip, out, "run"), crc)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("source")
    parser.add_argument("--chip", choices=CHIPS, required=True)
    parser.add_argument("--out", required=True)
    parser.add_argument("--elf", help="firmware.elf that the file is for")
    parser.add_argument("--crc", type=lambda text: int(text, 16), help="recognize another upload, for tests")
    args = parser.parse_args()
    try:
        data = build(args.source, args.chip, args.elf, args.crc)
    except BuildError as error:
        sys.exit(f"{args.source}: {error}")
    pathlib.Path(args.out).write_bytes(data)
    print(f"{args.out}: {len(data)} bytes")


if __name__ == "__main__":
    main()
