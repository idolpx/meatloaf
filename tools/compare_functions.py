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
Show what changed in the machine code of functions between two builds.

Where a function and what it uses were linked does not count: addresses are
replaced by the symbol or the value they stand for.

Usage: compare_functions.py <objdump> <old.elf> <new.elf> <function>...

A function is named as in the source, such as IECBusHandler::receiveIECByte.
"""

import difflib
import re
import subprocess
import sys

LINE = re.compile(r"^([0-9a-f]+):\t[0-9a-f ]+\t(.*)$")
JUMP = re.compile(r"^(?:j|b|loop|_b)\S*\s.*?\b([0-9a-f]{8}) <[^>]*>$")
NO_RETURN = ("j", "j.l", "ret", "ret.n", "retw", "retw.n")


def instructions(start, end, disassemble):
    """
    The instructions of one function, each with its offset in the function.

    disassemble(address) gives objdump's text from an address on. Padding behind a
    jump makes objdump lose its place, so code there is read again from the jump target.
    """
    result = {}
    todo = [start]
    while todo:
        address = todo.pop()
        if address in result:
            continue
        for line in disassemble(address).splitlines():
            match = LINE.match(line)
            if not match or int(match[1], 16) < address:
                continue
            address, text = int(match[1], 16), match[2].strip()
            if address in result:
                break
            name = text.split()[0]
            if name == "jx":
                raise ValueError("a jump through a register cannot be followed")
            if match := JUMP.match(text):
                target = int(match[1], 16)
                if start <= target < end:
                    todo.append(target)
                    text = text[:match.start(1)] + f"+{target - start:x}"
            # A literal counts by its value, not by where it is
            if name == "l32r":
                text = re.sub(r"[0-9a-f]+ <[^>]*> \((.*)\)$", r"\1", text)
                text = re.sub(r" ([0-9a-f]{1,7}) <[^>]*>$", r" \1", text)  # a number, not an address
            text = re.sub(r"\b[0-9a-f]{8} (<)", r"\1", text)
            result[address] = " ".join(text.split())
            if name in NO_RETURN:
                break
    return [f"{address - start:x} {result[address]}" for address in sorted(result)]


def read_function(objdump, elf, function):
    plain, shown = (subprocess.check_output([objdump, option, elf], text=True).splitlines()
                    for option in ("-t", "-tC"))
    found = [line for line, name in zip(plain, shown)
             if " F " in line and re.search(rf"\s{re.escape(function)}\(", name)]
    if len(found) != 1:
        sys.exit(f"{elf}: {function} found {len(found)} times")
    before, after = found[0].split("\t")
    start, section, size = int(before.split()[0], 16), before.split()[-1], int(after.split()[0], 16)
    return instructions(start, start + size, lambda address: subprocess.check_output(
        [objdump, "-d", "-j", section, f"--start-address={address:#x}",
         f"--stop-address={start + size:#x}", elf], text=True))


def main(arguments):
    if len(arguments) < 4:
        sys.exit(__doc__)
    objdump, old_elf, new_elf, *functions = arguments
    changed = 0
    for function in functions:
        old, new = (read_function(objdump, elf, function) for elf in (old_elf, new_elf))
        diff = list(difflib.unified_diff(old, new, "old", "new", lineterm="", n=1))
        changed += bool(diff)
        print(f"{function}: {'CHANGED' if diff else 'same'}, {len(new)} instructions")
        print(*diff, sep="\n", end="\n" if diff else "")
    sys.exit(1 if changed else 0)


if __name__ == "__main__":
    main(sys.argv[1:])
