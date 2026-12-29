#!/usr/bin/env python3
# Copyright (c) 2026 Gennaro Tortone
# SPDX-License-Identifier: MIT
"""Put the test program on a copy of the disk of Sky Shark, for key 3.

The disk itself is not in the repository: give the path of yours. The copy
gets IFFLTEST as one more file, in free blocks of the disk; nothing else of
it changes, so Meatloaf finds the IFFL file -SKY SHARK 100%- where the game
does.

usage: skyshark.py skyshark.d64 iffltest.prg iffltest_skyshark.d64
"""
import sys

D64_SIZE = 174848
IFFL_NAME = b'-SKY SHARK 100%-'


def sectors_in(track):
    return 21 if track <= 17 else 19 if track <= 24 else 18 if track <= 30 else 17


def offset(track, sector):
    return (sum(sectors_in(t) for t in range(1, track)) + sector) * 256


class Disk:
    def __init__(self, img):
        if len(img) != D64_SIZE:
            sys.exit('not a 35 track d64 without error bytes')
        self.img = bytearray(img)
        self.bam = offset(18, 0)

    def is_free(self, track, sector):
        e = self.bam + 4 * track
        return self.img[e + 1 + sector // 8] & (1 << (sector % 8)) != 0

    def use(self, track, sector):
        e = self.bam + 4 * track
        self.img[e + 1 + sector // 8] &= ~(1 << (sector % 8)) & 0xFF
        self.img[e] -= 1

    def alloc(self, track, sector):
        """The next free block from track/sector on, interleave 10 as the 1541"""
        tracks = [t for t in range(track, 36) if t != 18] + \
                 [t for t in range(1, track) if t != 18]
        for t in tracks:
            n = sectors_in(t)
            start = sector % n if t == track else 0
            for i in range(n):
                s = (start + i * 10) % n
                # a step of 10 can miss sectors when n and 10 share a factor
                for k in range(n):
                    if self.is_free(t, (s + k) % n):
                        s = (s + k) % n
                        self.use(t, s)
                        return t, s
        sys.exit('the disk is full')

    def entries(self):
        t, s = 18, 1
        while t:
            o = offset(t, s)
            for i in range(8):
                yield o + i * 32
            t, s = self.img[o], self.img[o + 1]

    def find(self, name):
        for e in self.entries():
            if self.img[e + 2] and self.img[e + 5:e + 21].rstrip(b'\xa0') == name:
                return e
        return None

    def add(self, name, data):
        if self.find(name) is not None:
            sys.exit(name.decode() + ' is on the disk already')
        slot = next((e for e in self.entries() if self.img[e + 2] == 0), None)
        if slot is None:
            sys.exit('no room in the directory')
        chunks = [data[i:i + 254] for i in range(0, len(data), 254)]
        blocks = []
        t, s = 17, 0
        for _ in chunks:
            t, s = self.alloc(t, s)
            blocks.append((t, s))
            s += 10
        for n, (chunk, (t, s)) in enumerate(zip(chunks, blocks)):
            o = offset(t, s)
            self.img[o:o + 256] = bytes(256)
            if n + 1 < len(blocks):
                self.img[o:o + 2] = bytes(blocks[n + 1])
            else:
                self.img[o:o + 2] = bytes([0, len(chunk) + 1])
            self.img[o + 2:o + 2 + len(chunk)] = chunk
        self.img[slot + 2] = 0x82               # PRG, closed
        self.img[slot + 3:slot + 5] = bytes(blocks[0])
        self.img[slot + 5:slot + 21] = name.ljust(16, b'\xa0')
        self.img[slot + 21:slot + 30] = bytes(9)
        self.img[slot + 30] = len(blocks) & 0xFF
        self.img[slot + 31] = len(blocks) >> 8


def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    disk = Disk(open(sys.argv[1], 'rb').read())
    if disk.find(IFFL_NAME) is None:
        sys.exit('no ' + IFFL_NAME.decode() + ': not the disk of Sky Shark')
    disk.add(b'IFFLTEST', open(sys.argv[2], 'rb').read())
    open(sys.argv[3], 'wb').write(disk.img)


if __name__ == '__main__':
    main()
