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

#ifndef TEST_IMAGE_INVARIANTS
#define TEST_IMAGE_INVARIANTS

#include <set>
#include <string>
#include <utility>
#include <vector>
#include "media/disk/d64.h"

struct InvariantResult
{
    bool ok = true;
    std::string message;
};

// Walks an image and checks the structural invariants from the design spec.
// Reports which block violated which invariant, which is the main advantage
// over c1541's pass/fail.
struct ImageInvariantChecker
{
    using TS = std::pair<uint8_t, uint8_t>;

    D64MStream& img;
    InvariantResult result;
    std::set<TS> seen;   // every block claimed by some chain

    explicit ImageInvariantChecker(D64MStream& image) : img(image) {}

    void fail(const std::string& msg)
    {
        if (result.ok) { result.ok = false; result.message = msg; }
    }

    std::string ts(uint8_t t, uint8_t s)
    {
        return std::to_string((int)t) + "/" + std::to_string((int)s);
    }

    // Invariant 5: geometry bounds.
    bool inBounds(uint8_t t, uint8_t s)
    {
        uint8_t last = img.partitions[img.partition].block_allocation_map.back().end_track;
        if (t < 1 || t > last) return false;
        return s < img.getSectorCount(t);
    }

    // Walk a T/S chain, enforcing invariants 1, 3, 4 and 5 as it goes.
    void walkChain(uint8_t t, uint8_t s, const char* what)
    {
        while (t != 0)
        {
            if (!inBounds(t, s))
            {
                fail(std::string(what) + ": out-of-bounds block " + ts(t, s));
                return;
            }
            TS key(t, s);
            if (seen.count(key) != 0)
            {
                fail(std::string(what) + ": cross-linked block " + ts(t, s));
                return;
            }
            seen.insert(key);

            if (img.isBlockFree(t, s))
                fail(std::string(what) + ": block " + ts(t, s) + " is in a chain but marked free in BAM");

            if (!img.seekSector(t, s, 0))
            {
                fail(std::string(what) + ": could not read block " + ts(t, s));
                return;
            }
            uint8_t link[2] = { 0, 0 };
            if (img.readContainer(link, 2) != 2)
            {
                fail(std::string(what) + ": short read on block " + ts(t, s));
                return;
            }
            // Invariant 4: a chain ends with track 0 and a used-byte count.
            if (link[0] == 0 && link[1] < 1)
                fail(std::string(what) + ": block " + ts(t, s) + " terminates with a zero byte count");
            t = link[0];
            s = link[1];
        }
    }

