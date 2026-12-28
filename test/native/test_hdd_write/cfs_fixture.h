// Meatloaf - A Commodore 64/128 multi-device emulator
// https://github.com/idolpx/meatloaf
// Copyright(C) 2020 James Johnston
//
// Meatloaf is free software : you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// Meatloaf is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with Meatloaf. If not, see <http://www.gnu.org/licenses/>.

// A small, empty CFS 0.11 image, laid out as fusecfs reads one: boot sector at
// 0, partition directory at 1, one CFS partition of two 4096-sector groups
// (bitmap #1 active), deleted-files directory and root directory in its first
// group, and the partition-directory backup in the last sector.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace cfsfix {

const uint32_t PART_START = 64;
const uint32_t PART_SECTORS = 8192;
const uint32_t PART_END = PART_START + PART_SECTORS - 1;     // last sector (the @End pointer is PART_END+1, exclusive)
const uint32_t DELDIR = PART_START + 2;
const uint32_t ROOT = PART_START + 3;
const uint32_t LAST = PART_END + 1;           // backup partition directory
const uint32_t TOTAL = LAST + 1;

inline void lba(uint8_t* p, uint32_t v, uint8_t flags)
{
    p[0] = flags | 0x40 | ((v >> 24) & 0x0F);
    p[1] = v >> 16; p[2] = v >> 8; p[3] = v;
}

inline void markUsed(uint8_t* bam, uint32_t off) { bam[off >> 3] &= ~(0x80 >> (off & 7)); }

inline bool make(const char* path, bool writeable = true)
{
    std::vector<uint8_t> img((size_t)TOTAL * 512, 0);
    uint8_t* boot = &img[0];
    memcpy(boot + 0x08, "C64 CFS V 0.11B ", 16);
    lba(boot + 0x04, TOTAL, 0);                  // @Last disk sector = sector count
    lba(boot + 0x18, 1, 0);
    lba(boot + 0x1C, LAST, 0);
    memset(boot + 0x20, 0x20, 16);
    memcpy(boot + 0x20, "TESTDISK", 8);

    uint8_t pd[512];
    memset(pd, 0, sizeof pd);
    memcpy(pd, "WORK", 4);
    lba(pd + 0x10, PART_START, 0x80 | (writeable ? 0x10 : 0));
    lba(pd + 0x14, PART_END + 1, 0x10);          // TYPE 1 = CFS, @End exclusive
    lba(pd + 0x18, DELDIR, 0);
    lba(pd + 0x1C, ROOT, 0);                     // BITMAP bit 0: bitmap #1
    memcpy(&img[512], pd, 512);
    memcpy(&img[(size_t)LAST * 512], pd, 512);

    for (uint32_t g = PART_START; g <= PART_END; g += 4096)
    {
        uint8_t* bam = &img[(size_t)g * 512];
        memset(bam, 0xFF, 512);
        markUsed(bam, 0); markUsed(bam, 1);
        memcpy(&img[((size_t)g + 1) * 512], bam, 512);
    }
    uint8_t* bam0 = &img[(size_t)PART_START * 512];
    markUsed(bam0, DELDIR - PART_START); markUsed(bam0, ROOT - PART_START);
    memcpy(&img[((size_t)PART_START + 1) * 512], bam0, 512);

    uint8_t* root = &img[(size_t)ROOT * 512];
    memset(root, 0x20, 16); memcpy(root, "WORK", 4);
    lba(root + 0x10, ROOT, 0);
    root[0x18] = 0x3B; memcpy(root + 0x19, "DIR", 3);
    uint8_t* de = root + 32;
    memcpy(de, "%DELETED  FILES%", 16);
    lba(de + 0x14, DELDIR, 0x80);
    de[0x18] = 0xAB; memcpy(de + 0x19, "DIR", 3);

    uint8_t* dd = &img[(size_t)DELDIR * 512];
    memcpy(dd, "%DELETED  FILES%", 16);
    lba(dd + 0x10, DELDIR, 0);
    dd[0x18] = 0x2B; memcpy(dd + 0x19, "DIR", 3);

    FILE* f = fopen(path, "wb");
    if (!f) return false;
    bool ok = fwrite(img.data(), 1, img.size(), f) == img.size();
    fclose(f);
    return ok;
}

// Free sectors in the partition, read straight from bitmap #1.
inline uint32_t freeCount(const char* path)
{
    FILE* f = fopen(path, "rb");
    uint32_t n = 0;
    uint8_t b[512];
    for (uint32_t g = PART_START; g <= PART_END; g += 4096)
    {
        fseek(f, (long)g * 512, SEEK_SET);
        fread(b, 1, 512, f);
        for (int i = 0; i < 512; i++) n += __builtin_popcount(b[i]);
    }
    fclose(f);
    return n;
}

} // namespace cfsfix
