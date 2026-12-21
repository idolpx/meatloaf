#!/usr/bin/env python3
"""List every ATN/CLK/DATA/SRQ/RESET edge in a time window of a raw iec_cap capture.

usage: iec_edges.py <capture.raw> <from_s> <to_s> [rate_MHz=2]

Each line is the time in seconds, the gap in us since the previous edge, and
the new level (1 = released/HIGH, 0 = pulled LOW). Use it when iec_decode.py
says where a transaction stopped and you need the exact timing around it.
"""
import sys

if len(sys.argv) < 4:
    sys.exit(__doc__)
path, t0, t1 = sys.argv[1], float(sys.argv[2]), float(sys.argv[3])
mhz = float(sys.argv[4]) if len(sys.argv) > 4 else 2.0
names = {1: 'ATN', 2: 'CLK', 4: 'DATA', 8: 'SRQ', 16: 'RESET'}
with open(path, 'rb') as f:
    f.seek(int(t0 * mhz * 1e6))
    raw = f.read(int((t1 - t0) * mhz * 1e6))
prev = None
for i in range(1, len(raw)):
    changed = (raw[i] ^ raw[i - 1]) & 0x1F
    for bit in (1, 2, 4, 8, 16):
        if changed & bit:
            t = t0 + i / (mhz * 1e6)
            gap = '+%9.1f' % ((t - prev) * 1e6) if prev is not None else ' ' * 10
            print(f"{t:.7f} {gap} {names[bit]}={1 if raw[i] & bit else 0}")
            prev = t
