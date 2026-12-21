#!/usr/bin/env python3
"""Unit tests for iec_decode.py on synthetic IEC waveforms.

Run: python3 -m unittest .claude/skills/iec-logic-analyzer/scripts/test_iec_decode.py
"""
import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import iec_decode  # noqa: E402

ATN, CLK, DATA = 0, 1, 2


class Wave:
    """Open-collector bus model: a line is LOW when any party pulls it.

    Lines are tracked per party ("ctl" = controller/talker, "dev" = listener)
    and the sample is the wired-AND. One sample per microsecond at 1 MHz.
    """

    def __init__(self, rate=1_000_000):
        self.rate = rate
        self.pull = {"ctl": set(), "dev": set()}
        self.out = bytearray()

    def set(self, who, line, low):
        (self.pull[who].add if low else self.pull[who].discard)(line)

    def hold(self, us):
        low = self.pull["ctl"] | self.pull["dev"]
        v = 0x1F
        for line in low:
            v &= ~(1 << line)
        self.out += bytes([v]) * int(us * self.rate / 1_000_000)

    def byte(self, value, eoi=False, jiffy_answer=False, jiffy_marker=False):
        """Controller sends one byte, device listens, standard IEC."""
        self.set("ctl", CLK, False)          # ready to send
        self.hold(20)
        self.set("dev", DATA, False)         # ready for data
        self.hold(40 if not eoi else 250)
        if eoi:
            self.set("dev", DATA, True)      # EOI acknowledge
            self.hold(60)
            self.set("dev", DATA, False)
            self.hold(30)
        self.set("ctl", CLK, True)
        for i in range(8):
            if jiffy_answer and i == 7:
                self.set("ctl", DATA, False)
                self.hold(60)
                self.set("dev", DATA, True)  # device answers JiffyDOS
                self.hold(96)
                self.set("dev", DATA, False)
                self.hold(115)
            elif jiffy_marker and i == 7:
                self.set("ctl", DATA, False)
                self.hold(500)               # controller asks, nobody answers
            self.set("ctl", DATA, not ((value >> i) & 1))
            self.hold(60)
            self.set("ctl", CLK, False)      # bit valid
            self.hold(60)
            self.set("ctl", CLK, True)
        self.set("ctl", DATA, False)
        self.hold(20)
        self.set("dev", DATA, True)          # byte acknowledged
        self.hold(100)

    def atn(self, values, jiffy_first=False):
        self.set("ctl", ATN, True)
        self.hold(50)
        self.set("ctl", CLK, True)
        self.hold(20)
        self.set("dev", DATA, True)
        self.hold(100)
        for n, v in enumerate(values):
            self.byte(v, jiffy_answer=(jiffy_first and n == 0))
        self.set("ctl", ATN, False)
        self.set("ctl", CLK, False)
        self.set("dev", DATA, False)
        self.hold(200)


def kinds(events, kind):
    return [e for e in events if e.kind == kind]


class DecodeTests(unittest.TestCase):
    def test_listen_open15_unlisten(self):
        w = Wave()
        w.hold(100)
        w.atn([0x28, 0xFF, 0x3F])
        ev = kinds(iec_decode.decode(bytes(w.out), w.rate), "ATN")
        self.assertEqual([e.value for e in ev], [0x28, 0xFF, 0x3F])
        self.assertEqual([e.note.split(" [")[0] for e in ev],
                         ["LISTEN 8", "OPEN 15", "UNLISTEN"])

    def test_data_bytes_with_eoi(self):
        w = Wave()
        w.hold(100)
        w.set("ctl", CLK, True)
        w.set("dev", DATA, True)
        w.hold(100)
        w.byte(0x55)
        w.byte(0x49, eoi=True)
        w.set("ctl", CLK, False)
        w.set("dev", DATA, False)
        w.hold(200)
        ev = kinds(iec_decode.decode(bytes(w.out), w.rate), "DATA")
        self.assertEqual([e.value for e in ev], [0x55, 0x49])
        self.assertNotIn("EOI", ev[0].note)
        self.assertIn("EOI", ev[1].note)

    def test_jiffy_answer_detected(self):
        w = Wave()
        w.hold(100)
        w.atn([0x28, 0x6F], jiffy_first=True)
        ev = kinds(iec_decode.decode(bytes(w.out), w.rate), "ATN")
        self.assertEqual(ev[0].value, 0x28)
        self.assertIn("jiffy-ans", ev[0].note)
        self.assertNotIn("jiffy-ans", ev[1].note)

    def test_jiffy_marker_without_answer(self):
        w = Wave()
        w.hold(100)
        w.set("ctl", ATN, True)
        w.set("ctl", CLK, True)
        w.set("dev", DATA, True)
        w.hold(100)
        w.byte(0x28, jiffy_marker=True)
        w.set("ctl", ATN, False)
        w.hold(200)
        ev = kinds(iec_decode.decode(bytes(w.out), w.rate), "ATN")
        self.assertEqual(ev[0].value, 0x28)
        self.assertIn("jiffy-marker", ev[0].note)
        self.assertNotIn("jiffy-ans", ev[0].note)

    def test_stuck_line_reported(self):
        w = Wave()
        w.hold(100)
        w.set("dev", DATA, True)
        w.hold(200_000)
        w.set("dev", DATA, False)
        w.hold(100)
        ev = kinds(iec_decode.decode(bytes(w.out), w.rate), "STUCK")
        self.assertEqual(len(ev), 1)
        self.assertIn("DATA", ev[0].note)


if __name__ == "__main__":
    unittest.main()
