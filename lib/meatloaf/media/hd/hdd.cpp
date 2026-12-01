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

#include "hdd.h"

#include "../../../utils/endianness.h"
#include "../../../../include/cbm_defines.h"   // ST_* DOS status codes
#include "../file/rel.h"
#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <unistd.h>
#include <cstring>
#include <ctime>
#include <map>
#include <memory>

/********************************************************
 * Utility Functions
 ********************************************************/

time_t HDDMStream::DirectoryEntry::getTimestamp() const
{
    // Decode packed timestamp (4 bytes)
    // Byte 0: Month HIGH (bits 7-6) + Seconds (0-59)
    // Byte 1: Month LOW (bits 7-6) + Minutes (0-59)
    // Byte 2: Hour HIGH (bits 7-6) + Year (0-63, base 1980)
    // Byte 3: Hour LOW (bits 7-5) + Day (1-31)

    uint8_t seconds = timestamp[0] & 0x3F;
    uint8_t month_hi = (timestamp[0] >> 6) & 0x03;

    uint8_t minutes = timestamp[1] & 0x3F;
    uint8_t month_lo = (timestamp[1] >> 6) & 0x03;

    uint8_t year = timestamp[2] & 0x3F;
    uint8_t hour_hi = (timestamp[2] >> 6) & 0x03;

    uint8_t day = timestamp[3] & 0x1F;
    uint8_t hour_lo = (timestamp[3] >> 5) & 0x07;

    uint8_t month = (month_hi << 2) | month_lo;  // 1-12
    uint8_t hour = (hour_hi << 3) | hour_lo;     // 0-23

    // Convert to tm structure
    std::tm t = {};
    t.tm_sec = seconds;
    t.tm_min = minutes;
    t.tm_hour = hour;
    t.tm_mday = day;
    t.tm_mon = month - 1;  // tm_mon is 0-11
    t.tm_year = (1980 + year) - 1900;  // tm_year is years since 1900

    return mktime(&t);
}

// Split an in-image path on '/' (a literal '/' in a filename is encoded
// as '\' in the URL and restored per-component by seekEntry)
static std::vector<std::string> splitPathComponents(const std::string &path)
{
    std::vector<std::string> parts;
    size_t start = 0;
    while (start < path.size())
    {
        size_t p = path.find('/', start);
        if (p == std::string::npos)
            p = path.size();
        if (p > start)
            parts.push_back(path.substr(start, p - start));
        start = p + 1;
    }
    return parts;
}

std::vector<std::string> HDDMStream::splitPath(const std::string &path)
{
    return splitPathComponents(path);
}

static std::string trimEntryName(const char *name, size_t max, char pad)
{
    std::string s(name, max);
    size_t e = s.find(pad);
    if (e != std::string::npos)
        s.resize(e);
    return s;
}

/********************************************************
 * Streams
 ********************************************************/

bool HDDMStream::readSector(uint32_t lba, uint8_t *buf)
{
    if (!containerStream->seek(lba * block_size))
        return false;
    return readContainer(buf, block_size) == block_size;
}

bool HDDMStream::readHeader()
{
    // Read boot sector (sector 0)
    containerStream->seek(0);
    if (readContainer((uint8_t*)&boot_sector, sizeof(BootSector)) != sizeof(BootSector))
    {
        Debug_printv("Failed to read boot sector");
        return false;
    }

    // Validate CFS signature
    if (strncmp(boot_sector.id, "C64 CFS", 7) != 0)
    {
        Debug_printv("Invalid CFS signature: %.16s", boot_sector.id);
        return false;
    }

    header.id = std::string(boot_sector.id, 16);
    header.disk_label = std::string(boot_sector.disk_label, 16);
    while (!header.disk_label.empty() && header.disk_label.back() == ' ')
        header.disk_label.pop_back();

    // Read the partition directory (one sector, 16 x 32-byte entries)
    uint32_t part_dir_lba = boot_sector.part_dir.getLBA();
    uint8_t sector[512];
    if (!readSector(part_dir_lba, sector))
    {
        Debug_printv("Failed to read partition directory at LBA %lu", part_dir_lba);
        return false;
    }
    memcpy(partition_entries, sector, sizeof(partition_entries));

    header.partition_count = 0;
    for (int i = 0; i < 16; i++)
    {
        if (partition_entries[i].isValid())
        {
            header.partition_count++;
            Debug_printv("Partition %d: [%.16s] Type:%d Root:%lu",
                i, partition_entries[i].name, partition_entries[i].getType(),
                partition_entries[i].root_dir.getLBA());
        }
    }

    Debug_printv("CFS label[%s] partitions[%d] default[%d]",
        header.disk_label.c_str(), header.partition_count, boot_sector.default_partition);

    header_read = true;
    return true;
}

// @End of partition is EXCLUSIVE (fusecfs: sector < end; real images put
// the backup partition directory exactly at the last partition's end).
void HDDMStream::setPartitionExtent(uint32_t start, uint32_t end, uint8_t bam, bool writeable)
{
    part_bam = bam;
    part_writeable = writeable;
    if (start == part_start_lba && end == part_end_lba)
        return;     // same partition, keep the cached free count

    part_start_lba = start;
    part_end_lba = end;
    blocks_free_valid = false;
}

// CFS lays a partition out in repeating groups of 4096 sectors: a usage
// bitmap sector, a backup copy of it, then 4094 data sectors. One bitmap
// sector describes all 4094 of its own group - byte 0 carries 6 bits, bytes
// 1-511 carry 8 each (6 + 511*8 = 4094) - and a SET bit means FREE.
//
// The two spare bits of byte 0 are unused and, like every sector outside the
// partition, must be recorded as USED (0), which is what lets this simply
// count set bits across the whole sector: the spec does not state the bit
// order within a byte, and a plain popcount does not depend on it.
uint32_t HDDMStream::countFreeBlocks()
{
    if (blocks_free_valid)
        return blocks_free;

    blocks_free = 0;
    blocks_free_valid = true;   // don't retry a failed walk on every listing

    if (part_start_lba == 0 || part_end_lba < part_start_lba)
        return 0;

    uint8_t buf[512];
    uint32_t groups = 0;
    for (uint32_t base = part_start_lba; base < part_end_lba; base += 4096)   // @End is exclusive
    {
        if (!readSector(base + part_bam, buf))
        {
            Debug_printv("usage bitmap read failed at LBA %lu", base);
            break;
        }

        for (int i = 0; i < 512; i++)
            blocks_free += __builtin_popcount(buf[i]);
        groups++;

        // The count is only ever DISPLAYED through a 16-bit "BLOCKS FREE"
        // line, so once it is past that there is nothing more to learn -
        // and a bitmap sector every 4096 sectors means a 1 GB partition
        // otherwise costs ~500 seek+read round trips on SD (~25 s on the
        // first listing). A mostly empty partition passes the limit within
        // ~16 groups; a small one is walked in full anyway.
        if (blocks_free > 65535)
            break;
    }

    Debug_printv("free blocks[%lu] from [%lu] bitmap group(s)",
                 (unsigned long)blocks_free, (unsigned long)groups);
    return blocks_free;
}

bool HDDMStream::selectPartitionByName(std::string name)
{
    const PartitionEntry *sel = nullptr;

    if (name.empty())
    {
        // Default partition from the boot sector, else first valid CFS one
        uint8_t dp = boot_sector.default_partition & 0x0F;
        if (partition_entries[dp].isValid() && partition_entries[dp].isCFS())
            sel = &partition_entries[dp];
        else
        {
            for (int i = 0; i < 16; i++)
            {
                if (partition_entries[i].isValid() && partition_entries[i].isCFS())
                {
                    sel = &partition_entries[i];
                    break;
                }
            }
        }
    }
    else
    {
        bool wildcard = (mstr::contains(name, "*") || mstr::contains(name, "?"));
        for (int i = 0; i < 16; i++)
        {
            if (!partition_entries[i].isValid())
                continue;
            std::string pn = mstr::toUTF8(trimEntryName(partition_entries[i].name, 16, '\0'));
            if (mstr::compareFilename(pn, name, wildcard))
            {
                if (!partition_entries[i].isCFS())
                    return false; // only CFS partitions are browsable
                sel = &partition_entries[i];
                break;
            }
        }
    }

    if (!sel)
        return false;

    partition_list = false;
    dir_start_lba = sel->root_dir.getLBA();
    dir_label = trimEntryName(sel->name, 16, '\0');
    setPartitionExtent(sel->start.getLBA(), sel->end.getLBA(),
                       sel->root_dir.b[0] >> 7, (sel->start.b[0] & 0x10) != 0);
    restartDirWalk();
    entry_index = 0;

    //Debug_printv("selected partition [%s] root[%lu]", dir_label.c_str(), dir_start_lba);
    return true;
}

// 'number' is 1-based and counts only VALID entries - identical to the walk
// in seekPartitionEntry(), and it must stay identical, or the registry and
// the stream would disagree about which partition a number names. 0 is not a
// partition: it means "the currently selected one", which the caller has
// already resolved before reaching here.
bool HDDMStream::selectPartitionByNumber(uint8_t number)
{
    if (number == 0)
        return false;

    uint8_t count = 0;
    for (int i = 0; i < 16; i++)
    {
        const PartitionEntry &pe = partition_entries[i];
        if (!pe.isValid())
            continue;

        if (++count != number)
            continue;

        if (!pe.isCFS())
            return false;   // listed, but not browsable

        partition_list = false;
        dir_start_lba = pe.root_dir.getLBA();
        dir_label = trimEntryName(pe.name, 16, '\0');
        setPartitionExtent(pe.start.getLBA(), pe.end.getLBA(),
                           pe.root_dir.b[0] >> 7, (pe.start.b[0] & 0x10) != 0);
        restartDirWalk();
        entry_index = 0;
        return true;
    }
    return false;
}

