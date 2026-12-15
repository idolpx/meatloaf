#!/usr/bin/env python3
"""Decode a raw fx2lafw IEC capture into annotated bus events.

Raw format: one byte per sample, bit 0 ATN, bit 1 CLK, bit 2 DATA, bit 3 SRQ,
bit 4 RESET; 1 = line high (released). iec_cap writes this format.

Usage:
  iec_decode.py CAPTURE.raw [--rate HZ] [--from S] [--to S] [--vcd OUT.vcd]
                [--stuck-ms MS]

Output, one line per event:
  t=1.234567 ATN   0x28 LISTEN 8 [jiffy-ans 96us]
  t=1.240001 DATA  0x41 'A' EOI
  t=2.000000 JIFFY -    38 edges in 412us (Jiffy data phase, not decoded)
  t=3.000000 STUCK -    DATA low 523.0ms

Standard IEC bytes are decoded fully, under ATN and in the data phase. A
JiffyDOS data phase (after an ATN byte the drive answered) carries two bits
per edge pair with no per-bit clock, so it is reported by timing only.

Stdlib only: the run-length pass uses re over the raw bytes, so a 30 M sample
capture decodes in seconds without numpy.
"""
import argparse
import re
import sys
from dataclasses import dataclass

ATN, CLK, DATA, SRQ, RESET = range(5)
LINE_NAMES = ["ATN", "CLK", "DATA", "SRQ", "RESET"]

EOI_US = 200            # talker holds CLK high this long after "ready for data"
JIFFY_ANS_MIN_US = 50   # device's Jiffy answer pulse, ~96 us on a 1541
JIFFY_ANS_MAX_US = 200
JIFFY_BURST_GAP_US = 150
JIFFY_MARKER_US = 300   # controller holds CLK low this long before bit 7


@dataclass
class Event:
    t_us: float
    kind: str           # ATN, DATA, JIFFY, STUCK
    value: object       # byte value, or None
    note: str


def atn_name(b):
    if b == 0x3F:
        return "UNLISTEN"
    if b == 0x5F:
        return "UNTALK"
    hi = b & 0xF0
    if 0x20 <= b <= 0x3E:
        return f"LISTEN {b & 0x1F}"
    if 0x40 <= b <= 0x5E:
        return f"TALK {b & 0x1F}"
    if hi == 0x60:
        return f"REOPEN {b & 0x0F}"
    if hi == 0xE0:
        return f"CLOSE {b & 0x0F}"
    if hi == 0xF0:
        return f"OPEN {b & 0x0F}"
    return "?"


def edges(samples):
    """Yield (sample_index, line, new_level) for every line change."""
    prev = None
    for m in re.finditer(rb"(.)\1*", samples, re.S):
        v = m.group(1)[0]
        if prev is not None and v != prev:
            diff = v ^ prev
            for line in range(5):
                if diff & (1 << line):
                    yield m.start(), line, (v >> line) & 1
        prev = v


