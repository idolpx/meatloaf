"""Tests for tools/iec_image_store.py. Run: python3 -m unittest discover -s test/tools -v"""

import os
import struct
import subprocess
import sys
import tempfile
import unittest

TOOLS = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools")
sys.path.insert(0, TOOLS)

from iec_image_store import PLACEHOLDER, image_sections, store_images  # noqa: E402

ROOM = 64
A, B = ".iec_img.a", ".iec_img.b"
SCRIPT = "  OVERLAY : NOCROSSREFS {\n    .iec_img.a { *(.a) }\n    .iec_img.b   { *(.b) }\n  }\nASSERT(SIZEOF(.iec_img.a) <= 9, \"\")\n"
STORE_OFFSET = 16  # of iec_image_store in .flash.rodata
STORE_ADDR = 0x3C000000
HEADER = "<16sHHIIIIIHHHHHH"


def make_elf(images, room=ROOM, symbol="iec_image_store", code_at=0x40090000):
    """A small ELF32 with one section per image and an unfilled flash table."""
    rodata = b"\x55" * STORE_OFFSET + struct.pack("<I", PLACEHOLDER) + bytes(room - 4)
    strtab = b"\0other\0" + symbol.encode() + b"\0"
    shstrtab = b"\0"
    sections = [("", 0, 0, b"", 0, 0)]
    for i, (name, data) in enumerate(images.items()):
        sections.append((name, 1, 0x40080410, data, 0, 0))
    sections.append((".iram0.text", 1, code_at, b"\3" * 4, 0, 0))
    rodata_index = len(sections)
    sections.append((".flash.rodata", 1, STORE_ADDR, rodata, 0, 0))
    symtab = bytes(16) + struct.pack("<IIIBBH", 1, STORE_ADDR, 4, 0x11, 0, rodata_index)
    symtab += struct.pack("<IIIBBH", 7, STORE_ADDR + STORE_OFFSET, room, 0x11, 0, rodata_index)
    sections.append((".symtab", 2, 0, symtab, rodata_index + 2, 16))
    sections.append((".strtab", 3, 0, strtab, 0, 0))
    names = []
    for name in [s[0] for s in sections] + [".shstrtab"]:
        names.append(len(shstrtab) if name else 0)
        shstrtab += name.encode() + b"\0" if name else b""
    sections.append((".shstrtab", 3, 0, shstrtab, 0, 0))

    body = b""
    headers = b""
    for (_, kind, addr, data, link, entsize), name in zip(sections, names):
        headers += struct.pack("<10I", name, kind, 2 if addr else 0, addr, 52 + len(body), len(data), link, 0, 4, entsize)
        body += data
    return bytearray(struct.pack(HEADER, b"\x7fELF\x01\x01\x01", 2, 94, 1, 0, 0, 52 + len(body), 0,
                                 52, 32, 0, 40, len(sections), len(sections) - 1) + body + headers)


def find_section(elf, wanted):
    """The section header as a tuple: name, type, flags, addr, offset, size, ..."""
    fields = struct.unpack_from(HEADER, elf)
    table, count, strings = fields[6], fields[12], fields[13]
    heads = [struct.unpack_from("<10I", elf, table + 40 * i) for i in range(count)]
    for head in heads:
        start = heads[strings][4] + head[0]
        if elf[start:elf.index(0, start)].decode() == wanted:
            return head
    raise AssertionError(f"no section {wanted}")


def section_type(elf, name):
    return find_section(elf, name)[1]


def table(elf, first, words):
    start = find_section(elf, ".flash.rodata")[4] + STORE_OFFSET + 4 * first
    return struct.unpack_from(f"<{words}I", elf, start)