bool HDDMStream::seekPartitionEntry(uint16_t index)
{
    if (index == 0)
        return false;

    uint16_t count = 0;
    for (int i = 0; i < 16; i++)
    {
        const PartitionEntry &pe = partition_entries[i];
        if (!pe.isValid())
            continue;
        count++;
        if (count == index)
        {
            entry.filename = trimEntryName(pe.name, 16, '\0');
            entry.size = 0;
            if (pe.end.getLBA() >= pe.start.getLBA())
                entry.size = (pe.end.getLBA() - pe.start.getLBA()) * block_size;
            entry.type = pe.isCFS() ? "DIR" : (pe.isGEOS() ? "GEO" : "???");
            entry.attributes = 0;
            entry.timestamp = 0;
            entry.pointer = pe.root_dir;
            entry.is_directory = pe.isCFS();
            entry.is_hidden = pe.isHidden();
            entry_index = index;
            return true;
        }
    }
    return false;
}

bool HDDMStream::readDirSector(uint32_t lba)
{
    if (!readSector(lba, (uint8_t*)&dir_buf))
    {
        Debug_printv("Failed to read directory sector at LBA %lu", lba);
        walk_lba = 0;
        return false;
    }
    walk_lba = lba;
    return true;
}

// The @Next directory sector pointer is sliced into 2-bit NEXTS fields of
// the 16 entry pointers: byte 3 from entries 1-4, byte 2 from entries 5-8,
// byte 1 from entries 9-12, byte 0 from entries 13-16 (MSB first each).
uint32_t HDDMStream::nextDirSector()
{
    uint8_t nb[4] = {0, 0, 0, 0};
    for (int e = 0; e < 16; e++)
        nb[3 - (e >> 2)] |= dir_buf.entries[e].pointer.slice() << (6 - 2 * (e & 3));

    if (nb[0] == 0 && nb[1] == 0 && nb[2] == 0 && nb[3] == 0)
        return 0; // end of directory

    Pointer p;
    memcpy(p.b, nb, 4);
    return p.getLBA();
}

void HDDMStream::restartDirWalk()
{
    walk_lba = 0;
    walk_prev_lba = 0;
    walk_pos = 0;
    walk_count = 0;
}

bool HDDMStream::seekEntry(uint16_t index)
{
    if (partition_list)
        return seekPartitionEntry(index);

    if (index == 0 || dir_start_lba == 0)
        return false;

    // Restart the walk when seeking backwards or when nothing is loaded
    if (index <= walk_count || walk_lba == 0)
    {
        restartDirWalk();
        if (!readDirSector(dir_start_lba))
            return false;
    }

    while (true)
    {
        if (walk_pos >= 16)
        {
            uint32_t nxt = nextDirSector();
            if (nxt == 0)
                return false;
            uint32_t prev = walk_lba;
            if (!readDirSector(nxt))
                return false;
            walk_prev_lba = prev;
            walk_pos = 0;
        }

        const DirectoryEntry &de = dir_buf.entries[walk_pos++];

        if (de.isLabel())
        {
            dir_label = trimEntryName(de.filename, 16, ' ');
            continue;
        }
        if (de.isFree())
            continue;

        walk_count++;
        if (walk_count < index)
            continue;

        // Fill in the friendly entry structure
        entry.filename = trimEntryName(de.filename, 16, '\0');
        if (de.isRELFile())
            entry.size = (uint32_t)de.info[0] | ((uint32_t)de.info[1] << 8) | ((uint32_t)de.info[2] << 16);
        else if (de.isNormalFile())
            entry.size = de.getFilesize();
        else
            entry.size = 0;
        entry.type = trimEntryName(de.type_str, 3, '\0');
        if (entry.type.empty())
        {
            switch (de.getFileType())
            {
                case 0: entry.type = "del"; break;
                case 1: entry.type = "prg"; break;
                case 2: entry.type = "rel"; break;
                case 3: entry.type = "dir"; break;
                case 4: entry.type = "lnk"; break;
                default: entry.type = "???"; break;
            }
        }
        entry.attributes = de.attributes;
        entry.timestamp = de.getTimestamp();
        entry.pointer = de.pointer;
        entry.is_directory = de.isDirectory();
        entry.is_hidden = de.pointer.isHidden() || !de.isClosed();

        entry_index = index;
        entry_dir_lba = walk_lba;
        entry_slot = walk_pos - 1;
        entry_prev_lba = walk_prev_lba;

        // Debug_printv("Entry[%d]: %s Type:%s Size:%lu IsDir:%d IsHidden:%d",
        //              index, entry.filename.c_str(), entry.type.c_str(), entry.size, entry.is_directory, entry.is_hidden);

        return true;
    }
}

bool HDDMStream::seekEntry(std::string filename)
{
    if (filename.empty())
        return false;

    mstr::replaceAll(filename, "\\", "/");
    filename = mstr::toPETSCII2(filename); // CFS uses ASCII, but the stream is PETSCII
    bool wildcard = (mstr::contains(filename, "*") || mstr::contains(filename, "?"));

    // "*" (or any all-wildcard pattern) is the CBM "first entry" idiom and it
    // means the first loadable FILE: a CFS partition root typically opens with
    // the %DELETED FILES% directory, so LOAD"*" must skip directories and
    // separators to reach the first real file. Mirrors D64MStream::seekEntry(),
    // which skips DEL entries for the same reason. A pattern that carries real
    // name characters ("GAM*") is left alone so it can still match a
    // subdirectory for cd.
    bool files_only = wildcard &&
                      filename.find_first_not_of("*?") == std::string::npos;

    uint16_t index = 1;
    while (seekEntry(index))
    {
        if (files_only && (entry.is_directory || (entry.attributes & 0x07) == 0))
        {
            index++;
            continue;
        }

        if (mstr::compareFilename(entry.filename, filename, wildcard))
            return true;

        index++;
    }

    //Debug_printv("File not found: %s", filename.c_str());
    return false;
}

bool HDDMStream::enterDirectory(std::string name)
{
    if (!seekEntry(name))
        return false;
    if (!entry.is_directory)
        return false;

    dir_start_lba = entry.pointer.getLBA();
    if (dir_start_lba == 0)
        return false;

    // Name the directory we just entered. dir_label is otherwise only written
    // when the WALK finds a label entry, so a subdirectory that has none - an
    // empty one always does - kept whatever the parent or partition set, and a
    // listing of it announced the wrong directory. A real label entry found
    // during the walk still overrides this.
    dir_label = entry.filename;

    restartDirWalk();
    entry_index = 0;
    return true;
}

// The partition this stream treats as its root: whatever HDDMFile put in
// selected_partition, else the boot sector's default partition, else the
// first valid CFS partition (which is what selectPartitionByName("") does).
bool HDDMStream::selectCurrentPartition()
{
    if (selected_partition != 0 && selectPartitionByNumber(selected_partition))
        return true;

    return selectPartitionByName("");
}

bool HDDMStream::seekDirectory(std::string path)
{
    // The whole CFS geometry lives in the boot sector and partition directory,
    // and the constructor no longer reads them. Every path walk enters here,
    // so this is where a stream that has not been through a directory listing
    // gets its header - without it the partition table is empty and every
    // path resolves to "not found".
    if (!header_read && !readHeader())
        return false;

    // Reset to the image root: the partition list
    partition_list = true;
    dir_start_lba = 0;
    dir_label.clear();
    restartDirWalk();
    entry_index = 0;

    auto parts = splitPathComponents(path);
    size_t i = 0;

    // The image root is the SELECTED partition's directory, matching the CMD
    // HD/FD behaviour and a real drive. The partition list is served only in
    // response to "$=P", which HDDMFile handles.
    //
    // Only re-resolve a leading component as a partition name when NO partition
    // has been pushed in. HDDMFile::normalizePath() already stripped any
    // partition from the path, so once selected_partition is set, parts[0] is a
    // directory INSIDE that partition - and matching it against the partition
    // table here would silently switch partitions on a name collision.
    // A directly constructed stream (the native tests) has no selection and
    // keeps the legacy name-first behaviour.
    if (selected_partition == 0 && parts.size() && selectPartitionByName(parts[0]))
    {
        i = 1;
    }
    else if (!selectCurrentPartition())
    {
        // No CFS partition at all (a new image, or GEOS reservations only):
        // its root still opens, listing the partition table, so "CD" into it
        // and partition:create work.
        return parts.empty();
    }

    link_base = (i == 1) ? parts[0] : std::string();
    for (size_t first = i; i < parts.size(); i++)
    {
        if (!seekEntry(parts[i]))
            return false;
        if ((entry.attributes & 0x07) == 4)
        {
            // A link inside the path: continue from its target (spec: relative
            // to the directory holding the link; "/" = the partition root).
            std::string target, prefix;
            if (link_depth >= 8 || !linkTarget(&target))
                return false;
            for (size_t k = first; k < i; k++)
                prefix += (prefix.empty() ? "" : "/") + parts[k];
            std::string rest;
            for (size_t k = i + 1; k < parts.size(); k++)
                rest += "/" + parts[k];
            std::string base = link_base;
            link_depth++;
            bool ok = seekDirectory(linkPath(base, prefix, target) + rest);
            link_depth--;
            return ok;
        }
        if (!enterDirectory(parts[i]))
            return false;
    }
    return true;
}