def decode(samples, rate, stuck_ms=100.0):
    us = 1_000_000 / rate
    events = []
    if not samples:
        return events

    level = [(samples[0] >> line) & 1 for line in range(5)]
    low_since = [0 if not level[line] else None for line in range(5)]
    atn_edge_since_low = [False] * 5

    state = "IDLE"
    listener_ready = ready_send = 0.0
    eoi = False
    bits = []
    jiffy_low = None
    jiffy_ans = None
    jiffy_marker = False
    bit_low_at = 0.0
    session_jiffy = False   # an ATN byte in this ATN window was answered
    jiffy_mode = False      # data phase after an answered ATN window
    burst = None            # [start_us, last_us, edges]

    def flush_burst():
        nonlocal burst
        if burst:
            events.append(Event(burst[0], "JIFFY", None,
                                f"{burst[2]} edges in {burst[1] - burst[0]:.0f}us "
                                "(Jiffy data phase, not decoded)"))
        burst = None

    def emit_byte(t):
        value = 0
        for i, b in enumerate(bits):
            value |= b << i
        under_atn = level[ATN] == 0
        if under_atn:
            note = atn_name(value)
        else:
            ch = chr(value)
            note = repr(ch) if 0x20 <= value < 0x7F else ""
        if eoi:
            note = (note + " EOI").strip()
        if jiffy_ans is not None:
            note += f" [jiffy-ans {jiffy_ans:.0f}us]"
        elif jiffy_marker:
            note += " [jiffy-marker, no answer seen]"
        events.append(Event(ready_send, "ATN" if under_atn else "DATA", value, note))

    for idx, line, new in edges(samples):
        t = idx * us
        level[line] = new

        # Stuck-line bookkeeping.
        if line == ATN:
            for other in range(5):
                if low_since[other] is not None:
                    atn_edge_since_low[other] = True
        if new == 0:
            low_since[line] = t
            atn_edge_since_low[line] = False
        elif low_since[line] is not None:
            dur = t - low_since[line]
            if dur >= stuck_ms * 1000 and (line == ATN or not atn_edge_since_low[line]):
                events.append(Event(low_since[line], "STUCK", None,
                                    f"{LINE_NAMES[line]} low {dur / 1000:.1f}ms"))
            low_since[line] = None

        if line == ATN:
            state = "IDLE"
            bits = []
            if new == 0:                      # a new ATN window starts
                flush_burst()
                jiffy_mode = False
                session_jiffy = False
            else:                             # ATN released: data phase
                jiffy_mode = session_jiffy
            continue

        if jiffy_mode and level[ATN] == 1:
            if line in (CLK, DATA):
                if burst and t - burst[1] > JIFFY_BURST_GAP_US:
                    flush_burst()
                if not burst:
                    burst = [t, t, 0]
                burst[1] = t
                burst[2] += 1
            continue

        if state == "IDLE":
            if line == CLK and new == 1:
                ready_send = t
                eoi = False
                jiffy_ans = None
                jiffy_marker = False
                if level[DATA] == 1:
                    listener_ready = t
                    state = "WAIT_CLKFALL"
                else:
                    state = "WAIT_LISTENER"
        elif state == "WAIT_LISTENER":
            if line == DATA and new == 1:
                listener_ready = t
                state = "WAIT_CLKFALL"
            elif line == CLK and new == 0:
                state = "IDLE"
        elif state == "WAIT_CLKFALL":
            if line == CLK and new == 0:
                eoi = (t - listener_ready) > EOI_US
                bits = []
                jiffy_low = None
                bit_low_at = t
                state = "BITS"
        elif state == "BITS":
            if line == CLK and new == 0:
                bit_low_at = t
            elif line == CLK and new == 1:
                if len(bits) == 7 and t - bit_low_at > JIFFY_MARKER_US:
                    jiffy_marker = True
                bits.append(level[DATA])
                if len(bits) == 8:
                    emit_byte(t)
                    if level[ATN] == 0 and jiffy_ans is not None:
                        session_jiffy = True
                    state = "IDLE"
            elif line == DATA and level[CLK] == 0 and len(bits) == 7:
                if new == 0:
                    jiffy_low = t
                elif jiffy_low is not None:
                    dur = t - jiffy_low
                    if JIFFY_ANS_MIN_US <= dur <= JIFFY_ANS_MAX_US:
                        jiffy_ans = dur
                    jiffy_low = None

    flush_burst()
    end = len(samples) * us
    for line in range(5):
        if low_since[line] is not None:
            dur = end - low_since[line]
            if dur >= stuck_ms * 1000 and (line == ATN or not atn_edge_since_low[line]):
                events.append(Event(low_since[line], "STUCK", None,
                                    f"{LINE_NAMES[line]} low {dur / 1000:.1f}ms (to end)"))
    events.sort(key=lambda e: e.t_us)
    return events


def write_vcd(samples, rate, path):
    us = 1_000_000 / rate
    ids = ["!", '"', "#", "$", "%"]
    with open(path, "w") as f:
        f.write("$timescale 1ns $end\n$scope module iec $end\n")
        for i, n in enumerate(LINE_NAMES):
            f.write(f"$var wire 1 {ids[i]} {n} $end\n")
        f.write("$upscope $end\n$enddefinitions $end\n#0\n")
        first = samples[0] if samples else 0x1F
        for i in range(5):
            f.write(f"{(first >> i) & 1}{ids[i]}\n")
        for idx, line, new in edges(samples):
            f.write(f"#{int(idx * us * 1000)}\n{new}{ids[line]}\n")


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("capture")
    ap.add_argument("--rate", type=int, default=2_000_000)
    ap.add_argument("--from", dest="t_from", type=float, default=None, help="seconds")
    ap.add_argument("--to", dest="t_to", type=float, default=None, help="seconds")
    ap.add_argument("--vcd", default=None)
    ap.add_argument("--stuck-ms", type=float, default=100.0)
    a = ap.parse_args(argv)

    with open(a.capture, "rb") as f:
        samples = f.read()
    lo = int(a.t_from * a.rate) if a.t_from is not None else 0
    hi = int(a.t_to * a.rate) if a.t_to is not None else len(samples)
    samples = samples[lo:hi]
    offset_us = lo * 1_000_000 / a.rate

    if a.vcd:
        write_vcd(samples, a.rate, a.vcd)
    for e in decode(samples, a.rate, a.stuck_ms):
        val = f"0x{e.value:02X}" if e.value is not None else "-   "
        print(f"t={(e.t_us + offset_us) / 1e6:.6f} {e.kind:<5} {val} {e.note}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
