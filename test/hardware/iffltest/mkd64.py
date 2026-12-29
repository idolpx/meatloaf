#!/usr/bin/env python3
# Copyright (c) 2026 Gennaro Tortone
# SPDX-License-Identifier: MIT
"""Build iffltest.d64: the test program and IFFLDATA, the file of data.

IFFLDATA is one IFFL file of N0SDOS: its file 0 starts at block 0, offset 0,
with the size as a counter that goes up to 0 (low, high), then the data.
Byte i of the data is (i & 0xFF) ^ (((i >> 8) * 0x35) & 0xFF).

usage: mkd64.py iffltest.prg iffltest.d64
"""
import sys

DATA_LEN = 32768


def sectors_in(track):
    return 21 if track <= 17 else 19 if track <= 24 else 18 if track <= 30 else 17


def offset(track, sector):
    return (sum(sectors_in(t) for t in range(1, track)) + sector) * 256


def iffl_data():
    counter = (65536 - DATA_LEN) & 0xFFFF
    data = bytearray([counter & 0xFF, counter >> 8])
    data += bytes((i & 0xFF) ^ (((i >> 8) * 0x35) & 0xFF) for i in range(DATA_LEN))
    return bytes(data)


class D64:
    def __init__(self):
        self.img = bytearray(174848)
        self.used = set()
        self.files = []
        self.next = (1, 0)

    def alloc(self):
        track, sector = self.next
        while True:
            if track == 18:
                track, sector = 19, 0
            if (track, sector) not in self.used:
                break
            sector += 1
            if sector >= sectors_in(track):
                track, sector = track + 1, 0
        self.used.add((track, sector))
        # interleave like the 1541 (10), wrapping in the track
        nxt = (sector + 10) % sectors_in(track)
        self.next = (track, nxt)
        if all((track, s) in self.used for s in range(sectors_in(track))):
            self.next = (track + 1 if track != 17 else 19, 0)
        return track, sector

    def add(self, name, data):
        blocks = []
        for i in range(0, len(data), 254):
            blocks.append(data[i:i + 254])
        ts = [self.alloc() for _ in blocks]
        for n, (chunk, (t, s)) in enumerate(zip(blocks, ts)):
            o = offset(t, s)
            if n + 1 < len(ts):
                self.img[o] = ts[n + 1][0]
                self.img[o + 1] = ts[n + 1][1]
            else:
                self.img[o] = 0
                self.img[o + 1] = len(chunk) + 1
            self.img[o + 2:o + 2 + len(chunk)] = chunk
        self.files.append((name, ts[0], len(ts)))

    def finish(self, disk_name, disk_id):
        bam = offset(18, 0)
        b = self.img
        b[bam:bam + 4] = bytes([18, 1, 0x41, 0])
        for t in range(1, 36):
            free = [s for s in range(sectors_in(t)) if (t, s) not in self.used]
            if t == 18:
                free = [s for s in free if s not in (0, 1)]
            bits = 0
            for s in free:
                bits |= 1 << s
            e = bam + 4 * t
            b[e] = len(free)
            b[e + 1:e + 4] = bytes([bits & 0xFF, (bits >> 8) & 0xFF, (bits >> 16) & 0xFF])
        b[bam + 0x90:bam + 0xAB] = b'\xa0' * 27
        b[bam + 0x90:bam + 0x90 + len(disk_name)] = disk_name
        b[bam + 0xA2:bam + 0xA4] = disk_id
        b[bam + 0xA5:bam + 0xA7] = b'2A'
        d = offset(18, 1)
        b[d] = 0
        b[d + 1] = 0xFF
        for n, (name, (t, s), blocks) in enumerate(self.files):
            e = d + n * 32
            b[e + 2] = 0x82                 # PRG, closed
            b[e + 3] = t
            b[e + 4] = s
            b[e + 5:e + 21] = b'\xa0' * 16
            b[e + 5:e + 5 + len(name)] = name
            b[e + 30] = blocks & 0xFF
            b[e + 31] = blocks >> 8
        return bytes(b)


def main():
    prg = open(sys.argv[1], 'rb').read()
    d = D64()
    d.add(b'IFFLTEST', prg)
    d.add(b'IFFLDATA', iffl_data())
    open(sys.argv[2], 'wb').write(d.finish(b'IFFLTEST', b'TT'))


if __name__ == '__main__':
    main()