HDDMStream::PathResult HDDMStream::resolvePath(std::string path, bool follow_last)
{
    auto parts = splitPathComponents(path);
    if (parts.empty())
        return seekDirectory("") ? PATH_DIR : PATH_NOT_FOUND;

    // Resolve everything up to the last component as directories
    std::string parent;
    for (size_t i = 0; i + 1 < parts.size(); i++)
    {
        if (i) parent += '/';
        parent += parts[i];
    }
    if (!seekDirectory(parent))
        return PATH_NOT_FOUND;

    std::string last = parts.back();

    if (!seekEntry(last))
        return PATH_NOT_FOUND;

    if (follow_last && (entry.attributes & 0x07) == 4)
    {
        std::string target;
        if (link_depth >= 8 || !linkTarget(&target))
            return PATH_NOT_FOUND;
        // parent is relative to the partition root here, except that a
        // legacy partition-name component is kept in link_base
        std::string inner = parent;
        if (!link_base.empty() && inner.compare(0, link_base.size(), link_base) == 0)
            inner = inner.size() > link_base.size() ? inner.substr(link_base.size() + 1) : std::string();
        std::string base = link_base;
        link_depth++;
        PathResult r = resolvePath(linkPath(base, inner, target), true);
        link_depth--;
        return r;
    }

    if (entry.is_directory)
        return enterDirectory(last) ? PATH_DIR : PATH_NOT_FOUND;

    return PATH_FILE;
}

/********************************************************
 * Data tree traversal
 ********************************************************/

// A depth-d tree node covers 64 KiB with its own 128 data pointers plus
// 8 subtrees of depth d-1: coverage(1) = 64 KiB, coverage(d) = 64K + 8*coverage(d-1)
uint64_t HDDMStream::treeCoverage(uint8_t depth)
{
    uint64_t cov = 65536ULL;
    for (uint8_t i = 1; i < depth; i++)
        cov = 65536ULL + 8 * cov;
    return cov;
}

// CFS stores the 512 bytes of file data in a data sector as FOUR interleaved
// 128-byte columns: file byte n of that sector lives at sector offset
// (n % 128) * 4 + (n / 128). Only FILE DATA is stored this way - boot,
// partition, directory and tree sectors are all linear, which is why listings
// and the tree walk work when reads do not.
//
// Verified on two independently authored images (a C64 OS 1 GB CF image and
// Soci/Singular's own IDE64 image): de-interleaving turns a PRG into a valid
// BASIC program whose line-link chain walks correctly across sector
// boundaries, and turns the file-association tables into ordered text. The
// published CFS 0.11 spec documents the tree geometry this code already
// implements but says nothing about the byte order inside a data sector.
bool HDDMStream::loadDataSector(uint32_t lba)
{
    if (data_cache_lba == lba)
        return true;
    if (!readSector(lba, data_buf))
        return false;
    data_cache_lba = lba;
    return true;
}

bool HDDMStream::loadTreeSector(uint32_t lba)
{
    if (tree_cache_lba == lba)
        return true;
    if (!readSector(lba, tree_buf))
        return false;
    tree_cache_lba = lba;
    return true;
}

// @Next tree pointer #k (0-based) is sliced into the SLICE bits of data
// pointers k*16+1 .. k*16+16, same method as the directory NEXTS pointer
HDDMStream::Pointer HDDMStream::assembleNextTree(uint8_t k)
{
    uint8_t nb[4] = {0, 0, 0, 0};
    for (int i = 0; i < 16; i++)
    {
        const Pointer *dp = (const Pointer *)&tree_buf[((k * 16) + i) * 4];
        nb[3 - (i >> 2)] |= dp->slice() << (6 - 2 * (i & 3));
    }
    Pointer p;
    memcpy(p.b, nb, 4);
    return p;
}

// The tree layout is fusecfs's (read_tree_search()), the reference
// implementation: the 64 KB block number pos/65536 is a path of 3-bit digits,
// one per level below the root, each digit bit-reversed. The earlier
// depth-first reading of the spec agreed with it only below 128 KB, so every
// file larger than that read zeros (or another file's data) from 128 KB on -
// measured on C64 OS's 1.08.UPDATE.CAR (170709 bytes).
bool HDDMStream::dataSectorForPos(uint32_t pos, uint32_t *lba, bool *hole)
{
    *hole = false;

    if (file_tree.isZero())
    {
        *hole = true; // file is entirely a hole
        return true;
    }

    uint32_t digits = 0;
    uint8_t level = treePath(pos, &digits);
    uint32_t tree_lba = file_tree.getLBA();
    while (level)
    {
        if (!loadTreeSector(tree_lba))
            return false;
        tree_lba = getTreeLink(tree_buf + (digits & 7) * 64);
        if (tree_lba == 0)
        {
            *hole = true;
            return true;
        }
        digits >>= 3;
        level--;
    }

    if (!loadTreeSector(tree_lba))
        return false;

    const Pointer *dp = (const Pointer *)&tree_buf[((pos >> 9) & 127) * 4];
    if (dp->isZero())
    {
        *hole = true;
        return true;
    }

    *lba = dp->getLBA();
    return true;
}

uint32_t HDDMStream::readFile(uint8_t* buf, uint32_t size)
{
    uint32_t total = 0;

    while (total < size)
    {
        uint32_t pos = _position + total;
        if (pos >= _size)
            break;

        uint32_t chunk = std::min(size - total, (uint32_t)(block_size - (pos % block_size)));
        chunk = std::min(chunk, _size - pos);

        uint32_t lba = 0;
        bool hole = false;
        if (!dataSectorForPos(pos, &lba, &hole))
            break;

        if (hole)
        {
            memset(buf + total, 0, chunk);
        }
        else
        {
            // A data sector must be read WHOLE and de-interleaved - the
            // requested range cannot be read directly out of the image.
            if (!loadDataSector(lba))
                break;

            const uint32_t col = block_size / 4;
            uint32_t off = pos % block_size;
            for (uint32_t i = 0; i < chunk; i++)
            {
                uint32_t n = off + i;
                buf[total + i] = data_buf[((n % col) * 4) + (n / col)];
            }
        }

        total += chunk;
    }

    return total;
}

bool HDDMStream::seekPath(std::string path)
{
    seekCalled = true;
    entry_index = 0;

    if (mode == std::ios_base::out)
    {
        PathResult r = resolvePath(path);
        if (r == PATH_DIR)
            return false;
        auto parts = splitPathComponents(path);
        if (parts.empty())
            return false;
        if (r == PATH_FILE)
        {
            // SAVE"@:file": the old file goes first, its slot is reused.
            Debug_printv("Overwriting [%s]", path.c_str());
            if (!removeFile(path))
                return false;
        }
        std::string parent;
        for (size_t i = 0; i + 1 < parts.size(); i++)
        {
            if (i) parent += '/';
            parent += parts[i];
        }
        if (!seekDirectory(parent))
            return false;
        return beginFileWrite(parts.back());
    }

    PathResult r = resolvePath(path);
    if (r == PATH_FILE)
    {
        _size = entry.size;
        _position = 0;
        file_tree = entry.pointer;
        rel_len = 0;
        if ((entry.attributes & 0x07) == 2)
        {
            uint8_t db[512];
            if (readSector(entry_dir_lba, db))
            {
                rel_len = db[entry_slot * 32 + 0x13];
                rel_dir_lba = entry_dir_lba;
                rel_slot = entry_slot;
                rel_tree = entry.pointer.getLBA();
            }
        }

        // Minimal tree depth that covers the file size
        tree_depth = 1;
        while (tree_depth < 7 && treeCoverage(tree_depth) < _size)
            tree_depth++;

        tree_cache_lba = 0xFFFFFFFF;

        Debug_printv("File: %s Size:%lu TreeDepth:%d", entry.filename.c_str(), _size, tree_depth);
        return true;
    }
    if (r == PATH_DIR)
    {
        // Partition or subdirectory: succeed so broker-cached listing
        // streams open; there is nothing to read as a byte stream.
        _size = 0;
        _position = 0;
        return true;
    }

    Debug_printv("Not found: %s", path.c_str());
    return false;
}

/********************************************************
 * Partition registry
 ********************************************************/

std::map<std::string, HDDImageRegistry::Image> HDDImageRegistry::s_images;
bool HDDImageRegistry::s_probing = false;

const HDDPartition* HDDImageRegistry::Image::byNumber(uint8_t number) const
{
    for (auto &p : parts)
    {
        if (p.number == number)
            return &p;
    }
    return nullptr;
}

const HDDPartition* HDDImageRegistry::Image::byName(std::string name) const
{
    bool wildcard = (mstr::contains(name, "*") || mstr::contains(name, "?"));
    for (auto &p : parts)
    {
        std::string p_name = mstr::toUTF8(p.name);
        if (mstr::compareFilename(p_name, name, wildcard))
            return &p;
    }
    return nullptr;
}

bool HDDImageRegistry::Image::trySelect(uint8_t number)
{
    // 0 is not a partition - it means "the currently selected one". byNumber()
    // never returns an entry for it, so this is belt-and-braces, but it states
    // the rule where a reader will look for it.
    if (number == 0)
        return false;

    const HDDPartition* p = byNumber(number);
    if (p == nullptr || p->type != 1)   // only a CFS partition is browsable
        return false;
    selected = number;
    return true;
}

