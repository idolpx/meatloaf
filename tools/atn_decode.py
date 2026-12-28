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

"""Decode the bytes the host sends under ATN from a 1 MHz IEC capture.

Bus sample layout (from /tmp/ml_cap): bit0 = ATN, bit1 = CLK, bit2 = DATA,
1 = line HIGH.

ATN byte timing (lib/bus/iec/IECBusHandler.cpp, transmitIECByteHost):
  - DATA is set to the bit value while CLK is LOW;
  - CLK rises HIGH = "data valid" for ~60us;
  - CLK goes LOW again for the next bit.
So a bit is the DATA level in the middle of a CLK-high run, a byte is 8 bits
LSB first, and line HIGH is a 1 (writePinDATA(true) releases the line).

Not every CLK-high run is a bit:
  - a run longer than GAP_US is a byte-start wait or the between-byte gap, and
    no byte continues across it. The C64U merges two equal bits into one 74us
    high, so the threshold must stay above that and below its shortest real
    gap (82us);
  - a run far below the span's median bit length is a blip from the ATN edge
    and belongs to no bit.
Runs left over at the end of a group are printed, never dropped.

Command names follow lib/bus/iec/IECHost.h:
  0x20|n LISTEN, 0x3F UNLISTEN, 0x40|n TALK, 0x5F UNTALK,
  0xF0|ch OPEN, 0xE0|ch CLOSE, 0x60|dev REOPEN (secondary address)

Checked against `iec dir 8`, whose bytes are known from the source:
  28 F0 (LISTEN 8, OPEN 0) | 3F | 48 60 (TALK 8, SA 0) | 5F
  28 E0 3F (LISTEN 8, CLOSE 0, UNLISTEN) | 48 6F (TALK 8, SA 15) | 5F
"""

import sys
import numpy as np

GAP_US = 80      # above this a CLK-high run is a wait, not a bit
BLIP = 0.6       # below this fraction of the median a run is a blip


def name(b):
    if b == 0x3F:
        return "UNLISTEN"
    if b == 0x5F:
        return "UNTALK"
    hi = b & 0xF0
    if hi == 0x20:
        return "LISTEN%d" % (b & 0x1F)
    if hi == 0x40:
        return "TALK%d" % (b & 0x1F)
    if hi == 0x60:
        return "SA%d" % (b & 0x1F)
    if hi == 0xE0:
        return "CLOSE%d" % (b & 0x0F)
    if hi == 0xF0:
        return "OPEN%d" % (b & 0x0F)
    return "?"


def load(path):
    d = np.fromfile(path, dtype=np.uint8)
    return (d & 1).astype(np.int8), ((d >> 1) & 1).astype(np.int8), \
        ((d >> 2) & 1).astype(np.int8)


def runs(s):
    if len(s) == 0:
        return []
    idx = np.flatnonzero(np.diff(s) != 0) + 1
    st = np.concatenate(([0], idx))
    en = np.concatenate((idx, [len(s)]))
    return [(int(a), int(b - a), int(s[a])) for a, b in zip(st, en)]


def atn_spans(atn):
    return [(st, st + ln) for st, ln, v in runs(atn) if v == 0]


def bit_of_run(dat, run):
    """DATA level in the middle of a CLK-high run; line HIGH is a 1."""
    st, ln = run
    return int(dat[st + ln // 2] == 1)


def bit_groups(clk, a0, a1):
    """The bits of a span, split into groups, one group per byte."""
    highs = [(a0 + st, ln) for st, ln, v in runs(clk[a0:a1]) if v == 1]
    cand = [ln for _, ln in highs if ln <= 90]
    if not cand:
        return []
    med = float(np.median(cand))
    groups, cur = [], []
    for run in highs:
        if run[1] > GAP_US:
            if cur:
                groups.append(cur)
            cur = []
        elif run[1] >= BLIP * med:
            cur.append(run)
    if cur:
        groups.append(cur)
    return groups


def decode_span(dat, groups):
    """(bytes, leftover bits of the last group)."""
    vals, left = [], 0
    for g in groups:
        bits = [bit_of_run(dat, run) for run in g]
        vals += [sum(bits[i + k] << k for k in range(8))
                 for i in range(0, len(bits) - 7, 8)]
        left = len(bits) % 8
    return vals, left


def decode(path, limit=16):
    atn, clk, dat = load(path)
    spans = atn_spans(atn)
    print("== %s  %d ATN spans" % (path, len(spans)))
    for n, (a0, a1) in enumerate(spans[:limit]):
        groups = bit_groups(clk, a0, a1)
        total = sum(len(g) for g in groups)
        if total < 8:
            print("  span %2d %7d us  %d bit(s), no byte" % (n, a1 - a0, total))
            continue
        vals, left = decode_span(dat, groups)
        txt = " ".join("%02X" % v for v in vals) if vals else "-"
        nm = " ".join(name(v) for v in vals)
        tail = ""
        if left:
            rest = [bit_of_run(dat, run) for run in groups[-1][-left:]]
            tail = "  +%d bit %s (LSB first)" % (left, "".join(map(str, rest)))
        print("  span %2d %7d us  %-14s | %-44s%s"
              % (n, a1 - a0, txt, nm, tail))


if __name__ == "__main__":
    for p in sys.argv[1:]:
        decode(p)
