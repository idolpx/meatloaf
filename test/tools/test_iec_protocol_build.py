"""Tests for tools/iec_protocols/build.py. Run: python3 -m unittest discover -s test/tools -v"""

import pathlib
import struct
import sys
import tempfile
import unittest
import zlib

PROTOCOLS = pathlib.Path(__file__).resolve().parents[2] / "tools" / "iec_protocols"
sys.path.insert(0, str(PROTOCOLS))

import build  # noqa: E402

NOSTALGIA = PROTOCOLS / "nostalgia.cpp"
COVERT_BITOPS = PROTOCOLS / "covertbitops.cpp"


@unittest.skipUnless(pathlib.Path(build.tool("esp32", "g++")).exists(), "needs the ESP32 compiler")
class ProtocolFile(unittest.TestCase):
    def test_header(self):
        for chip, address in (("esp32", 0x40080410), ("esp32s3", 0x40374410)):
            data = build.build(NOSTALGIA, chip)
            _, interface, at, words, entry, crc, hold, name = build.HEADER.unpack_from(data)
            self.assertEqual((interface, at, hold, name.rstrip(b"\0")), (1, address, 2, b"nostalgia"))
            code = data[76:]
            self.assertEqual(len(code), words * 4)
            self.assertEqual(crc, zlib.crc32(code))
            self.assertEqual(code[entry] & 0x0F, 0x06, "not the start of a function")
            self.assertEqual(struct.unpack_from("<4H", data, 44), (0xF32B, 0x0500, 0, 1))
        self.assertEqual(struct.unpack_from("<H", build.build(NOSTALGIA, "esp32", crc=0x1234), 44), (0x1234,))

    def test_loader_of_its_own(self):
        for chip in ("esp32", "esp32s3"):
            data = build.build(COVERT_BITOPS, chip)
            self.assertEqual(struct.unpack_from("<8H", data, 44), (0x9D48, 0x047B, 0, 1, 0x7E31, 0x047B, 0, 1))

    def check_refused(self, old, new, reason):
        with tempfile.TemporaryDirectory() as folder:
            source = pathlib.Path(folder) / "changed.cpp"
            text = NOSTALGIA.read_text()
            self.assertIn(old, text)
            source.write_text(text.replace(old, new))
            with self.assertRaisesRegex(build.BuildError, reason):
                build.build(source, "esp32")

    def test_only_code(self):
        self.check_refused("  uint8_t track, sector;", "  static int count; count++;\n  uint8_t track, sector;", "constants")
        self.check_refused("  uint8_t track, sector;",
                           "  static const uint8_t t[] = {3,1,4,1,5,9,2,6}; api->buffer[0] = t[api->buffer[1] & 7];\n"
                           "  uint8_t track, sector;", "constants")

    def test_too_large(self):
        self.check_refused("  uint8_t track, sector;",
                           '  __asm__ volatile(".rept 3000\\n nop\\n .endr");\n  uint8_t track, sector;', "fit")


if __name__ == "__main__":
    unittest.main()