bool HDDImageRegistry::parseInto(MStream* s, Image& img)
{
    if (s == nullptr || !s->isOpen())
        return false;

    HDDMStream::BootSector boot;
    if (!s->seek(0))
        return false;
    if (s->read((uint8_t*)&boot, sizeof(boot)) != sizeof(boot))
        return false;

    if (strncmp(boot.id, "C64 CFS", 7) != 0)
    {
        Debug_printv("Invalid CFS signature");
        return false;
    }

    img.disk_label = std::string(boot.disk_label, 16);
    while (!img.disk_label.empty() &&
           (img.disk_label.back() == ' ' || img.disk_label.back() == '\0'))
        img.disk_label.pop_back();

    // DP is a SLOT index here; it is converted to a partition number below,
    // once the table has been walked and the numbering is known.
    const uint8_t dp_slot = boot.default_partition & 0x0F;
    img.default_part = 0;

    // The partition directory is exactly one 512-byte sector: 16 entries of
    // 32 bytes. There is no second sector and no chaining.
    uint8_t sector[512];
    if (!s->seek(boot.part_dir.getLBA() * 512))
        return false;
    if (s->read(sector, sizeof(sector)) != sizeof(sector))
        return false;

    img.parts.clear();
    uint8_t next_number = 1;                // partitions are numbered from 1
    for (uint8_t i = 0; i < 16; i++)
    {
        HDDMStream::PartitionEntry pe;
        memcpy(&pe, sector + (i * 32), sizeof(pe));

        if (!pe.isValid())
            continue;                       // an invalid slot consumes no number

        HDDPartition p;
        p.number = next_number++;           // must match seekPartitionEntry()
        p.slot = i;
        p.type = pe.getType();
        p.name = trimEntryName(pe.name, 16, '\0');
        p.root_lba = pe.root_dir.getLBA();
        p.start_lba = pe.start.getLBA();
        p.size = 0;
        if (pe.end.getLBA() >= pe.start.getLBA())
            p.size = (pe.end.getLBA() - pe.start.getLBA()) * 512;
        p.hidden = pe.isHidden();
        p.writeable = (pe.start.b[0] & 0x10) != 0;
        img.parts.push_back(p);

        Debug_printv("partition[%d] slot[%d] type[%d] name[%s] root[%lu] size[%lu]",
                     p.number, p.slot, p.type, p.name.c_str(), p.root_lba, p.size);
    }

    // Convert DP out of slot space into partition-number space. This is the
    // ONLY place the two meet; everything downstream speaks numbers.
    for (const HDDPartition &p : img.parts)
    {
        if (p.slot == dp_slot) { img.default_part = p.number; break; }
    }

    // The default partition when it names a CFS one, else the first CFS
    // partition. An image with NO CFS partition (a new image, or GEOS
    // reservations only) still parses, with nothing selected (0, so current()
    // answers nullptr): "$=P" lists it and partition:create can follow.
    if (!img.trySelect(img.default_part))
    {
        img.selected = 0;
        for (const HDDPartition &p : img.parts)
        {
            if (p.type == 1) { img.selected = p.number; break; }
        }
        if (img.selected == 0)
            Debug_printv("No usable CFS partitions");
    }

    img.valid = true;
    Debug_printv("CFS label[%s] partitions[%d] default[%d] selected[%d]",
                 img.disk_label.c_str(), img.parts.size(),
                 img.default_part, img.selected);
    return true;
}

std::string HDDImageRegistry::containerOf(const std::string &path)
{
    static const char *ext = ".hdd";
    const size_t elen = 4;

    std::string lower = path;
    for (auto &c : lower)
        c = tolower(c);

    size_t p = lower.find(ext);
    while (p != std::string::npos)
    {
        size_t end = p + elen;
        if (end == lower.size() || lower[end] == '/')
            return path.substr(0, end);
        p = lower.find(ext, p + 1);
    }
    return "";
}

HDDImageRegistry::Image* HDDImageRegistry::obtain(const std::string &containerUrl)
{
    if (containerUrl.empty())
        return nullptr;

    auto it = s_images.find(containerUrl);
    if (it != s_images.end() && it->second.valid)
        return &it->second;

    // (Re-)parse: not yet seen, or the image wasn't readable last time
    Image img;
    if (!parse(containerUrl, img))
        return nullptr;

    s_images[containerUrl] = std::move(img);
    return &s_images[containerUrl];
}

bool HDDImageRegistry::parse(const std::string &containerUrl, Image &img)
{
    // Open the raw image bytes: the probing flag makes HDDMFileSystem decline
    // the path so the underlying filesystem serves it, rather than handing
    // back another HDDMFile whose stream is already decoded.
    s_probing = true;
    std::unique_ptr<MFile> f(MFSOwner::File(containerUrl));
    std::shared_ptr<MStream> s = (f != nullptr) ? f->getSourceStream() : nullptr;
    s_probing = false;

    if (s == nullptr || !s->isOpen())
    {
        Debug_printv("Cannot open CFS image [%s]", containerUrl.c_str());
        return false;
    }

    return parseInto(s.get(), img);
}

bool HDDImageRegistry::select(const std::string &containerUrl, uint8_t number)
{
    Image* img = obtain(containerUrl);
    if (img == nullptr)
        return false;

    // No cached-stream disposal here, unlike DHDImageRegistry::select(): see
    // the class comment. HDDMStream re-derives its position on every call.
    return img->trySelect(number);
}

const HDDPartition* hddResolvePartitionIn(const HDDImageRegistry::Image &img,
                                          const std::string &in_path,
                                          std::string *out_rest,
                                          bool *out_explicit,
                                          const std::function<bool(const std::string&)> &isEntry)
{
    if (out_rest) *out_rest = in_path;
    if (out_explicit) *out_explicit = false;

    if (!img.valid)
        return nullptr;

    const HDDPartition *p = nullptr;

    if (!in_path.empty())
    {
        std::string comp = in_path;
        size_t slash = comp.find('/');
        if (slash != std::string::npos)
            comp = comp.substr(0, slash);

        // A component made only of wildcard characters is the CBM "first
        // entry" pattern (LOAD"*"), never a deliberate partition reference.
        // byName() honours wildcards, so a bare "*" would otherwise match the
        // first partition and strip itself from the path, turning LOAD"*" into
        // a listing of that partition's root directory.
        bool wildcard_only = !comp.empty() &&
                             comp.find_first_not_of("*?") == std::string::npos;

        if (!comp.empty() && !wildcard_only)
        {
            bool numeric = comp.find_first_not_of("0123456789") == std::string::npos;
            if (numeric)
            {
                // Range-check BEFORE narrowing to uint8_t. An int silently
                // truncated into byNumber() is what once made "1571" resolve
                // to partition 35 in DHD.
                //
                // v == 0 means "the currently selected partition", exactly as
                // in DHD (vdrive.c:1324) - it must NOT go through byNumber().
                // 16 is the bound because a CFS table holds 16 entries, so
                // that is the highest number the 1-based numbering reaches.
                char *end = nullptr;
                long v = strtol(comp.c_str(), &end, 10);
                if (end != comp.c_str() && *end == '\0' && v >= 0 && v <= 16)
                    p = (v == 0) ? img.current() : img.byNumber((uint8_t)v);
            }
            else
            {
                p = img.byName(comp);
                // A file wins over a same-named partition.
                if (p != nullptr && isEntry && isEntry(comp))
                    p = nullptr;
            }

            if (p != nullptr)
            {
                if (out_explicit) *out_explicit = true;
                if (out_rest)
                    *out_rest = (slash == std::string::npos) ? std::string()
                                                            : in_path.substr(slash + 1);
            }
        }
    }

    if (p == nullptr)
        p = img.current();

    return p;
}

const HDDPartition* HDDResolvePartition(const std::string &containerUrl,
                                        const std::string &in_path,
                                        std::string *out_rest,
                                        bool *out_explicit,
                                        const std::function<bool(const std::string&)> &isEntry)
{
    if (out_rest) *out_rest = in_path;
    if (out_explicit) *out_explicit = false;

    HDDImageRegistry::Image *img = HDDImageRegistry::obtain(containerUrl);
    if (img == nullptr)
        return nullptr;

    return hddResolvePartitionIn(*img, in_path, out_rest, out_explicit, isEntry);
}

/********************************************************
 * File implementations
 ********************************************************/

void HDDMFile::normalizePath()
{
    if (normalized)
        return;
    normalized = true;

    if (pathInStream.empty())
        return;

    // "$=P" switches to partition-list mode.
    if (mstr::startsWith(pathInStream, "$=P") || mstr::startsWith(pathInStream, "$=p"))
    {
        listing_partitions = true;
        pathInStream.clear();
        return;
    }

    std::string rest;
    bool explicit_part = false;
    // A file in the selected partition's root wins over a same-named
    // partition: "0/<name>" is that partition (no name lookup, no recursion).
    const std::string container = HDDImageRegistry::containerOf(url);
    const HDDPartition *p = HDDResolvePartition(
        container, pathInStream, &rest, &explicit_part,
        [&container](const std::string &name) {
            std::unique_ptr<MFile> f(MFSOwner::File(container + "/0/" + name));
            return f != nullptr && f->exists();
        });

    if (p != nullptr && explicit_part)
    {
        m_part = p->number;
        pathInStream = rest;
    }
}

const HDDPartition* HDDMFile::effectivePartition()
{
    auto img = HDDImageRegistry::obtain(HDDImageRegistry::containerOf(url));
    if (img == nullptr)
        return nullptr;
    return (m_part == 0) ? img->current() : img->byNumber(m_part);
}

