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

// IDE64 CFS (.hdd) WRITE support. Every procedure the CFS 0.11 spec leaves
// open is ported from fusecfs 2.0.4 (Kajtar Zsolt), the reference
// implementation:
//  - usage bitmap: one bit per sector of each 4096-sector group, MSB first,
//    SET = free; bits 0-1 are the group's two bitmap sectors; the ACTIVE one
//    is sector (root directory pointer BITMAP bit) of the group. Only the
//    active bitmap is written. Data sectors are taken from offset 128 of a
//    group onward when possible, directory and tree sectors from offset 2.
//  - block tree: see HDDMStream::treePath().
//  - data sectors: four interleaved 128-byte columns (as read).
//  - a scratch clears the entry's attribute byte to "free" and frees its
//    sectors; a directory sector left with no entries is unlinked from its
//    chain. Nothing is moved to the deleted-files directory, and the
//    partition directory and its backup are never written.
// New entries are written with CLOSED=0 and closed at close(), as the spec
// asks (fusecfs closes them at once).

#include "hdd.h"

#include <cstring>
#include <ctime>

namespace {
const uint8_t FTYPE_DEL = 0, FTYPE_PRG = 1, FTYPE_DIR = 3;
const uint8_t AT_CLOSED = 0x80, AT_DELETEABLE = 0x40, AT_READABLE = 0x20,
              AT_WRITEABLE = 0x10, AT_EXECUTEABLE = 0x08;

uint32_t ptrLba(const uint8_t *p)
{
    if ((p[0] & 0x40) == 0 && p[1] == 0 && p[2] == 0 && p[3] == 0)
        return 0;
    return ((uint32_t)(p[0] & 0x0F) << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

bool validCfsName(const std::string &n)
{
    if (n.empty() || n.size() > 16)
        return false;
    for (char c : n)
        if (c == '*' || c == '?' || c == ':' || c == '=' || c == ',')
            return false;
    return true;
}
} // namespace

uint8_t HDDMStream::treePath(uint32_t pos, uint32_t *digits)
{
    uint32_t m = pos / 65536, m2 = 0;
    uint8_t level = 0;
    while (m)
    {
        m--;
        m2 <<= 1; m2 |= m & 1; m >>= 1;
        m2 <<= 1; m2 |= m & 1; m >>= 1;
        m2 <<= 1; m2 |= m & 1; m >>= 1;
        level++;
    }
    *digits = m2;
    return level;
}

// The next-tree / next-directory pointer is sliced over the SLICE bits (5-4)
// of byte 0 of 16 consecutive 4-byte pointers (fusecfs get_treelink()).
uint32_t HDDMStream::getTreeLink(const uint8_t *g)
{
    uint8_t nb[4];
    const uint8_t *e = g + 64;
    for (int i = 0; i < 4; i++)
    {
        e -= 16;
        uint8_t c = (e[0] << 2) & 0xc0;
        c |= e[4] & 0x30;
        c |= (e[8] >> 2) & 0x0c;
        nb[i] = c | ((e[12] >> 4) & 0x03);
    }
    return ptrLba(nb);
}

void HDDMStream::setTreeLink(uint8_t *g, uint32_t lba)
{
    uint8_t nb[4] = {0, 0, 0, 0};
    if (lba)
    {
        nb[0] = 0x40 | ((lba >> 24) & 0x0F);
        nb[1] = lba >> 16; nb[2] = lba >> 8; nb[3] = lba;
    }
    uint8_t *e = g + 64;
    for (int j = 0; j < 4; j++)
    {
        unsigned c = nb[j] << 4;
        for (int i = 0; i < 4; i++)
        {
            e -= 4;
            e[0] = (e[0] & ~0x30) | (c & 0x30);
            c >>= 2;
        }
    }
}

uint32_t HDDMStream::getDirNext(const uint8_t *sector)
{
    uint8_t nb[4];
    const uint8_t *e = sector + 0x200;
    for (int i = 0; i < 4; i++)
    {
        e -= 0x80;
        uint8_t c = (e[0x14] << 2) & 0xc0;
        c |= e[0x34] & 0x30;
        c |= (e[0x54] >> 2) & 0x0c;
        nb[i] = c | ((e[0x74] >> 4) & 0x03);
    }
    return ptrLba(nb);
}

void HDDMStream::setDirNext(uint8_t *sector, uint32_t lba)
{
    uint8_t nb[4] = {0, 0, 0, 0};
    if (lba)
    {
        nb[0] = 0x40 | ((lba >> 24) & 0x0F);
        nb[1] = lba >> 16; nb[2] = lba >> 8; nb[3] = lba;
    }
    uint8_t *e = sector + 0x200;
    for (int j = 0; j < 4; j++)
    {
        unsigned c = nb[j] << 4;
        for (int i = 0; i < 4; i++)
        {
            e -= 0x20;
            e[0x14] = (e[0x14] & ~0x30) | (c & 0x30);
            c >>= 2;
        }
    }
}

void HDDMStream::setPointer(uint8_t *p, uint32_t lba)
{
    uint8_t keep = p[0] & 0xb0;            // HIDDEN, SLICE/NEXTS
    p[0] = keep | 0x40 | ((lba >> 24) & 0x0F);
    p[1] = lba >> 16; p[2] = lba >> 8; p[3] = lba;
}

// fusecfs fill_in_time()
void HDDMStream::fillTime(uint8_t *t, time_t when)
{
    struct tm tmv;
    localtime_r(&when, &tmv);
    int mon = tmv.tm_mon + 1;
    t[0] = (tmv.tm_sec % 60) | ((mon << 4) & 0xc0);
    t[1] = tmv.tm_min | (mon << 6);
    t[2] = ((tmv.tm_year - 80) % 100) | ((tmv.tm_hour << 3) & 0xc0);
    t[3] = tmv.tm_mday | (tmv.tm_hour << 5);
}

bool HDDMStream::writeSector(uint32_t lba, const uint8_t *buf)
{
    if (!containerStream->seek(lba * block_size))
        return false;
    if (containerStream->write(buf, block_size) != block_size)
        return false;
    // keep the read caches honest
    if (tree_cache_lba == lba) memcpy(tree_buf, buf, 512);
    if (data_cache_lba == lba) memcpy(data_buf, buf, 512);
    if (walk_lba == lba) memcpy(&dir_buf, buf, 512);
    return true;
}

// fusecfs find_free_sector(): search upward from near's group, then downward,
// data sectors first at group offset >= 128 (and >= near's offset), then
// anywhere from offset 2.
uint32_t HDDMStream::allocSector(uint32_t near, bool data)
{
    if (part_start_lba == 0 || part_end_lba <= part_start_lba)
        return 0;
    if (near < part_start_lba || near > part_end_lba)
        near = part_start_lba;

    uint8_t bam[512];
    for (int pass = 0; pass < 2; pass++)
    {
        bool d = data && pass == 0;
        uint32_t fraction = (near - part_start_lba) & 0xfff;
        uint32_t first = near - fraction;

        // upward
        for (uint32_t g = first; g <= part_end_lba; g += 4096)
        {
            uint32_t b = d ? 128 : 2;
            if (d && g == first && fraction > b) b = fraction;
            if (!readSector(g + part_bam, bam))
                continue;
            for (; b < 4096; b++)
            {
                uint8_t f = bam[b >> 3];
                if (f == 0) { b |= 7; continue; }
                if ((f << (b & 7)) & 0x80)
                {
                    bam[b >> 3] &= ~(0x80 >> (b & 7));
                    if (!writeSector(g + part_bam, bam))
                        return 0;
                    if (blocks_free_valid && blocks_free) blocks_free--;
                    return g + b;
                }
            }
        }
        // downward
        for (uint32_t g = first; g >= part_start_lba + 4096; )
        {
            g -= 4096;
            if (!readSector(g + part_bam, bam))
                continue;
            for (uint32_t b = d ? 128 : 2; b < 4096; b++)
            {
                uint8_t f = bam[b >> 3];
                if (f == 0) { b |= 7; continue; }
                if ((f << (b & 7)) & 0x80)
                {
                    bam[b >> 3] &= ~(0x80 >> (b & 7));
                    if (!writeSector(g + part_bam, bam))
                        return 0;
                    if (blocks_free_valid && blocks_free) blocks_free--;
                    return g + b;
                }
            }
        }
        if (!data)
            break;
    }
    return 0;
}

void HDDMStream::freeSector(uint32_t lba)
{
    if (lba < part_start_lba || lba > part_end_lba)
        return;
    uint32_t b = (lba - part_start_lba) & 0xfff;
    if (b < 2)
        return;
    uint32_t g = lba - b;
    uint8_t bam[512];
    if (!readSector(g + part_bam, bam))
        return;
    if (bam[b >> 3] & (0x80 >> (b & 7)))
        return;                                 // already free
    bam[b >> 3] |= 0x80 >> (b & 7);
    if (writeSector(g + part_bam, bam) && blocks_free_valid)
        blocks_free++;
}

// Frees a tree node's data sectors and subtrees, then the node.
void HDDMStream::freeTree(uint32_t tree, int level)
{
    if (tree == 0 || level > 8)
        return;
    uint8_t buf[512];
    if (!readSector(tree, buf))
        return;
    for (int i = 0; i < 128; i++)
    {
        uint32_t d = ptrLba(buf + i * 4);
        if (d) freeSector(d);
    }
    for (int k = 0; k < 8; k++)
    {
        uint32_t c = getTreeLink(buf + k * 64);
        if (c) freeTree(c, level + 1);
    }
    freeSector(tree);
}

// A free slot in the directory starting at dir_start_lba (an entry with
// CLOSED=0 and type DEL); appends a zeroed sector to the chain when full.
bool HDDMStream::findFreeSlot(uint32_t *dir_lba, uint8_t *slot)
{
    uint8_t buf[512];
    uint32_t lba = dir_start_lba, last = 0;
    int sectors = 0;
    while (lba)
    {
        if (!readSector(lba, buf))
            return false;
        sectors++;
        for (int i = 0; i < 16; i++)
            if ((buf[i * 32 + 0x18] & 0x87) == 0)
            {
                *dir_lba = lba;
                *slot = i;
                return true;
            }
        last = lba;
        lba = getDirNext(buf);
    }
    if (last == 0 || sectors >= 64)             // fusecfs extend_dir() limit
        return false;
    uint32_t fresh = allocSector(last, false);
    if (fresh == 0)
        return false;
    uint8_t zero[512];
    memset(zero, 0, sizeof(zero));
    if (!writeSector(fresh, zero))
        return false;
    if (!readSector(last, buf))
        return false;
    setDirNext(buf, fresh);
    if (!writeSector(last, buf))
        return false;
    *dir_lba = fresh;
    *slot = 0;
    return true;
}

// fusecfs delete_entry(): mark the slot free, or unlink a directory sector
// that would be left empty (never the first one).
bool HDDMStream::deleteEntry(uint32_t dir_lba, uint8_t slot, uint32_t prev_lba)
{
    uint8_t buf[512];
    if (!readSector(dir_lba, buf))
        return false;
    if (prev_lba)
    {
        bool empty = true;
        for (int i = 0; i < 16 && empty; i++)
        {
            uint8_t a = buf[i * 32 + 0x18];
            if (i != slot && (a & 0x80) && (a & 0x87) != 0x03)
                empty = false;
        }
        if (empty)
        {
            uint32_t next = getDirNext(buf);
            uint8_t pb[512];
            if (!readSector(prev_lba, pb))
                return false;
            setDirNext(pb, next);
            if (!writeSector(prev_lba, pb))
                return false;
            freeSector(dir_lba);
            return true;
        }
    }
    buf[slot * 32 + 0x18] &= 0x78;
    return writeSector(dir_lba, buf);
}

bool HDDMStream::beginFileWrite(std::string name)
{
    if (!part_writeable)
    {
        Debug_printv("CFS partition is read-only");
        return false;
    }
    std::string pet = mstr::toPETSCII2(name);
    if (!validCfsName(pet))
        return false;

    uint32_t dir_lba = 0;
    uint8_t slot = 0;
    if (!findFreeSlot(&dir_lba, &slot))
        return false;
    uint32_t tree = allocSector(dir_lba, false);
    if (tree == 0)
        return false;
    uint8_t zero[512];
    memset(zero, 0, sizeof(zero));
    if (!writeSector(tree, zero))
    {
        freeSector(tree);
        return false;
    }

    uint8_t buf[512];
    if (!readSector(dir_lba, buf))
    {
        freeSector(tree);
        return false;
    }
    uint8_t *e = buf + slot * 32;
    memset(e, 0, 16);
    memcpy(e, pet.data(), pet.size());
    memset(e + 0x10, 0, 4);
    e[0x14] &= ~0x80;
    setPointer(e + 0x14, tree);
    // Not closed yet: closed with its size at close().
    e[0x18] = AT_DELETEABLE | AT_READABLE | AT_WRITEABLE | FTYPE_PRG;
    const char *type = create_type == 1 ? "SEQ" : create_type == 3 ? "USR" : "PRG";
    memcpy(e + 0x19, type, 3);
    fillTime(e + 0x1c, time(nullptr));
    if (!writeSector(dir_lba, buf))
    {
        freeSector(tree);
        return false;
    }

    creating = true;
    wr_dir_lba = dir_lba;
    wr_slot = slot;
    wr_tree = tree;
    wr_size = 0;
    wr_last_block = tree;
    wr_last_tree = tree;
    file_tree.b[0] = 0x40 | ((tree >> 24) & 0x0F);
    file_tree.b[1] = tree >> 16; file_tree.b[2] = tree >> 8; file_tree.b[3] = tree;
    _position = 0;
    _size = 0;
    seekCalled = true;
    return true;
}

// fusecfs cfs011_write(), one sector-sized piece at a time.
uint32_t HDDMStream::writeFile(uint8_t *buf, uint32_t size)
{
    if (!creating)
        return 0;
    uint32_t done = 0;
    while (done < size)
    {
        uint32_t pos = _position + done;
        uint32_t in = pos & 511;
        uint32_t n = std::min<uint32_t>(size - done, 512 - in);

        // walk / grow the tree to the node holding this 64 KB block
        uint32_t digits = 0;
        uint8_t level = treePath(pos, &digits);
        uint32_t node = wr_tree;
        uint8_t tb[512];
        while (level)
        {
            if (!readSector(node, tb))
                goto fail;
            uint32_t child = getTreeLink(tb + (digits & 7) * 64);
            if (child == 0)
            {
                child = allocSector(wr_last_tree, false);
                if (child == 0)
                    goto full;
                uint8_t zero[512];
                memset(zero, 0, sizeof(zero));
                if (!writeSector(child, zero))
                    goto fail;
                if (!readSector(node, tb))
                    goto fail;
                setTreeLink(tb + (digits & 7) * 64, child);
                if (!writeSector(node, tb))
                    goto fail;
                wr_last_tree = child;
            }
            node = child;
            digits >>= 3;
            level--;
        }

        {
            if (!readSector(node, tb))
                goto fail;
            uint8_t *dp = tb + ((pos >> 9) & 127) * 4;
            uint32_t data = ptrLba(dp);
            uint8_t sb[512];
            if (data == 0)
            {
                data = allocSector(wr_last_block, true);
                if (data == 0)
                    goto full;
                setPointer(dp, data);
                if (!writeSector(node, tb))
                    goto fail;
                memset(sb, 0, sizeof(sb));
            }
            else if (n != 512 && !readSector(data, sb))
                goto fail;
            for (uint32_t j = 0; j < n; j++)
            {
                uint32_t i = in + j;
                sb[(i >> 7) + ((i & 0x7f) << 2)] = buf[done + j];
            }
            if (!writeSector(data, sb))
                goto fail;
            wr_last_block = data;
        }
        done += n;
        if (_position + done > wr_size)
            wr_size = _position + done;
    }
    _size = wr_size;
    return done;

full:
    Debug_printv("CFS disk full after %lu bytes", (unsigned long)(_position + done));
    _error = ENOSPC;
    return done;
fail:
    _error = EIO;
    return done;
}

bool HDDMStream::finalizeFileWrite()
{
    uint8_t buf[512];
    if (!readSector(wr_dir_lba, buf))
        return false;
    uint8_t *e = buf + wr_slot * 32;
    e[0x10] = wr_size; e[0x11] = wr_size >> 8; e[0x12] = wr_size >> 16; e[0x13] = wr_size >> 24;
    e[0x18] |= AT_CLOSED;
    fillTime(e + 0x1c, time(nullptr));
    return writeSector(wr_dir_lba, buf);
}

void HDDMStream::close()
{
    if (creating)
    {
        creating = false;
        if (_error)
        {
            // A failed write leaves nothing behind: entry and every sector.
            freeTree(wr_tree, 0);
            uint8_t buf[512];
            if (readSector(wr_dir_lba, buf))
            {
                buf[wr_slot * 32 + 0x18] &= 0x78;
                writeSector(wr_dir_lba, buf);
            }
        }
        else
            finalizeFileWrite();
    }
    MMediaStream::close();
}

bool HDDMStream::removeFile(std::string path)
{
    if (!part_writeable)
        return false;
    if (resolvePath(path) != PATH_FILE)
        return false;
    if ((entry.attributes & AT_DELETEABLE) == 0)
        return false;
    uint32_t tree = entry.pointer.getLBA();
    uint8_t type = entry.attributes & 0x07;
    if (!deleteEntry(entry_dir_lba, entry_slot, entry_prev_lba))
        return false;
    if (type == 1 || type == 2)
        freeTree(tree, 0);
    else if (type == 4 && tree)
        freeSector(tree);
    restartDirWalk();
    return true;
}

bool HDDMStream::renameFile(std::string path, std::string new_name)
{
    if (!part_writeable)
        return false;
    std::string pet = mstr::toPETSCII2(new_name);
    if (!validCfsName(pet))
        return false;
    PathResult r = resolvePath(path);
    if (r == PATH_NOT_FOUND)
        return false;
    // resolvePath() entered a directory: its entry is still the one found
    uint32_t dir_lba = entry_dir_lba;
    uint8_t slot = entry_slot;
    uint8_t buf[512];
    if (!readSector(dir_lba, buf))
        return false;
    uint8_t *e = buf + slot * 32;
    memset(e, 0, 16);
    memcpy(e, pet.data(), pet.size());
    if (!writeSector(dir_lba, buf))
        return false;
    if (r == PATH_DIR && dir_start_lba)
    {
        // the directory's own label carries its name, $20 padded
        uint8_t lb[512];
        if (readSector(dir_start_lba, lb) && (lb[0x18] & 0x87) == FTYPE_DIR)
        {
            memset(lb, 0x20, 16);
            memcpy(lb, pet.data(), pet.size());
            writeSector(dir_start_lba, lb);
        }
    }
    restartDirWalk();
    return true;
}

uint8_t HDDMStream::makeDirectory(std::string path)
{
    auto parts = splitPath(path);
    if (parts.empty())
        return 30;
    std::string parent;
    for (size_t i = 0; i + 1 < parts.size(); i++)
    {
        if (i) parent += '/';
        parent += parts[i];
    }
    if (!seekDirectory(parent))
        return 62;
    if (!part_writeable)
        return 26;
    std::string pet = mstr::toPETSCII2(parts.back());
    if (!validCfsName(pet))
        return 30;
    if (seekEntry(parts.back()))
        return 63;

    uint32_t this_dir = dir_start_lba;
    uint32_t dir_lba = 0;
    uint8_t slot = 0;
    if (!findFreeSlot(&dir_lba, &slot))
        return 72;
    uint32_t fresh = allocSector(dir_lba, false);
    if (fresh == 0)
        return 72;

    time_t now = time(nullptr);
    uint8_t lb[512];
    memset(lb, 0, sizeof(lb));
    memset(lb, 0x20, 16);
    memcpy(lb, pet.data(), pet.size());
    setPointer(lb + 0x10, fresh);
    setPointer(lb + 0x14, this_dir);
    lb[0x18] = AT_DELETEABLE | AT_READABLE | AT_WRITEABLE | AT_EXECUTEABLE | FTYPE_DIR;
    memcpy(lb + 0x19, "DIR", 3);
    fillTime(lb + 0x1c, now);
    if (!writeSector(fresh, lb))
    {
        freeSector(fresh);
        return 72;
    }

    uint8_t buf[512];
    if (!readSector(dir_lba, buf))
    {
        freeSector(fresh);
        return 72;
    }
    uint8_t *e = buf + slot * 32;
    memset(e, 0, 16);
    memcpy(e, pet.data(), pet.size());
    memset(e + 0x10, 0, 4);
    e[0x14] &= ~0x80;
    setPointer(e + 0x14, fresh);
    e[0x18] = AT_CLOSED | AT_DELETEABLE | AT_READABLE | AT_WRITEABLE | AT_EXECUTEABLE | FTYPE_DIR;
    memcpy(e + 0x19, "DIR", 3);
    fillTime(e + 0x1c, now);
    if (!writeSector(dir_lba, buf))
    {
        freeSector(fresh);
        return 72;
    }
    restartDirWalk();
    return 0;
}

int HDDMStream::removeDirectory(std::string path)
{
    if (!part_writeable)
        return -1;
    if (resolvePath(path) != PATH_DIR)
        return -1;
    if ((entry.attributes & AT_DELETEABLE) == 0)
        return -1;
    uint32_t dir_lba = entry_dir_lba, prev = entry_prev_lba;
    uint8_t slot = entry_slot;
    uint32_t root = dir_start_lba;              // resolvePath() entered it

    // fusecfs is_dir_empty() over the whole chain
    uint8_t buf[512];
    for (uint32_t lba = root; lba; lba = getDirNext(buf))
    {
        if (!readSector(lba, buf))
            return -1;
        for (int i = 0; i < 16; i++)
        {
            uint8_t a = buf[i * 32 + 0x18];
            if ((a & 0x80) != 0 && (a & 0x87) != 0x03)
                return 0;
        }
    }
    if (!deleteEntry(dir_lba, slot, prev))
        return -1;
    uint32_t lba = root;
    while (lba)
    {
        if (!readSector(lba, buf))
            break;
        uint32_t next = getDirNext(buf);
        freeSector(lba);
        lba = next;
    }
    restartDirWalk();
    return 1;
}

/********************************************************
 * HDDMFile writes
 ********************************************************/

std::shared_ptr<HDDMStream> HDDMFile::openForUpdate()
{
    normalizePath();
    std::string keep = pathInStream;
    pathInStream.clear();
    auto stream = std::static_pointer_cast<HDDMStream>(
        getSourceStream(std::ios_base::in | std::ios_base::out));
    pathInStream = keep;
    if (stream == nullptr || !stream->isOpen())
        return nullptr;
    applyPartition(stream);
    if (!stream->seekDirectory(""))
        return nullptr;
    return stream;
}

static void hddDisposeListings(const std::string &url)
{
    ImageBroker::disposeFor("hdd", url);
}

bool HDDMFile::remove()
{
    if (pathInStream.empty() || pathInStream == "/")
        return MFile::remove();
    auto stream = openForUpdate();
    if (stream == nullptr)
        return false;
    bool ok = stream->removeFile(pathInStream);
    stream->close();
    if (ok)
        hddDisposeListings(url);
    return ok;
}

bool HDDMFile::rename(std::string dest)
{
    if (pathInStream.empty() || pathInStream == "/")
        return MFile::rename(dest);
    auto stream = openForUpdate();
    if (stream == nullptr)
        return false;
    bool ok = stream->renameFile(pathInStream, dest);
    stream->close();
    if (ok)
        hddDisposeListings(url);
    return ok;
}

bool HDDMFile::mkDir()
{
    if (pathInStream.empty() || pathInStream == "/")
        return MFile::mkDir();
    auto stream = openForUpdate();
    if (stream == nullptr)
        return false;
    uint8_t st = stream->makeDirectory(pathInStream);
    last_status = st;
    stream->close();
    if (st == 0)
        hddDisposeListings(url);
    return st == 0;
}

bool HDDMFile::rmDir()
{
    if (pathInStream.empty() || pathInStream == "/")
        return MFile::rmDir();
    auto stream = openForUpdate();
    if (stream == nullptr)
        return false;
    int n = stream->removeDirectory(pathInStream);
    stream->close();
    if (n > 0)
        hddDisposeListings(url);
    return n > 0;
}