class StoreImages(unittest.TestCase):
    def refuses(self, elf, why, sections=(A, B), symbol="iec_image_store"):
        before = bytes(elf)
        with self.assertRaisesRegex(ValueError, why):
            store_images(elf, sections, symbol)
        self.assertEqual(bytes(elf), before)

    def test_packs_the_images_and_empties_the_sections(self):
        elf = make_elf({A: struct.pack("<3I", 1, 2, 3), B: struct.pack("<2I", 4, 5)})
        images, used, room = store_images(elf, (A, B), "iec_image_store")
        self.assertEqual((images, used, room), ([(A, 12), (B, 8)], 28, ROOM))
        self.assertEqual(table(elf, 0, 8), (2 << 16 | 3, 5 << 16 | 2, 1, 2, 3, 4, 5, 0))
        self.assertEqual(section_type(elf, A), 8)  # SHT_NOBITS
        self.assertEqual(section_type(elf, B), 8)

    def test_an_image_without_code_has_no_length(self):
        for images in ({B: b"\1\0\0\0"}, {A: b"", B: b"\1\0\0\0"}):
            elf = make_elf(images)
            store_images(elf, (A, B), "iec_image_store")
            self.assertEqual(table(elf, 0, 3), (2 << 16, 2 << 16 | 1, 1))

    def test_a_full_table(self):
        store_images(make_elf({A: b"\1" * 40, B: b"\2" * 16}), (A, B), "iec_image_store")
        self.refuses(make_elf({A: b"\1" * 40, B: b"\2" * 20}), "iec_image_store.*has 64 bytes.*need 68")

    def test_second_run(self):
        elf = make_elf({A: b"\1" * 8})
        store_images(elf, (A, B), "iec_image_store")
        self.refuses(elf, "iec_image_store.*already filled")

    def test_emptied_section_with_an_unfilled_table(self):
        elf = make_elf({A: b"\1" * 8, B: b"\2" * 8})
        store_images(elf, (A, B), "iec_image_store")
        start = find_section(elf, ".flash.rodata")[4] + STORE_OFFSET
        struct.pack_into("<I", elf, start, PLACEHOLDER)
        self.refuses(elf, r"\.iec_img\.a.*already stored")

    def test_no_code_at_all(self):
        self.refuses(make_elf({}), "no image has any code")

    def test_missing_symbol(self):
        self.refuses(make_elf({A: b"\1" * 8}, symbol="something_else"), "iec_image_store")

    def test_a_bad_second_image_leaves_the_first_alone(self):
        self.refuses(make_elf({A: b"\1" * 8, B: b"\1" * 10}), r"\.iec_img\.b.*not a multiple of 4")

    def test_code_inside_the_region(self):
        images = {A: b"\1" * 12, B: b"\2" * 4}
        self.refuses(make_elf(images, code_at=0x40080418), r"\.iram0\.text.*overlaps the images")
        store_images(make_elf(images, code_at=0x4008041C), (A, B), "iec_image_store")

    def test_sections_come_from_the_linker_script(self):
        self.assertEqual(image_sections(SCRIPT), [A, B])


class CommandLine(unittest.TestCase):
    def run_on(self, elf):
        with tempfile.TemporaryDirectory() as folder:
            path, script = os.path.join(folder, "firmware.elf"), os.path.join(folder, "overlay.ld")
            with open(path, "wb") as f:
                f.write(elf)
            with open(script, "w") as f:
                f.write(SCRIPT)
            done = subprocess.run([sys.executable, os.path.join(TOOLS, "iec_image_store.py"), path,
                                   "iec_image_store", script], capture_output=True, text=True)
            with open(path, "rb") as f:
                return done, f.read()

    def test_writes_the_file(self):
        done, after = self.run_on(make_elf({A: b"\1\0\0\0"}))
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertIn("iec_image_store: 12 of 64 bytes used", done.stdout)
        self.assertEqual(table(after, 0, 3), (2 << 16 | 1, 3 << 16, 1))

    def test_failure_leaves_the_file(self):
        before = make_elf({})
        done, after = self.run_on(before)
        self.assertEqual(done.returncode, 1)
        self.assertIn("no image has any code", done.stderr)
        self.assertEqual(after, bytes(before))


if __name__ == "__main__":
    unittest.main()