void HDDMFile::applyPartition(const std::shared_ptr<HDDMStream>& image)
{
    if (image == nullptr)
        return;

    // 0 when the image has no usable table, which is the stream's "use the
    // boot sector's DP" fallback - the same value m_part uses for "no
    // partition named", since partitions are numbered from 1.
    const HDDPartition *p = effectivePartition();
    image->selected_partition = (p != nullptr) ? p->number : 0;
}

bool HDDMFile::rewindDirectory()
{
    normalizePath();
    dirIsOpen = true;
    Debug_printv("url[%s] pathInStream[%s]", url.c_str(), pathInStream.c_str());

    if (listing_partitions)
    {
        auto img = HDDImageRegistry::obtain(HDDImageRegistry::containerOf(url));
        if (img == nullptr)
        {
            dirIsOpen = false;
            return false;
        }
        part_index = 0;
        media_header = mstr::toUTF8(img->disk_label);
        media_id = "ide64";
        media_blocks_free = 0;
        media_block_size = 512;
        media_image = name;
        media_partition = 255; // system partition
        return true;
    }

    auto image = ImageBroker::obtain<HDDMStream>("hdd", url);
    if (image == nullptr)
    {
        dirIsOpen = false;
        return false;
    }

    if (!image->readHeader())
    {
        Debug_printv("Failed to read HDD/CFS header");
        dirIsOpen = false;
        return false;
    }

    applyPartition(image);
    image->resetEntryCounter();

    if (!image->seekDirectory(pathInStream))
    {
        Debug_printv("directory not found in image [%s]", pathInStream.c_str());
        dirIsOpen = false;
        return false;
    }

    // Set Media Info Fields
    media_header = mstr::toUTF8(image->dir_label.empty() ? image->header.disk_label
                                                         : image->dir_label);
    media_id = "ide64";
    // Free data sectors from the partition's usage bitmaps. Capped because the
    // CBM "BLOCKS FREE" line carries a 16-bit count, and a CFS partition can
    // hold far more than that.
    media_blocks_free = std::min(image->countFreeBlocks(), (uint32_t)65535);
    media_block_size = image->block_size;
    media_image = name;
    media_partition = image->selected_partition;
    if ( !sourceFile->media_archive.empty() )
        media_archive = sourceFile->media_archive;

    return true;
}

MFile* HDDMFile::getNextFileInDir()
{
    // Same as D64MFile::getNextFileInDir(): a failed rewind has already reset
    // the shared stream's entry counter, so reading on would restart the
    // listing from entry 0 forever.
    if (!dirIsOpen && !rewindDirectory())
        return nullptr;

    if (listing_partitions)
    {
        auto img = HDDImageRegistry::obtain(HDDImageRegistry::containerOf(url));
        if (img == nullptr || part_index >= img->parts.size())
        {
            dirIsOpen = false;
            return nullptr;
        }

        const HDDPartition &p = img->parts[part_index++];
        // PETSCII on the media, UTF-8 from here on - byName() converts the
        // same way, so a listed partition name resolves back to its partition.
        std::string fname = mstr::toUTF8(p.name);
        mstr::replaceAll(fname, "/", "\\");

        // By NUMBER, not name: CFS names are 16 bytes that may contain '/'
        // and spaces, which do not survive a URL path component. (fname is the
        // same string with '/' escaped, which is why the URL does not use it.)
        //auto file = MFSOwner::File(url + "/" + std::to_string((unsigned)p.number));
        auto file = MFSOwner::File(url + "/" + mstr::toUTF8(p.name));
        file->name = fname;
        file->extension = (p.type == 1) ? "*CFS"
                        : (p.type == 2) ? " GEOS"
                        : (p.type == 0) ? " ----" : "?";
        file->size = p.number * 256;  // fake size to show partition number
        file->is_dir = (p.type == 1) ? 1 : 0;   // only CFS is browsable
        file->is_hidden = p.hidden;
        return file;
    }

    auto image = ImageBroker::obtain<HDDMStream>("hdd", url);
    if (image == nullptr)
        goto exit;

    applyPartition(image);

    if (image->getNextImageEntry())
    {
        // PETSCII on the media; converted before the entry URL is built from
        // it, so the listed name is the one seekEntry() matches (it converts
        // the incoming name the other way, in toPETSCII2).
        std::string filename = mstr::toUTF8(image->entry.filename);
        mstr::replaceAll(filename, "/", "\\");

        // Entry URLs name the partition BY NUMBER, so an entry listed from a
        // partition other than the selected one still resolves back into its
        // own partition rather than into the selection.
        std::string entryUrl = url;
        const HDDPartition *p = effectivePartition();
        if (p != nullptr)
        {
            entryUrl += '/';
            entryUrl += std::to_string((unsigned)p->number);
        }
        if (pathInStream.size()) { entryUrl += '/'; entryUrl += pathInStream; }
        entryUrl += '/'; entryUrl += filename;

        auto file = MFSOwner::File(entryUrl);
        file->name = filename;  // Use actual entry name, not container image name
        file->extension = " " + image->entry.type;
        file->size = image->entry.size + (image->entry.is_directory ? 0 : 256); // real listing shows 256 more bytes for a file than the actual size, so add it back for display
        file->is_dir = image->entry.is_directory;
        file->is_hidden = image->entry.is_hidden;

        // Debug_printv("getNextFileInDir: %s Type:%s Size:%lu IsDir:%d IsHidden:%d",
        //              file->name.c_str(), file->extension.c_str(),
        //              file->size, file->is_dir, file->is_hidden);

        return file;
    }

exit:
    dirIsOpen = false;
    return nullptr;
}

bool HDDMFile::isDirectory()
{
    normalizePath();

    if (listing_partitions)
        return true;

    // Use cached value if set (e.g. by getNextFileInDir)
    if (is_dir != -1)
        return is_dir == 1;

    // Container root is always a directory
    if (pathInStream.empty() || pathInStream == "/")
        return true;

    auto stream = ImageBroker::obtain<HDDMStream>("hdd", url);
    if (stream != nullptr)
    {
        applyPartition(stream);
        return stream->resolvePath(pathInStream) == HDDMStream::PATH_DIR;
    }

    return false;
}

bool HDDMFile::exists()
{
    normalizePath();

    if (listing_partitions)
        return true;

    auto stream = ImageBroker::obtain<HDDMStream>("hdd", url);
    if (stream == nullptr)
        return false;

    applyPartition(stream);

    if (pathInStream.size() && pathInStream != "/")
        return stream->resolvePath(pathInStream) != HDDMStream::PATH_NOT_FOUND;

    return true;
}

