"""compare_functions: only a function's instructions count, not where it was linked."""

import pathlib
import sys
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[2] / "tools"))

from compare_functions import instructions

# What objdump prints for one function in two builds: the second one runs in an
# overlay, so objdump names jump targets after another function at that address.
# The padding after "j" makes the next instruction look like another one.
OLD = """
Disassembly of section .iram0.text:

40085a44 <fn>:
40085a44:\t004136        \tentry\ta1, 32
40085a47:\tea7081        \tl32r\ta8, 4008040c <_iram_text_start+0x8> (4000855c <rom_ticks>)
40085a4a:\tea5081        \tl32r\ta9, 40080408 <_iram_text_start+0x4> (1312d00 <nothing+0xf4240>)
40085a4d:\tfff581        \tcall8\t40082000 <other>
40085a50:\t000786        \tj\t40085a55 <fn+0x11>
40085a53:\t819100        \tlsi\tf0, a1, 0x188
40085a55:\tea5081        \tl32r\ta10, 4008040c <_iram_text_start+0x8> (7)
40085a58:\tf01d          \tretw.n
"""
NEW = """
Disassembly of section .iec_img.std:

40080410 <fn>:
40080410:\t004136        \tentry\ta1, 32
40080413:\t127081        \tl32r\ta8, 40080400 <_vector_table+0x400> (4000855c <rom_ticks>)
40080416:\t125081        \tl32r\ta9, 40080404 <_vector_table+0x404> (1312d00 <whatever+0x12>)
40080419:\t001581        \tcall8\t40083000 <other>
4008041c:\t000786        \tj\t40080421 <unrelated+0x99>
4008041f:\t059100        \tmovltz\ta12, a2, a0
40080421:\t125081        \tl32r\ta10, 40080408 <_vector_table+0x408> (7)
40080424:\tf01d          \tretw.n
"""


def code(text, address, end):
    return instructions(address, end, lambda start: text)


class Instructions(unittest.TestCase):
    def test_a_moved_function_is_the_same(self):
        old = code(OLD, 0x40085a44, 0x40085a5a)
        self.assertEqual(old, ["0 entry a1, 32", "3 l32r a8, <rom_ticks>", "6 l32r a9, 1312d00",
                               "9 call8 <other>", "c j +11", "11 l32r a10, 7", "14 retw.n"])
        self.assertEqual(old, code(NEW, 0x40080410, 0x40080426))

    def test_every_real_change_shows(self):
        for old, new in (("a1, 32", "a1, 48"), ("1312d00", "1312d01"), ("<rom_ticks>", "<rom_us>"),
                         ("<other>", "<another>"), ("(7)", "(8)")):
            with self.subTest(new):
                self.assertIn(old, NEW)
                self.assertNotEqual(code(OLD, 0x40085a44, 0x40085a5a),
                                    code(NEW.replace(old, new), 0x40080410, 0x40080426))

    def test_code_behind_a_jump_is_read_from_the_jump_target(self):
        starts = []
        def disassemble(start):
            starts.append(start)
            return OLD if start == 0x40085a44 else OLD[OLD.index("40085a55:"):]
        instructions(0x40085a44, 0x40085a5a, disassemble)
        self.assertEqual(starts, [0x40085a44, 0x40085a55])

    def test_a_jump_through_a_register_is_not_guessed(self):
        with self.assertRaises(ValueError):
            code(OLD.replace("j\t40085a55 <fn+0x11>", "jx\ta8"), 0x40085a44, 0x40085a5a)


if __name__ == "__main__":
    unittest.main()
