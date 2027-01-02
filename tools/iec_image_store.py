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

"""
Move IEC protocol images from the linked ELF's overlay into a table in flash.

The overlay's sections share one address in IRAM, and an ESP32 app image can
hold only one piece of data for an address. So each section's bytes are copied
into the table, and the section is marked as having no contents. The firmware
copies an image from the table when it needs it (lib/bus/iec/iec_region.cpp).

The table starts with one word for each image: where it starts in the table
(high half) and its length (low half), both in words. The images follow, packed.
An image without code, such as a loader that is not in the build, has length 0.

Usage: iec_image_store.py <elf> <symbol of the table> <linker script of the overlay>
"""

import re
import struct
import sys

PLACEHOLDER = 0x1ECCA5E5  # first word of an unfilled table, see iec_region_store.cpp

SHT_PROGBITS = 1
SHT_SYMTAB = 2
SHT_NOBITS = 8
SHF_ALLOC = 2
SECTION = "<10I"  # name, type, flags, addr, offset, size, link, info, addralign, entsize
SYMBOL = "<IIIBBH"  # name, value, size, info, other, shndx


def _string(elf, table, offset):
    start = table[4] + offset
    return elf[start:elf.index(0, start)].decode()


def _find_symbol(elf, heads, wanted):
    """File offset and size of a symbol's data."""
    table = next(h for h in heads if h[1] == SHT_SYMTAB)
    for offset in range(table[4], table[4] + table[5], struct.calcsize(SYMBOL)):
        name, value, size, _, _, index = struct.unpack_from(SYMBOL, elf, offset)
        if 0 < index < len(heads) and _string(elf, heads[table[6]], name) == wanted:
            return heads[index][4] + value - heads[index][3], size
    raise ValueError(f"{wanted}: symbol not found")


def image_sections(linker_script):
    """The overlay's sections, in order."""
    return re.findall(r"^\s*(\.iec_img\.\w+)\s*\{", linker_script, re.M)


def store_images(elf, sections, symbol):
    """Fill the table in `elf` (a bytearray). Returns each image's name and size, and the
    bytes of the table that are used and that there are."""
    table, = struct.unpack_from("<I", elf, 32)
    entry, count, strings = struct.unpack_from("<HHH", elf, 46)
    heads = [struct.unpack_from(SECTION, elf, table + i * entry) for i in range(count)]
    found = {_string(elf, heads[strings], h[0]): (i, h) for i, h in enumerate(heads)}
    start, room = _find_symbol(elf, heads, symbol)

    # Check everything before anything is changed
    if struct.unpack_from("<I", elf, start)[0] != PLACEHOLDER:
        raise ValueError(f"{symbol}: already filled")
    images = []
    for name in sections:
        index, head = found.get(name, (0, (0,) * 10))
        kind, offset, size = head[1], head[4], head[5]
        if size and kind != SHT_PROGBITS:
            raise ValueError(f"{name}: already stored")
        if size % 4:
            raise ValueError(f"{name}: {size} bytes, not a multiple of 4")
        images.append((name, index, offset, size))
    # Copying an image must not overwrite anything else
    begin = min((found[name][1][3] for name, _, _, size in images if size), default=0)
    end = begin + max(size for *_, size in images)
    for name, (_, head) in found.items():
        if head[2] & SHF_ALLOC and head[5] and not name.startswith(".iec_") \
                and head[3] < end and head[3] + head[5] > begin:
            raise ValueError(f"{name}: overlaps the images")
    needed = 4 * len(images) + sum(size for *_, size in images)
    if needed == 4 * len(images):
        raise ValueError("no image has any code, is the overlay in this build?")
    if needed > min(room, 4 * 0xFFFF):
        raise ValueError(f"{symbol}: has {room} bytes, the images need {needed}")

    to = 4 * len(images)
    for number, (_, index, offset, size) in enumerate(images):
        struct.pack_into("<I", elf, start + 4 * number, (to // 4) << 16 | size // 4)
        if size:
            elf[start + to:start + to + size] = elf[offset:offset + size]
            struct.pack_into("<I", elf, table + index * entry + 4, SHT_NOBITS)
        to += size
    return [(name, size) for name, *_, size in images], needed, room


def main(arguments):
    if len(arguments) != 3:
        sys.exit(__doc__)
    path, symbol, script = arguments
    with open(path, "rb") as f:
        elf = bytearray(f.read())
    with open(script) as f:
        sections = image_sections(f.read())
    try:
        images, used, room = store_images(elf, sections, symbol)
    except ValueError as error:
        sys.exit(f"iec_image_store: {error}")
    with open(path, "wb") as f:
        f.write(elf)
    for name, size in images:
        print(f"stored {name}: {size} bytes")
    print(f"{symbol}: {used} of {room} bytes used")


if __name__ == "__main__":
    main(sys.argv[1:])
