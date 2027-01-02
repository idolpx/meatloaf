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
into its slot of the table, and the section is marked as having no contents.
The firmware copies an image from the table when it needs it
(lib/bus/iec/iec_region.cpp).

Usage: iec_image_store.py <elf> <symbol of the table> <slot size> <section>...
"""

import struct
import sys

PLACEHOLDER = 0x1ECCA5E5  # first word of an unfilled slot, see iec_region_store.cpp

SHT_PROGBITS = 1
SHT_SYMTAB = 2
SHT_NOBITS = 8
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


def store_images(elf, sections, symbol, slot):
    """Fill the table in `elf` (a bytearray) and return (section, address, size) for each image."""
    table, = struct.unpack_from("<I", elf, 32)
    entry, count, strings = struct.unpack_from("<HHH", elf, 46)
    heads = [struct.unpack_from(SECTION, elf, table + i * entry) for i in range(count)]
    found = {_string(elf, heads[strings], h[0]): (i, h) for i, h in enumerate(heads)}
    start, room = _find_symbol(elf, heads, symbol)
    if room < slot * len(sections):
        raise ValueError(f"{symbol}: has {room // slot} slots for {len(sections)} images")

    # Check everything before anything is changed
    for number, name in enumerate(sections):
        if name not in found:
            raise ValueError(f"{name}: section not found")
        _, (_, kind, _, _, offset, size, *_) = found[name]
        if size == 0:
            raise ValueError(f"{name}: is empty")
        in_slot, = struct.unpack_from("<I", elf, start + number * slot)
        if kind != SHT_PROGBITS or in_slot != PLACEHOLDER:
            raise ValueError(f"{name}: already stored")
        if size > slot:
            raise ValueError(f"{name}: {size} bytes, does not fit a slot of {slot}")
        if size % 4:
            raise ValueError(f"{name}: {size} bytes, not a multiple of 4")
        if struct.unpack_from("<I", elf, offset)[0] in (0, PLACEHOLDER):
            raise ValueError(f"{name}: first word marks an unfilled slot")

    stored = []
    for number, name in enumerate(sections):
        index, (_, _, _, address, offset, size, *_) = found[name]
        elf[start + number * slot:start + number * slot + size] = elf[offset:offset + size]
        struct.pack_into("<I", elf, table + index * entry + 4, SHT_NOBITS)
        stored.append((name, address, size))
    return stored


def main(arguments):
    if len(arguments) < 4:
        sys.exit(__doc__)
    path, symbol, slot, *sections = arguments
    with open(path, "rb") as f:
        elf = bytearray(f.read())
    try:
        stored = store_images(elf, sections, symbol, int(slot))
    except ValueError as error:
        sys.exit(f"iec_image_store: {error}")
    with open(path, "wb") as f:
        f.write(elf)
    for name, address, size in stored:
        print(f"stored {name}: {size} of {slot} bytes, runs at 0x{address:08x}")


if __name__ == "__main__":
    main(sys.argv[1:])