    InvariantResult run()
    {
        uint8_t dt = img.partitions[img.partition].directory_track;
        uint8_t ds = img.partitions[img.partition].directory_sector;

        // The header and BAM blocks are allocated but are not part of any
        // file chain; claim them before walking so invariant 2 sees them.
        seen.insert(TS(img.partitions[img.partition].header_track,
                       img.partitions[img.partition].header_sector));
        for (auto& bam : img.partitions[img.partition].block_allocation_map)
            seen.insert(TS(bam.track, bam.sector));

        walkChain(dt, ds, "directory");

        // Invariant 7: every directory entry points at a valid start block,
        // and invariants 1/3/4/5 hold along each file's chain.
        //
        // FIX ROUND 1: this used to call walkChain() for each entry inline,
        // interleaved with the img.seekEntry(++index) calls that read the
        // next entry. D64MStream::seekEntry() has a "same sector, not first
        // slot" fast path that trusts the stream is exactly where the
        // PREVIOUS seekEntry() left it - it does not reseek in that case.
        // walkChain() issues its own seekSector()/readContainer() calls into
        // the file's data blocks and never restores the position, so any
        // seekEntry() call after a walkChain() silently read garbage (a
        // reviewer repro against a genuinely clean c1541-built two-file
        // image: "directory entry 2 points at out-of-bounds block 65/65" -
        // 0x41 0x41 being the first file's own 'A' payload bytes misread as
        // a directory entry). Fixed by strictly separating the two phases:
        // Phase A reads every directory entry with NOTHING else touching
        // the stream in between consecutive seekEntry() calls; Phase B only
        // starts once the directory scan is completely finished, and is
        // free to reposition the stream via walkChain() since no further
        // seekEntry() call depends on where it leaves things.
        struct DirEntry { uint16_t index; uint8_t start_track; uint8_t start_sector; };
        std::vector<DirEntry> liveEntries;

        // Phase A: collect every live entry's start block. No walkChain()
        // (or any other stream access) may run between these seekEntry()
        // calls.
        uint16_t index = 0;
        while (img.seekEntry(++index))
        {
            if (img.entry.file_type == 0x00) continue;      // scratched slot
            // A REL file's side sectors (super side sector first, when the
            // format has one) are a second chain, linked through bytes 0/1
            // like any other.
            if ((img.entry.file_type & 0x07) == 4 && img.entry.rel_start_track != 0)
                liveEntries.push_back(DirEntry{ index, img.entry.rel_start_track, img.entry.rel_start_sector });
            uint8_t st = img.entry.start_track;
            uint8_t ss = img.entry.start_sector;
            if (st == 0) continue;                          // no data
            liveEntries.push_back(DirEntry{ index, st, ss });
        }

        // Phase B: the directory scan is done, so it's now safe to walk
        // each file's chain (which repositions the stream).
        for (auto& e : liveEntries)
        {
            if (!inBounds(e.start_track, e.start_sector))
            {
                fail("directory entry " + std::to_string(e.index) +
                     " points at out-of-bounds block " + ts(e.start_track, e.start_sector));
                continue;
            }
            walkChain(e.start_track, e.start_sector, "file");
        }

        // Invariant 2: nothing is allocated in the BAM that no chain claims.
        uint8_t last = img.partitions[img.partition].block_allocation_map.back().end_track;
        // A track that hosts a BAM record AND is allocated end to end is a
        // whole-track system RESERVATION, not a set of leaked blocks - a 1571
        // reserves all of track 53 this way (verified against c1541's own
        // format). Only fully-allocated BAM tracks qualify: track 18 on a D64
        // or D71 has just its used sectors allocated, so it still gets the
        // normal orphan treatment and a genuinely leaked directory block there
        // is still caught.
        auto is_reserved_track = [&](uint8_t t) {
            bool hosts_bam = false;
            for (auto &bam : img.partitions[img.partition].block_allocation_map)
                if (bam.track == t) { hosts_bam = true; break; }
            if (!hosts_bam) return false;
            uint16_t n = img.getSectorCount(t);
            for (uint16_t s = 0; s < n; s++)
                if (img.isBlockFree(t, (uint8_t)s)) return false;
            return true;
        };

        for (uint8_t t = 1; t <= last; t++)
        {
            if (is_reserved_track(t)) continue;
            uint16_t spt = img.getSectorCount(t);
            for (uint16_t s = 0; s < spt; s++)
            {
                if (img.isBlockFree(t, (uint8_t)s)) continue;
                // Blocks a format permanently reserves for its own structures
                // (a CMD native partition's autoboot sector and full BAM area)
                // are allocated on purpose and belong to no chain.
                if (img.isReservedBlock(t, (uint8_t)s)) continue;
                if (seen.count(TS(t, (uint8_t)s)) == 0)
                    fail("orphan: block " + ts(t, (uint8_t)s) +
                         " allocated in BAM but unreachable");
            }
        }

        // Invariant 6: blocksFree() agrees with the BAM bitmap.
        uint16_t counted = 0;
        for (uint8_t t = 1; t <= last; t++)
        {
            // Mirror blocksFree(): it excludes the directory track only on
            // formats that dedicate a whole track to it. A CMD native partition
            // does not - its directory shares track 1 with file data, and on a
            // 1-track partition that track is the entire medium.
            if (img.dedicated_directory_track &&
                t == img.partitions[img.partition].directory_track) continue;
            uint16_t spt = img.getSectorCount(t);
            for (uint16_t s = 0; s < spt; s++)
                if (img.isBlockFree(t, (uint8_t)s)) counted++;
        }
        uint16_t reported = img.blocksFree();
        if (counted != reported)
            fail("blocksFree() reports " + std::to_string(reported) +
                 " but BAM has " + std::to_string(counted) + " free blocks");

        return result;
    }
};

inline InvariantResult check_invariants(D64MStream& image)
{
    ImageInvariantChecker c(image);
    return c.run();
}

#endif
