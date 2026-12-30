"""Tests for tools/iec_image_store.py. Run: python3 -m unittest discover -s test/tools -v"""

import os
import struct
import subprocess
import sys
import tempfile
import unittest

TOOLS = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools")
sys.path.insert(0, TOOLS)

from iec_image_store import PLACEHOLDER, store_images  # noqa: E402

SLOT = 64
STORE_OFFSET = 16  # of iec_image_store in .flash.rodata
STORE_ADDR = 0x3C000000
HEADER = "<16sHHIIIIIHHHHHH"


def make_elf(images, slots, symbol="iec_image_store"):
    """A small ELF32 with one section per image and a flash table of empty slots."""
    rodata = b"\x55" * STORE_OFFSET + (struct.pack("<I", PLACEHOLDER) + bytes(SLOT - 4)) * slots
    strtab = b"\0other\0" + symbol.encode() + b"\0"
    shstrtab = b"\0"
    sections = [("", 0, 0, b"", 0, 0)]
    for i, (name, data) in enumerate(images.items()):
        sections.append((name, 1, 0x40080410, data, 0, 0))
    rodata_index = len(sections)
    sections.append((".flash.rodata", 1, STORE_ADDR, rodata, 0, 0))
    symtab = bytes(16) + struct.pack("<IIIBBH", 1, STORE_ADDR, 4, 0x11, 0, rodata_index)
    symtab += struct.pack("<IIIBBH", 7, STORE_ADDR + STORE_OFFSET, SLOT * slots, 0x11, 0, rodata_index)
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
        headers += struct.pack("<10I", name, kind, 0, addr, 52 + len(body), len(data), link, 0, 4, entsize)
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


def slot_bytes(elf, slot, size):
    start = find_section(elf, ".flash.rodata")[4] + STORE_OFFSET + slot * SLOT
    return bytes(elf[start:start + size])


class StoreImages(unittest.TestCase):
    def refuses(self, elf, sections, why, symbol="iec_image_store"):
        before = bytes(elf)
        with self.assertRaisesRegex(ValueError, why):
            store_images(elf, sections, symbol, SLOT)
        self.assertEqual(bytes(elf), before)

    def test_copies_bytes_and_empties_the_section(self):
        elf = make_elf({".iec_img.a": b"\x01\x02\x03\x04" * 3, ".iec_img.b": b"\xaa" * 8}, slots=2)
        out = store_images(elf, [".iec_img.a", ".iec_img.b"], "iec_image_store", SLOT)
        self.assertEqual(out, [(".iec_img.a", 0x40080410, 12), (".iec_img.b", 0x40080410, 8)])
        self.assertEqual(slot_bytes(elf, 0, 12), b"\x01\x02\x03\x04" * 3)
        self.assertEqual(slot_bytes(elf, 1, 8), b"\xaa" * 8)
        self.assertEqual(section_type(elf, ".iec_img.a"), 8)  # SHT_NOBITS
        self.assertEqual(section_type(elf, ".iec_img.b"), 8)

    def test_a_full_slot_fits(self):
        elf = make_elf({".iec_img.a": b"\x01" * SLOT, ".iec_img.b": b"\x02" * 4}, slots=2)
        store_images(elf, [".iec_img.a", ".iec_img.b"], "iec_image_store", SLOT)
        self.assertEqual(slot_bytes(elf, 0, SLOT), b"\x01" * SLOT)
        self.assertEqual(slot_bytes(elf, 1, 4), b"\x02" * 4)

    def test_image_larger_than_its_slot(self):
        self.refuses(make_elf({".iec_img.a": b"\x01" * (SLOT + 4)}, 1), [".iec_img.a"],
                     r"\.iec_img\.a.*does not fit")

    def test_missing_section(self):
        self.refuses(make_elf({}, 1), [".iec_img.a"], r"\.iec_img\.a.*not found")

    def test_more_images_than_slots(self):
        self.refuses(make_elf({".iec_img.a": b"\x01" * 4, ".iec_img.b": b"\x01" * 4}, 1),
                     [".iec_img.a", ".iec_img.b"], r"iec_image_store.*slots")

    def test_second_run(self):
        elf = make_elf({".iec_img.a": b"\x01" * 8}, 1)
        store_images(elf, [".iec_img.a"], "iec_image_store", SLOT)
        self.refuses(elf, [".iec_img.a"], r"\.iec_img\.a.*already stored")

    def test_slot_already_filled(self):
        elf = make_elf({".iec_img.a": b"\x01" * 8}, 1)
        start = find_section(elf, ".flash.rodata")[4] + STORE_OFFSET
        elf[start:start + 4] = b"\x01\x02\x03\x04"
        self.refuses(elf, [".iec_img.a"], r"\.iec_img\.a.*already stored")

    def test_a_bad_second_image_leaves_the_first_alone(self):
        self.refuses(make_elf({".iec_img.a": b"\x01" * 8}, 2), [".iec_img.a", ".iec_img.b"],
                     r"\.iec_img\.b.*not found")

    def test_missing_symbol(self):
        self.refuses(make_elf({".iec_img.a": b"\x01" * 8}, 1, symbol="something_else"),
                     [".iec_img.a"], "iec_image_store")

    def test_section_must_be_whole_words(self):
        self.refuses(make_elf({".iec_img.a": b"\x01" * 10}, 1), [".iec_img.a"],
                     r"\.iec_img\.a.*not a multiple of 4")

    def test_first_word_must_not_look_empty(self):
        for word in (0, PLACEHOLDER):
            self.refuses(make_elf({".iec_img.a": struct.pack("<II", word, 1)}, 1), [".iec_img.a"],
                         r"\.iec_img\.a.*first word")

    def test_empty_image(self):
        self.refuses(make_elf({".iec_img.a": b""}, 1), [".iec_img.a"], r"\.iec_img\.a.*empty")


class CommandLine(unittest.TestCase):
    def run_on(self, elf):
        with tempfile.TemporaryDirectory() as folder:
            path = os.path.join(folder, "firmware.elf")
            with open(path, "wb") as f:
                f.write(elf)
            done = subprocess.run([sys.executable, os.path.join(TOOLS, "iec_image_store.py"), path,
                                   "iec_image_store", str(SLOT), ".iec_img.a"],
                                  capture_output=True, text=True)
            with open(path, "rb") as f:
                return done, f.read()

    def test_writes_the_file(self):
        done, after = self.run_on(make_elf({".iec_img.a": b"\x01" * 8}, 1))
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertIn(".iec_img.a", done.stdout)
        self.assertEqual(slot_bytes(after, 0, 8), b"\x01" * 8)

    def test_failure_leaves_the_file(self):
        before = make_elf({}, 1)
        done, after = self.run_on(before)
        self.assertEqual(done.returncode, 1)
        self.assertIn("not found", done.stderr)
        self.assertEqual(after, bytes(before))


if __name__ == "__main__":
    unittest.main()