/********************************************************
 * Writing
 ********************************************************/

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
    if (near < part_start_lba || near >= part_end_lba)
        near = part_start_lba;

    uint8_t bam[512];
    for (int pass = 0; pass < 2; pass++)
    {
        bool d = data && pass == 0;
        uint32_t fraction = (near - part_start_lba) & 0xfff;
        uint32_t first = near - fraction;

        // upward
        for (uint32_t g = first; g < part_end_lba; g += 4096)
        {
            uint32_t b = d ? 128 : 2;
            if (d && g == first && fraction > b) b = fraction;
            if (!readSector(g + part_bam, bam))
                continue;
            for (; b < 4096; b++)
            {
                uint8_t f = bam[b >> 3];
                if (f == 0) { b |= 7; continue; }
                if (g + b >= part_end_lba)
                    break;                      // past @End: never ours, whatever the bit says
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
                if (g + b >= part_end_lba)
                    break;                      // past @End: never ours, whatever the bit says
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
    if (lba < part_start_lba || lba >= part_end_lba)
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

// A new entry in the directory at dir_start_lba with an empty tree sector:
// the shared half of file and REL creation.
bool HDDMStream::createEntry(std::string name, uint8_t attributes, const char *type3,
                             uint8_t rel_len, uint32_t *dir_lba, uint8_t *slot, uint32_t *tree)
{
    if (!part_writeable)
    {
        Debug_printv("CFS partition is read-only");
        return false;
    }
    std::string pet = mstr::toPETSCII2(name);
    if (!validCfsName(pet))
        return false;

    if (!findFreeSlot(dir_lba, slot))
        return false;
    *tree = allocSector(*dir_lba, false);
    if (*tree == 0)
        return false;
    uint8_t zero[512];
    memset(zero, 0, sizeof(zero));
    uint8_t buf[512];
    if (!writeSector(*tree, zero) || !readSector(*dir_lba, buf))
    {
        freeSector(*tree);
        return false;
    }
    uint8_t *e = buf + *slot * 32;
    memset(e, 0, 16);
    memcpy(e, pet.data(), pet.size());
    memset(e + 0x10, 0, 4);
    e[0x13] = rel_len;                  // REL: record length (spec); 0 otherwise
    e[0x14] &= ~0x80;
    setPointer(e + 0x14, *tree);
    e[0x18] = attributes;
    memcpy(e + 0x19, type3, 3);
    fillTime(e + 0x1c, time(nullptr));
    if (!writeSector(*dir_lba, buf))
    {
        freeSector(*tree);
        return false;
    }
    return true;
}

bool HDDMStream::beginFileWrite(std::string name)
{
    uint32_t dir_lba = 0, tree = 0;
    uint8_t slot = 0;
    const char *type = create_type == 1 ? "SEQ" : create_type == 3 ? "USR" : "PRG";
    // Not closed yet: closed with its size at close().
    if (!createEntry(name, AT_DELETEABLE | AT_READABLE | AT_WRITEABLE | FTYPE_PRG, type, 0,
                     &dir_lba, &slot, &tree))
        return false;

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

// fusecfs cfs011_write(), one sector-sized piece at a time, into the tree
// rooted at `tree`. Returns the bytes written; *err is ENOSPC or EIO on a
// short write.
uint32_t HDDMStream::writeDataAt(uint32_t tree, uint32_t start, const uint8_t *buf, uint32_t size, int *err,
                                 uint8_t rel_len)
{
    *err = 0;
    uint32_t done = 0;
    while (done < size)
    {
        uint32_t pos = start + done;
        uint32_t in = pos & 511;
        uint32_t n = std::min<uint32_t>(size - done, 512 - in);

        // walk / grow the tree to the node holding this 64 KB block
        uint32_t digits = 0;
        uint8_t level = treePath(pos, &digits);
        uint32_t node = tree;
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
                if (rel_len)
                {
                    uint32_t base = pos & ~511u;
                    for (uint32_t i = 0; i < 512; i++)
                        if (((base + i) % rel_len) == 0)
                            sb[(i >> 7) + ((i & 0x7f) << 2)] = 0xFF;
                }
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
    }
    return done;

full:
    Debug_printv("CFS disk full after %lu bytes", (unsigned long)(start + done));
    *err = ENOSPC;
    return done;
fail:
    *err = EIO;
    return done;
}

uint32_t HDDMStream::writeFile(uint8_t *buf, uint32_t size)
{
    if (!creating)
        return 0;
    int err = 0;
    uint32_t done = writeDataAt(wr_tree, _position, buf, size, &err);
    if (_position + done > wr_size)
        wr_size = _position + done;
    _size = wr_size;
    if (err)
        _error = err;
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
    if (resolvePath(path, false) != PATH_FILE)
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
    PathResult r = resolvePath(path, false);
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

/********************************************************
 * REL files
 ********************************************************/

uint32_t HDDMStream::readDataAt(uint32_t tree, uint32_t start, uint8_t *buf, uint32_t size, uint8_t rel_len)
{
    Pointer keep = file_tree;
    file_tree.b[0] = 0x40 | ((tree >> 24) & 0x0F);
    file_tree.b[1] = tree >> 16; file_tree.b[2] = tree >> 8; file_tree.b[3] = tree;
    uint32_t done = 0;
    while (done < size)
    {
        uint32_t pos = start + done;
        uint32_t n = std::min<uint32_t>(size - done, 512 - (pos & 511));
        uint32_t lba = 0;
        bool hole = false;
        if (!dataSectorForPos(pos, &lba, &hole))
            break;
        if (hole)
        {
            for (uint32_t j = 0; j < n; j++)
                buf[done + j] = (rel_len && ((pos + j) % rel_len) == 0) ? 0xFF : 0x00;
        }
        else
        {
            if (!loadDataSector(lba))
                break;
            for (uint32_t j = 0; j < n; j++)
            {
                uint32_t i = (pos & 511) + j;
                buf[done + j] = data_buf[(i >> 7) + ((i & 0x7f) << 2)];
            }
        }
        done += n;
    }
    file_tree = keep;
    return done;
}

std::unique_ptr<RELStorage> HDDMStream::createRel(std::string path, uint8_t record_length)
{
    if (record_length == 0)
        return nullptr;
    auto parts = splitPath(path);
    if (parts.empty())
        return nullptr;
    std::string parent;
    for (size_t i = 0; i + 1 < parts.size(); i++)
    {
        if (i) parent += '/';
        parent += parts[i];
    }
    if (!seekDirectory(parent))
        return nullptr;
    uint32_t dir_lba = 0, tree = 0;
    uint8_t slot = 0;
    if (!createEntry(parts.back(), AT_CLOSED | AT_DELETEABLE | AT_READABLE | AT_WRITEABLE | 2,
                     "REL", record_length, &dir_lba, &slot, &tree))
        return nullptr;
    rel_len = record_length;
    rel_dir_lba = dir_lba;
    rel_slot = slot;
    rel_tree = tree;
    restartDirWalk();
    return relStorage();
}

std::unique_ptr<RELStorage> HDDMStream::relStorage()
{
    if (rel_len == 0 || rel_tree == 0)
        return nullptr;
    std::shared_ptr<MStream> self = weak_from_this().lock();
    if (self == nullptr)
        return nullptr;     // only a shared_ptr-owned stream can hand out storage
    return std::unique_ptr<RELStorage>(new HDDRelStorage(
        std::static_pointer_cast<HDDMStream>(self), rel_dir_lba, rel_slot, rel_tree, rel_len));
}

uint32_t HDDRelStorage::size()
{
    uint8_t b[512];
    if (!s_->readSector(dir_lba_, b))
        return 0;
    const uint8_t *e = b + slot_ * 32;
    return (uint32_t)e[0x10] | ((uint32_t)e[0x11] << 8) | ((uint32_t)e[0x12] << 16);
}

uint32_t HDDRelStorage::readAt(uint32_t off, uint8_t *buf, uint32_t n)
{
    uint32_t sz = size();
    if (off >= sz)
        return 0;
    if (n > sz - off)
        n = sz - off;
    return s_->readDataAt(tree_, off, buf, n, len_);
}

uint32_t HDDRelStorage::writeAt(uint32_t off, const uint8_t *buf, uint32_t n)
{
    if (!writable())
        return 0;
    int err = 0;
    s_->wr_last_block = tree_;
    s_->wr_last_tree = tree_;
    return s_->writeDataAt(tree_, off, buf, n, &err, len_);
}

uint8_t HDDRelStorage::grow(uint32_t new_size)
{
    if (!writable())
        return ST_WRITE_PROTECT_ON;
    uint32_t old = size();
    if (new_size <= old)
        return ST_OK;
    if (new_size > 0xFFFFFF)
        return ST_FILE_TOO_LARGE;
    // Holes cost nothing until written, but refuse a size the partition could
    // not hold, as a CBM drive answers 72 at the grow.
    uint32_t need = (new_size + 511) / 512 - (old + 511) / 512;
    if (need > s_->countFreeBlocks())
        return ST_DISK_FULL;
    uint8_t b[512];
    if (!s_->readSector(dir_lba_, b))
        return ST_DRIVE_NOT_READY;
    uint8_t *e = b + slot_ * 32;
    e[0x10] = new_size; e[0x11] = new_size >> 8; e[0x12] = new_size >> 16;
    return s_->writeSector(dir_lba_, b) ? ST_OK : ST_DRIVE_NOT_READY;
}

bool HDDRelStorage::writable()
{
    return s_->part_writeable && (s_->mode & std::ios_base::out);
}

std::shared_ptr<MStream> HDDMFile::createRelStream(uint8_t record_length)
{
    if (pathInStream.empty() || pathInStream == "/")
        return nullptr;
    normalizePath();
    std::string path = pathInStream;
    auto stream = openForUpdate();
    if (stream == nullptr)
        return nullptr;
    auto storage = stream->createRel(path, record_length);
    if (storage == nullptr)
        return nullptr;
    hddDisposeListings(url);
    auto rel = std::make_shared<RELMStream>(std::move(storage), record_length);
    // A new REL has one record at OPEN (vdrive_rel_open); a create that cannot
    // grow it takes its entry back, as on D64.
    if (rel->growTo(1) != ST_OK)
    {
        rel.reset();
        stream->seekDirectory("");
        stream->removeFile(path);
        hddDisposeListings(url);
        return nullptr;
    }
    return rel;
}

/********************************************************
 * Links
 ********************************************************/

// The current entry is a LNK: its sector holds the target path, PETSCII,
// NUL-terminated (fusecfs cfs011_symlink).
bool HDDMStream::linkTarget(std::string *target)
{
    uint32_t lba = entry.pointer.getLBA();
    uint8_t b[512];
    if (lba == 0 || !readSector(lba, b))
        return false;
    size_t n = 0;
    while (n < 511 && b[n]) n++;
    *target = mstr::toUTF8(std::string((const char *)b, n));
    return !target->empty();
}

// partition-relative path of a link target, "." and ".." collapsed;
// base = a leading partition-name component to keep, if the path had one.
std::string HDDMStream::linkPath(const std::string &base, const std::string &dir, const std::string &target)
{
    std::string full = (!target.empty() && target[0] == '/') ? target : dir + "/" + target;
    std::vector<std::string> out;
    for (auto &p : splitPathComponents(full))
    {
        if (p == ".") continue;
        if (p == "..") { if (!out.empty()) out.pop_back(); continue; }
        out.push_back(p);
    }
    std::string r = base;
    for (auto &p : out)
        r += (r.empty() ? "" : "/") + p;
    return r;
}

uint8_t HDDMStream::makeLink(std::string path, std::string target)
{
    auto parts = splitPath(path);
    if (parts.empty() || target.empty())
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
    std::string tpet = mstr::toPETSCII2(target);
    if (tpet.size() > 511)
        return 30;

    uint32_t dir_lba = 0;
    uint8_t slot = 0;
    if (!findFreeSlot(&dir_lba, &slot))
        return 72;
    uint32_t sec = allocSector(dir_lba, false);
    if (sec == 0)
        return 72;
    uint8_t lb[512];
    memset(lb, 0, sizeof(lb));
    memcpy(lb, tpet.data(), tpet.size());
    uint8_t buf[512];
    if (!writeSector(sec, lb) || !readSector(dir_lba, buf))
    {
        freeSector(sec);
        return 72;
    }
    uint8_t *e = buf + slot * 32;
    memset(e, 0, 16);
    memcpy(e, pet.data(), pet.size());
    e[0x10] = tpet.size(); e[0x11] = tpet.size() >> 8; e[0x12] = 0; e[0x13] = 0;
    e[0x14] &= ~0x80;
    setPointer(e + 0x14, sec);
    e[0x18] = AT_CLOSED | AT_DELETEABLE | AT_READABLE | AT_WRITEABLE | AT_EXECUTEABLE | 4;
    memcpy(e + 0x19, "LNK", 3);
    fillTime(e + 0x1c, time(nullptr));
    if (!writeSector(dir_lba, buf))
    {
        freeSector(sec);
        return 72;
    }
    restartDirWalk();
    return 0;
}

uint8_t HDDMFile::makeLink(std::string name, std::string target)
{
    normalizePath();
    std::string dir = pathInStream;
    auto stream = openForUpdate();
    if (stream == nullptr)
        return 74;
    std::string path = (dir.empty() || dir == "/") ? name : dir + "/" + name;
    uint8_t st = stream->makeLink(path, target);
    stream->close();
    if (st == 0)
        hddDisposeListings(url);
    return st;
}

/********************************************************
 * Partition administration
 ********************************************************/

namespace {

bool rawRead(MStream* s, uint32_t lba, uint8_t* b)
{
    return s->seek(lba * 512) && s->read(b, 512) == 512;
}

bool rawWrite(MStream* s, uint32_t lba, const uint8_t* b)
{
    return s->seek(lba * 512) && s->write(b, 512) == 512;
}

uint32_t rawPtr(const uint8_t* p)
{
    return ((uint32_t)(p[0] & 0x0F) << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

void rawSetPtr(uint8_t* p, uint32_t lba, uint8_t flags)
{
    p[0] = flags | 0x40 | ((lba >> 24) & 0x0F);
    p[1] = lba >> 16; p[2] = lba >> 8; p[3] = lba;
}

struct Table {
    uint8_t boot[512];
    uint8_t dir[512];
    uint32_t count() const { return rawPtr(boot + 4); }
    uint32_t backup() const { return rawPtr(boot + 0x1C); }
    bool valid(int i) const { return (dir[i * 32 + 0x10] & 0x80) != 0; }
    uint32_t start(int i) const { return rawPtr(dir + i * 32 + 0x10); }
    uint32_t end(int i) const { return rawPtr(dir + i * 32 + 0x14); }
};

bool loadTable(MStream* s, Table& t)
{
    if (!rawRead(s, 0, t.boot) || memcmp(t.boot + 8, "C64 CFS V 0.11B ", 16) != 0)
        return false;
    return rawRead(s, rawPtr(t.boot + 0x18), t.dir);
}

// Directory and its backup; the boot sector last (it holds the backup pointer).
bool saveTable(MStream* s, Table& t)
{
    return rawWrite(s, rawPtr(t.boot + 0x18), t.dir) && rawWrite(s, t.backup(), t.dir)
           && rawWrite(s, 0, t.boot);
}

// slot of the 1-based valid-entry number, -1 if none
int slotOf(const Table& t, uint8_t number)
{
    uint8_t n = 0;
    for (int i = 0; i < 16; i++)
        if (t.valid(i) && ++n == number)
            return i;
    return -1;
}

// Fresh CFS partition [start, end): both bitmaps of every group, deleted-files
// and root directories (as real images and fusecfs lay them out).
bool formatCfs(MStream* s, uint32_t start, uint32_t end, const std::string& pet_name)
{
    uint8_t b[512];
    const uint32_t del = start + 2, root = start + 3;
    for (uint32_t g = start; g < end; g += 4096)
    {
        memset(b, 0xFF, 512);
        for (uint32_t off = 0; off < 4096; off++)
            if (off < 2 || g + off >= end || (g == start && (off == 2 || off == 3)))
                b[off >> 3] &= ~(0x80 >> (off & 7));
        if (!rawWrite(s, g, b) || !rawWrite(s, g + 1, b))
            return false;
    }
    memset(b, 0, 512);
    memcpy(b, "%DELETED  FILES%", 16);
    rawSetPtr(b + 0x10, del, 0);
    b[0x18] = 0x2B; memcpy(b + 0x19, "DIR", 3);
    if (!rawWrite(s, del, b))
        return false;
    memset(b, 0, 512);
    memset(b, 0x20, 16);
    memcpy(b, pet_name.data(), std::min<size_t>(16, pet_name.size()));
    rawSetPtr(b + 0x10, root, 0);
    b[0x18] = 0x3B; memcpy(b + 0x19, "DIR", 3);
    uint8_t *e = b + 32;
    memcpy(e, "%DELETED  FILES%", 16);
    rawSetPtr(e + 0x14, del, 0x80);
    e[0x18] = 0xAB; memcpy(e + 0x19, "DIR", 3);
    return rawWrite(s, root, b);
}

} // namespace

uint8_t CfsAdmin::createImage(MStream* s, const std::string& label)
{
    uint8_t b[512];
    memset(b, 0, 512);
    memcpy(b + 8, "C64 CFS V 0.11B ", 16);
    rawSetPtr(b + 0x04, 3, 0);              // sector count
    rawSetPtr(b + 0x18, 1, 0);
    rawSetPtr(b + 0x1C, 2, 0);
    std::string pet = mstr::toPETSCII2(label);
    memset(b + 0x20, 0x20, 16);
    memcpy(b + 0x20, pet.data(), std::min<size_t>(16, pet.size()));
    uint8_t z[512];
    memset(z, 0, 512);
    if (!rawWrite(s, 0, b) || !rawWrite(s, 1, z) || !rawWrite(s, 2, z))
        return ST_DRIVE_NOT_READY;
    return ST_OK;
}

uint8_t CfsAdmin::createPartition(MStream* s, const std::string& name, bool geos,
                                  uint32_t sectors, uint8_t* slot_out)
{
    Table t;
    if (!loadTable(s, t))
        return ST_DRIVE_NOT_READY;
    std::string pet = mstr::toPETSCII2(name);
    if (pet.empty() || pet.size() > 16)
        return ST_SYNTAX_NO_NAME;
    int slot = -1;
    for (int i = 0; i < 16 && slot < 0; i++)
        if (!t.valid(i))
            slot = i;
    if (slot < 0)
        return ST_DISK_FULL;
    if (!geos && sectors != 0 && sectors < 4)
        return ST_SYNTAX_UNKNOWN;

    // gaps between partitions in [2, backup)
    std::vector<std::pair<uint32_t, uint32_t>> used;
    for (int i = 0; i < 16; i++)
        if (t.valid(i))
            used.push_back({t.start(i), t.end(i)});
    std::sort(used.begin(), used.end());
    std::vector<std::pair<uint32_t, uint32_t>> gaps;
    uint32_t at = 2;
    for (auto &u : used)
    {
        if (u.first > at) gaps.push_back({at, u.first});
        at = std::max(at, u.second);
    }
    uint32_t backup = t.backup();
    if (backup > at) gaps.push_back({at, backup});

    uint32_t start = 0, end = 0;
    bool grow = false;
    if (sectors == 0)
    {
        for (auto &g : gaps)
            if (g.second - g.first > end - start) { start = g.first; end = g.second; }
        if (end - start < (geos ? 1u : 4u))
            return ST_DISK_FULL;
    }
    else
    {
        for (auto &g : gaps)
            if (g.second - g.first >= sectors) { start = g.first; end = start + sectors; break; }
        if (end == 0)
        {
            // append: the partition starts after the last one (or at the
            // backup's old place) and the backup moves past it
            start = std::max(at, (uint32_t)2);
            end = start + sectors;
            grow = true;
        }
    }

    if (grow)
    {
        uint8_t z[512];
        memset(z, 0, 512);
        rawSetPtr(t.boot + 0x1C, end, 0);
        rawSetPtr(t.boot + 0x04, end + 1, 0);
        if (!rawWrite(s, end, z))          // extend the file first
            return ST_DISK_FULL;
    }
    if (!geos && !formatCfs(s, start, end, pet))
        return ST_DRIVE_NOT_READY;

    uint8_t *e = t.dir + slot * 32;
    memset(e, 0, 32);
    memcpy(e, pet.data(), pet.size());
    rawSetPtr(e + 0x10, start, 0x80 | 0x10);            // VALID, WRITEABLE
    rawSetPtr(e + 0x14, end, geos ? 0x20 : 0x10);       // TYPE 2 GEOS / 1 CFS
    if (!geos)
    {
        rawSetPtr(e + 0x18, start + 2, 0);
        rawSetPtr(e + 0x1C, start + 3, 0);              // BITMAP 0: bitmap #1
    }
    if (!saveTable(s, t))
        return ST_DRIVE_NOT_READY;
    if (slot_out) *slot_out = slot;
    return ST_OK;
}

uint8_t CfsAdmin::deletePartitions(MStream* s, const std::vector<uint8_t>& numbers)
{
    Table t;
    if (!loadTable(s, t))
        return ST_DRIVE_NOT_READY;
    std::vector<int> slots;
    for (uint8_t n : numbers)
    {
        int sl = slotOf(t, n);
        if (sl < 0)
            return ST_PARTITION_ILLEGAL;
        slots.push_back(sl);
    }
    for (int sl : slots)
        memset(t.dir + sl * 32, 0, 32);
    return saveTable(s, t) ? ST_OK : ST_DRIVE_NOT_READY;
}

uint8_t CfsAdmin::setDefault(MStream* s, uint8_t number)
{
    Table t;
    if (!loadTable(s, t))
        return ST_DRIVE_NOT_READY;
    int sl = slotOf(t, number);
    if (sl < 0)
        return ST_PARTITION_ILLEGAL;
    t.boot[3] = sl;
    return rawWrite(s, 0, t.boot) ? ST_OK : ST_DRIVE_NOT_READY;
}

namespace {

// Rewrites every absolute pointer inside a CFS partition moved down by d
// sectors from [ostart, oend): its structures are read at their NEW place.
struct Relocator {
    MStream* s;
    uint32_t ostart, oend, d;
    int depth = 0;

    bool inOld(uint32_t v) const { return v >= ostart && v < oend; }

    // a 4-byte pointer, keeping its flag and SLICE/NEXTS bits
    bool fix(uint8_t* p)
    {
        if ((p[0] & 0x40) == 0) return false;            // not an LBA pointer
        uint32_t v = rawPtr(p);
        if (!inOld(v)) return false;
        uint32_t n = v - d;
        p[0] = (p[0] & 0xF0) | ((n >> 24) & 0x0F);
        p[1] = n >> 16; p[2] = n >> 8; p[3] = n;
        return true;
    }

    // the sliced next pointer over 16 pointers at stride (dir: 32, tree: 4)
    static uint32_t getSliced(const uint8_t* base, int stride, int off)
    {
        uint8_t nb[4] = {0, 0, 0, 0};
        for (int e = 0; e < 16; e++)
            nb[3 - (e >> 2)] |= ((base[e * stride + off] >> 4) & 3) << (6 - 2 * (e & 3));
        return (nb[0] | nb[1] | nb[2] | nb[3]) ? rawPtr(nb) : 0;
    }
    static void setSliced(uint8_t* base, int stride, int off, uint32_t v)
    {
        uint8_t nb[4] = {0, 0, 0, 0};
        if (v) { nb[0] = 0x40 | ((v >> 24) & 0x0F); nb[1] = v >> 16; nb[2] = v >> 8; nb[3] = v; }
        for (int e = 0; e < 16; e++)
        {
            uint8_t bits = (nb[3 - (e >> 2)] >> (6 - 2 * (e & 3))) & 3;
            base[e * stride + off] = (base[e * stride + off] & ~0x30) | (bits << 4);
        }
    }

    bool tree(uint32_t lba)
    {
        if (++depth > 64) return false;
        uint8_t b[512];
        if (!rawRead(s, lba, b)) return false;
        std::vector<uint32_t> kids;
        for (int k = 0; k < 8; k++)                      // next-tree links first,
        {                                                // before the data pointers move
            uint32_t v = getSliced(b + k * 64, 4, 0);
            if (v && inOld(v)) { setSliced(b + k * 64, 4, 0, v - d); kids.push_back(v - d); }
        }
        for (int i = 0; i < 128; i++)
            fix(b + i * 4);
        if (!rawWrite(s, lba, b)) return false;
        for (uint32_t k : kids)
            if (!tree(k)) return false;
        depth--;
        return true;
    }

    // a directory chain; deleted = the one-sector deleted-files directory,
    // whose NEXTS bits are AGE, not a pointer
    bool dir(uint32_t lba, bool deleted)
    {
        if (++depth > 64) return false;
        while (lba)
        {
            uint8_t b[512];
            if (!rawRead(s, lba, b)) return false;
            uint32_t next = deleted ? 0 : getSliced(b, 32, 0x14);
            if (next && inOld(next)) { next -= d; setSliced(b, 32, 0x14, next); }
            else if (next) next = 0;                     // outside: not ours
            std::vector<std::pair<uint32_t, int>> follow;   // lba, kind 1 tree / 3 dir
            for (int e = 0; e < 16; e++)
            {
                uint8_t* en = b + e * 32;
                uint8_t at = en[0x18], ft = at & 7;
                bool closed = at & 0x80;
                if (ft == 3 && !closed)                  // label: @this, @parent
                {
                    fix(en + 0x10);
                    fix(en + 0x14);
                    continue;
                }
                if (!closed && ft == 0)
                    continue;                            // free slot
                bool moved = fix(en + 0x14);
                uint32_t p = rawPtr(en + 0x14);
                if (!moved || deleted) continue;         // deleted entries: pointer only
                if (ft == 1 || ft == 2) follow.push_back({p, 1});
                else if (ft == 3) follow.push_back({p, 3});
                // LNK (4): one sector of path text, nothing inside to fix
            }
            if (!rawWrite(s, lba, b)) return false;
            for (auto &f : follow)
                if (!(f.second == 1 ? tree(f.first) : dir(f.first, false))) return false;
            lba = next;
        }
        depth--;
        return true;
    }
};

} // namespace

uint8_t CfsAdmin::pack(MStream* s, uint32_t* new_sectors)
{
    Table t;
    if (!loadTable(s, t))
        return ST_DRIVE_NOT_READY;
    uint32_t count = t.count(), backup = t.backup();
    *new_sectors = count;

    std::vector<int> order;
    for (int i = 0; i < 16; i++)
        if (t.valid(i)) order.push_back(i);
    std::sort(order.begin(), order.end(), [&](int a, int b) { return t.start(a) < t.start(b); });

    uint32_t cursor = 2;
    bool barrier = false;                       // a partition past the image end
    uint8_t buf[512];
    for (int i : order)
    {
        uint32_t st = t.start(i), en = t.end(i);
        if (barrier || en > backup || st < cursor)
        {
            // never moved, and nothing moves onto or past it
            barrier = barrier || en > backup;
            cursor = std::max(cursor, en);
            continue;
        }
        if (st > cursor)
        {
            uint32_t d = st - cursor;
            for (uint32_t lba = st; lba < en; lba++)    // moving down: ascending is safe
                if (!rawRead(s, lba, buf) || !rawWrite(s, lba - d, buf))
                    return ST_DRIVE_NOT_READY;
            uint8_t *e = t.dir + i * 32;
            bool cfs = ((e[0x14] >> 4) & 0x0B) == 1;
            if (cfs)
            {
                Relocator r{s, st, en, d};
                uint32_t root = rawPtr(e + 0x1C), del = rawPtr(e + 0x18);
                if (!r.dir(root - d, false) || (del && !r.dir(del - d, true)))
                    return ST_DRIVE_NOT_READY;
                rawSetPtr(e + 0x18, del - d, e[0x18] & 0xB0);
                rawSetPtr(e + 0x1C, root - d, e[0x1C] & 0xB0);
            }
            rawSetPtr(e + 0x10, st - d, e[0x10] & 0xB0);
            rawSetPtr(e + 0x14, en - d, e[0x14] & 0xB0);
            en -= d;
        }
        cursor = en;
    }

    if (!barrier)
    {
        uint32_t nb = std::max<uint32_t>(cursor, 2);
        rawSetPtr(t.boot + 0x1C, nb, 0);
        rawSetPtr(t.boot + 0x04, nb + 1, 0);
        *new_sectors = nb + 1;
    }
    return saveTable(s, t) ? ST_OK : ST_DRIVE_NOT_READY;
}

/********************************************************
 * Registry: admin entry points
 ********************************************************/

void HDDImageRegistry::forget(const std::string &containerUrl)
{
    s_images.erase(containerUrl);
    ImageBroker::disposeUnderPath(containerUrl);
}

bool HDDImageRegistry::isImageName(const std::string &name)
{
    std::string l = name;
    for (auto &c : l) c = tolower(c);
    return mstr::endsWith(l, ".hdd");
}

uint8_t HDDImageRegistry::createImage(const std::string &url)
{
    std::unique_ptr<MFile> f(MFSOwner::File(url, true));
    if (f == nullptr)
        return ST_DRIVE_NOT_READY;
    if (f->exists())
        return ST_FILE_EXISTS;
    if (!f->isWritable)
        return ST_WRITE_PROTECT_ON;
    auto s = f->getSourceStream(std::ios_base::in | std::ios_base::out | std::ios_base::trunc);
    if (s == nullptr || !s->isOpen())
        return ST_WRITE_VERIFY;   // 25, as DHD createImage
    std::string label = f->name;
    size_t dot = label.rfind('.');
    if (dot != std::string::npos) label.erase(dot);
    uint8_t st = CfsAdmin::createImage(s.get(), label);
    s->close();
    forget(url);
    return st;
}

uint8_t HDDImageRegistry::admin(const std::string &containerUrl, const std::function<uint8_t(MStream*)> &op)
{
    std::unique_ptr<MFile> f(MFSOwner::File(containerUrl, true));
    if (f == nullptr || !f->exists())
        return ST_DRIVE_NOT_READY;
    if (!f->isWritable)
        return ST_WRITE_PROTECT_ON;
    auto s = f->getSourceStream(std::ios_base::in | std::ios_base::out);
    if (s == nullptr || !s->isOpen())
        return ST_DRIVE_NOT_READY;
    uint8_t st = op(s.get());
    s->close();
    forget(containerUrl);
    return st;
}

uint8_t HDDImageRegistry::pack(const std::string &containerUrl)
{
    uint32_t new_sectors = 0;
    uint8_t st = admin(containerUrl, [&](MStream *s) { return CfsAdmin::pack(s, &new_sectors); });
    // Local files only: truncate() has no network equivalent, and a shared
    // image keeps its size.
    if (st == ST_OK && new_sectors && containerUrl.find("://") == std::string::npos)
        if (truncate(containerUrl.c_str(), (off_t)new_sectors * 512) != 0)
            Debug_printv("pack: truncate failed errno[%d]", errno);
    return st;
}
