// Meatloaf - A Commodore 64/128 multi-device emulator
// https://github.com/idolpx/meatloaf
// Copyright(C) 2026 James Johnston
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

// IDE64 CFS (.hdd) write support, against a CFS image built by cfs_fixture.h.
// Every write is read back through the existing READ code, which is proven on
// real images; layout details that the read side cannot see (which tree slot
// a block lands in, bitmap bits) are checked against fusecfs 2.0.4's rules.
#include <unity.h>

#include <cstdio>
#include <unistd.h>
#include <memory>
#include <string>
#include <vector>

#include "../test_disk_write/file_container_stream.h"
#include "media/hd/hdd.h"
#include "cfs_fixture.h"
#include "media/file/rel.h"
#include "../../../include/cbm_defines.h"

class TS : public HDDMStream
{
public:
    using HDDMStream::HDDMStream;
    using HDDMStream::seekPath;
    using HDDMStream::resolvePath;
    using HDDMStream::seekDirectory;
    using HDDMStream::allocSector;
    using HDDMStream::freeSector;
    using HDDMStream::readSector;
    using HDDMStream::getTreeLink;
    using HDDMStream::entry;
    using HDDMStream::creating;
    using HDDMStream::removeFile;
    using HDDMStream::renameFile;
    using HDDMStream::makeDirectory;
    using HDDMStream::removeDirectory;
    using HDDMStream::createRel;
    using HDDMStream::makeLink;
    using HDDMStream::seekEntry;
};

static std::string g_path;
static int g_n = 0;

void setUp(void)
{
    char b[64];
    snprintf(b, sizeof b, "build_hdd_write_%d.hdd", ++g_n);   // own image per test
    g_path = b;
    TEST_ASSERT_TRUE(cfsfix::make(g_path.c_str()));
}

void tearDown(void) { remove(g_path.c_str()); }

static std::shared_ptr<TS> open(std::ios_base::openmode m)
{
    auto src = std::make_shared<FileContainerStream>(g_path.c_str());
    src->mode = std::ios_base::in | std::ios_base::out;
    auto s = std::make_shared<TS>(src);
    s->mode = m;
    return s;
}

static bool writeFile(const std::string& name, const std::vector<uint8_t>& data)
{
    auto s = open(std::ios_base::out);
    if (!s->seekPath(name))
        return false;
    uint32_t n = s->write(data.data(), data.size());
    bool ok = n == data.size() && s->error() == 0;
    s->close();
    return ok;
}

static bool readBack(const std::string& name, std::vector<uint8_t>& out)
{
    auto s = open(std::ios_base::in);
    if (!s->seekPath(name))
        return false;
    out.assign(s->size(), 0);
    uint32_t got = 0;
    while (got < out.size())
    {
        uint32_t n = s->read(out.data() + got, out.size() - got);
        if (n == 0) break;
        got += n;
    }
    return got == out.size();
}

static std::vector<uint8_t> pattern(size_t n, uint32_t seed)
{
    std::vector<uint8_t> v(n);
    uint32_t x = seed * 2654435761u + 1;
    for (size_t i = 0; i < n; i++) { x = x * 1103515245u + 12345u; v[i] = x >> 16; }
    return v;
}

static const uint32_t EMPTY_FREE = cfsfix::PART_SECTORS - 2 * 2 - 2;   // 2 groups x 2 bitmaps, deldir, root

void test_fixture_reads_as_an_empty_partition(void)
{
    auto s = open(std::ios_base::in);
    TEST_ASSERT_TRUE(s->seekDirectory(""));
    TEST_ASSERT_EQUAL(HDDMStream::PATH_NOT_FOUND, s->resolvePath("NOTHERE"));
    TEST_ASSERT_EQUAL_UINT32(EMPTY_FREE, s->countFreeBlocks());
    TEST_ASSERT_EQUAL_UINT32(EMPTY_FREE, cfsfix::freeCount(g_path.c_str()));
}

void test_alloc_marks_used_and_free_restores(void)
{
    auto s = open(std::ios_base::in);
    TEST_ASSERT_TRUE(s->seekDirectory(""));
    uint32_t d = s->allocSector(cfsfix::ROOT, true);
    TEST_ASSERT_EQUAL_UINT32(cfsfix::PART_START + 128, d);   // data from group offset 128
    uint32_t t = s->allocSector(cfsfix::ROOT, false);
    TEST_ASSERT_EQUAL_UINT32(cfsfix::ROOT + 1, t);           // tree/dir from the low area
    TEST_ASSERT_EQUAL_UINT32(EMPTY_FREE - 2, cfsfix::freeCount(g_path.c_str()));
    s->freeSector(d);
    s->freeSector(t);
    TEST_ASSERT_EQUAL_UINT32(EMPTY_FREE, cfsfix::freeCount(g_path.c_str()));
}

void test_write_small_file_reads_back(void)
{
    auto data = pattern(1000, 1);
    TEST_ASSERT_TRUE(writeFile("hello", data));
    std::vector<uint8_t> got;
    TEST_ASSERT_TRUE(readBack("hello", got));
    TEST_ASSERT_EQUAL_UINT32(1000, got.size());
    TEST_ASSERT_EQUAL_MEMORY(data.data(), got.data(), 1000);
    auto s = open(std::ios_base::in);
    TEST_ASSERT_EQUAL(HDDMStream::PATH_FILE, s->resolvePath("hello"));
    TEST_ASSERT_TRUE(s->entry.attributes & 0x80);               // closed
    TEST_ASSERT_EQUAL_STRING("PRG", s->entry.type.c_str());
    // tree sector + 2 data sectors
    TEST_ASSERT_EQUAL_UINT32(EMPTY_FREE - 3, cfsfix::freeCount(g_path.c_str()));
}

// Past 128 KB the second 64 KB subtree is slot 4 (bit-reversed digit), as
// fusecfs lays it out; the read side must find it there.
void test_write_crosses_128k_reads_back_and_uses_fusecfs_slots(void)
{
    auto data = pattern(200000, 2);
    TEST_ASSERT_TRUE(writeFile("big", data));
    std::vector<uint8_t> got;
    TEST_ASSERT_TRUE(readBack("big", got));
    TEST_ASSERT_EQUAL_MEMORY(data.data(), got.data(), data.size());

    auto s = open(std::ios_base::in);
    TEST_ASSERT_EQUAL(HDDMStream::PATH_FILE, s->resolvePath("big"));
    uint8_t tree[512];
    TEST_ASSERT_TRUE(s->readSector(s->entry.pointer.getLBA(), tree));
    TEST_ASSERT_NOT_EQUAL(0, TS::getTreeLink(tree + 0 * 64));   // 64K-128K
    TEST_ASSERT_NOT_EQUAL(0, TS::getTreeLink(tree + 4 * 64));   // 128K-192K
    TEST_ASSERT_EQUAL(0, TS::getTreeLink(tree + 1 * 64));
}

void test_overwrite_replaces_the_file(void)
{
    TEST_ASSERT_TRUE(writeFile("f", pattern(3000, 3)));
    auto small = pattern(50, 4);
    TEST_ASSERT_TRUE(writeFile("f", small));                    // SAVE"@:f"
    std::vector<uint8_t> got;
    TEST_ASSERT_TRUE(readBack("f", got));
    TEST_ASSERT_EQUAL_UINT32(50, got.size());
    TEST_ASSERT_EQUAL_MEMORY(small.data(), got.data(), 50);
    TEST_ASSERT_EQUAL_UINT32(EMPTY_FREE - 2, cfsfix::freeCount(g_path.c_str()));
}

void test_seventeenth_entry_extends_the_directory(void)
{
    // the root holds 14 free slots (label and %DELETED FILES% take two)
    for (int i = 0; i < 17; i++)
        TEST_ASSERT_TRUE(writeFile("file" + std::to_string(i), pattern(10, i)));
    for (int i = 0; i < 17; i++)
    {
        std::vector<uint8_t> got;
        TEST_ASSERT_TRUE_MESSAGE(readBack("file" + std::to_string(i), got), std::to_string(i).c_str());
        TEST_ASSERT_EQUAL_MEMORY(pattern(10, i).data(), got.data(), 10);
    }
}

void test_disk_full_mid_write_rolls_back(void)
{
    uint32_t before = cfsfix::freeCount(g_path.c_str());
    auto s = open(std::ios_base::out);
    TEST_ASSERT_TRUE(s->seekPath("huge"));
    auto chunk = pattern(512, 5);
    uint32_t total = 0;
    for (uint32_t i = 0; i < cfsfix::PART_SECTORS + 10; i++)
    {
        uint32_t n = s->write(chunk.data(), 512);
        total += n;
        if (n < 512) break;
    }
    TEST_ASSERT_NOT_EQUAL(0, s->error());
    s->close();
    TEST_ASSERT_EQUAL_UINT32(before, cfsfix::freeCount(g_path.c_str()));
    auto r = open(std::ios_base::in);
    TEST_ASSERT_EQUAL(HDDMStream::PATH_NOT_FOUND, r->resolvePath("huge"));
}

void test_scratch_frees_everything(void)
{
    TEST_ASSERT_TRUE(writeFile("gone", pattern(70000, 6)));
    TEST_ASSERT_LESS_THAN_UINT32(EMPTY_FREE, cfsfix::freeCount(g_path.c_str()));
    auto s = open(std::ios_base::in | std::ios_base::out);
    TEST_ASSERT_TRUE(s->seekDirectory(""));
    TEST_ASSERT_TRUE(s->removeFile("gone"));
    TEST_ASSERT_EQUAL_UINT32(EMPTY_FREE, cfsfix::freeCount(g_path.c_str()));
    TEST_ASSERT_EQUAL(HDDMStream::PATH_NOT_FOUND, s->resolvePath("gone"));
}

void test_rename_keeps_the_data(void)
{
    auto data = pattern(600, 7);
    TEST_ASSERT_TRUE(writeFile("old", data));
    auto s = open(std::ios_base::in | std::ios_base::out);
    TEST_ASSERT_TRUE(s->seekDirectory(""));
    TEST_ASSERT_TRUE(s->renameFile("old", "new"));
    std::vector<uint8_t> got;
    TEST_ASSERT_TRUE(readBack("new", got));
    TEST_ASSERT_EQUAL_MEMORY(data.data(), got.data(), 600);
    auto r = open(std::ios_base::in);
    TEST_ASSERT_EQUAL(HDDMStream::PATH_NOT_FOUND, r->resolvePath("old"));
}

void test_md_then_file_inside_then_rd(void)
{
    auto s = open(std::ios_base::in | std::ios_base::out);
    TEST_ASSERT_TRUE(s->seekDirectory(""));
    TEST_ASSERT_EQUAL_UINT8(0, s->makeDirectory("sub"));
    TEST_ASSERT_EQUAL_UINT8(63, s->makeDirectory("sub"));
    TEST_ASSERT_EQUAL(HDDMStream::PATH_DIR, s->resolvePath("sub"));
    s->close();

    auto data = pattern(300, 8);
    TEST_ASSERT_TRUE(writeFile("sub/inner", data));
    std::vector<uint8_t> got;
    TEST_ASSERT_TRUE(readBack("sub/inner", got));
    TEST_ASSERT_EQUAL_MEMORY(data.data(), got.data(), 300);

    auto t = open(std::ios_base::in | std::ios_base::out);
    TEST_ASSERT_TRUE(t->seekDirectory(""));
    TEST_ASSERT_EQUAL(0, t->removeDirectory("sub"));            // not empty
    TEST_ASSERT_TRUE(t->removeFile("sub/inner"));
    TEST_ASSERT_TRUE(t->seekDirectory(""));
    TEST_ASSERT_EQUAL(1, t->removeDirectory("sub"));
    TEST_ASSERT_EQUAL(HDDMStream::PATH_NOT_FOUND, t->resolvePath("sub"));
    TEST_ASSERT_EQUAL_UINT32(EMPTY_FREE, cfsfix::freeCount(g_path.c_str()));
}

void test_read_only_partition_refuses_writes(void)
{
    TEST_ASSERT_TRUE(cfsfix::make(g_path.c_str(), false));
    auto s = open(std::ios_base::out);
    TEST_ASSERT_FALSE(s->seekPath("x"));
    TEST_ASSERT_EQUAL_UINT32(EMPTY_FREE, cfsfix::freeCount(g_path.c_str()));
}

// --- REL -------------------------------------------------------------------

static std::shared_ptr<TS> openRW()
{
    auto s = open(std::ios_base::in | std::ios_base::out);
    TEST_ASSERT_TRUE(s->seekDirectory(""));
    return s;
}

void test_rel_create_has_one_ff_record(void)
{
    {
        auto s = openRW();
        auto st = s->createRel("recs", 20);
        TEST_ASSERT_NOT_NULL(st.get());
        RELMStream rel(std::move(st), 20);
        TEST_ASSERT_EQUAL_UINT8(ST_OK, rel.growTo(1));
    }
    auto s = open(std::ios_base::in);
    TEST_ASSERT_TRUE(s->seekPath("recs"));
    TEST_ASSERT_EQUAL_STRING("REL", s->entry.type.c_str());
    TEST_ASSERT_EQUAL_UINT8(20, s->relRecordLength());
    auto st = s->relStorage();
    TEST_ASSERT_NOT_NULL(st.get());
    TEST_ASSERT_EQUAL_UINT32(20, st->size());
    uint8_t b[20];
    TEST_ASSERT_EQUAL_UINT32(20, st->readAt(0, b, 20));
    TEST_ASSERT_EQUAL_HEX8(0xFF, b[0]);
    for (int i = 1; i < 20; i++) TEST_ASSERT_EQUAL_HEX8(0, b[i]);
}

void test_rel_write_read_record_3(void)
{
    {
        auto s = openRW();
        RELMStream rel(s->createRel("recs", 20), 20);
        TEST_ASSERT_EQUAL_UINT8(ST_OK, rel.growTo(3));
        TEST_ASSERT_EQUAL_UINT8(ST_OK, rel.position(3, 1));
        TEST_ASSERT_EQUAL_UINT32(5, rel.write((const uint8_t*)"HELLO", 5));
        rel.endRecord();
        rel.close();
    }
    auto s = open(std::ios_base::in | std::ios_base::out);
    TEST_ASSERT_TRUE(s->seekPath("recs"));
    RELMStream rel(s->relStorage(), 20);
    TEST_ASSERT_EQUAL_UINT32(3, rel.recordCount());
    uint8_t b[32];
    TEST_ASSERT_EQUAL_UINT8(ST_OK, rel.position(3, 1));
    uint32_t n = rel.readRecord(b, sizeof b);
    TEST_ASSERT_EQUAL_UINT32(5, n);
    TEST_ASSERT_EQUAL_MEMORY("HELLO", b, 5);
    TEST_ASSERT_EQUAL_UINT8(ST_OK, rel.position(2, 1));
    n = rel.readRecord(b, sizeof b);
    TEST_ASSERT_EQUAL_UINT32(1, n);
    TEST_ASSERT_EQUAL_HEX8(0xFF, b[0]);
}

void test_rel_position_past_end_answers_50_then_grows(void)
{
    auto s = openRW();
    RELMStream rel(s->createRel("recs", 10), 10);
    TEST_ASSERT_EQUAL_UINT8(ST_OK, rel.growTo(1));
    TEST_ASSERT_EQUAL_UINT8(ST_RECORD_MISSING, rel.position(5, 1));
    TEST_ASSERT_EQUAL_UINT32(2, rel.write((const uint8_t*)"AB", 2));
    rel.endRecord();
    TEST_ASSERT_EQUAL_UINT32(5, rel.recordCount());
}

// --- links -----------------------------------------------------------------

void test_link_to_file_reads_target(void)
{
    auto data = pattern(700, 11);
    TEST_ASSERT_TRUE(writeFile("target", data));
    TEST_ASSERT_EQUAL_UINT8(0, openRW()->makeLink("lnk", "target"));
    std::vector<uint8_t> got;
    TEST_ASSERT_TRUE(readBack("lnk", got));
    TEST_ASSERT_EQUAL_UINT32(700, got.size());
    TEST_ASSERT_EQUAL_MEMORY(data.data(), got.data(), 700);
}

void test_link_to_dir_cd_and_mid_path(void)
{
    TEST_ASSERT_EQUAL_UINT8(0, openRW()->makeDirectory("dir"));
    auto data = pattern(90, 12);
    TEST_ASSERT_TRUE(writeFile("dir/f", data));
    TEST_ASSERT_EQUAL_UINT8(0, openRW()->makeLink("dl", "dir"));
    auto s = open(std::ios_base::in);
    TEST_ASSERT_EQUAL(HDDMStream::PATH_DIR, s->resolvePath("dl"));
    TEST_ASSERT_TRUE(s->seekDirectory("dl"));
    std::vector<uint8_t> got;
    TEST_ASSERT_TRUE(readBack("dl/f", got));
    TEST_ASSERT_EQUAL_MEMORY(data.data(), got.data(), 90);
}

void test_link_chain_and_absolute_target(void)
{
    auto data = pattern(40, 13);
    TEST_ASSERT_TRUE(writeFile("target", data));
    TEST_ASSERT_EQUAL_UINT8(0, openRW()->makeLink("l1", "target"));
    TEST_ASSERT_EQUAL_UINT8(0, openRW()->makeLink("l2", "l1"));
    TEST_ASSERT_EQUAL_UINT8(0, openRW()->makeDirectory("sub"));
    TEST_ASSERT_EQUAL_UINT8(0, openRW()->makeLink("sub/up", "/target"));
    std::vector<uint8_t> got;
    TEST_ASSERT_TRUE(readBack("l2", got));
    TEST_ASSERT_EQUAL_MEMORY(data.data(), got.data(), 40);
    TEST_ASSERT_TRUE(readBack("sub/up", got));
    TEST_ASSERT_EQUAL_MEMORY(data.data(), got.data(), 40);
}

void test_link_loop_is_not_found(void)
{
    TEST_ASSERT_EQUAL_UINT8(0, openRW()->makeLink("a", "b"));
    TEST_ASSERT_EQUAL_UINT8(0, openRW()->makeLink("b", "a"));
    TEST_ASSERT_EQUAL(HDDMStream::PATH_NOT_FOUND, open(std::ios_base::in)->resolvePath("a"));
    TEST_ASSERT_EQUAL_UINT8(63, openRW()->makeLink("a", "x"));     // name taken
}

void test_scratch_link_keeps_target(void)
{
    auto data = pattern(300, 14);
    TEST_ASSERT_TRUE(writeFile("target", data));
    uint32_t before = cfsfix::freeCount(g_path.c_str());
    TEST_ASSERT_EQUAL_UINT8(0, openRW()->makeLink("lnk", "target"));
    TEST_ASSERT_EQUAL_UINT32(before - 1, cfsfix::freeCount(g_path.c_str()));
    TEST_ASSERT_TRUE(openRW()->removeFile("lnk"));
    TEST_ASSERT_EQUAL_UINT32(before, cfsfix::freeCount(g_path.c_str()));
    std::vector<uint8_t> got;
    TEST_ASSERT_TRUE(readBack("target", got));
    TEST_ASSERT_EQUAL_MEMORY(data.data(), got.data(), 300);
}

void test_link_lists_as_lnk(void)
{
    TEST_ASSERT_EQUAL_UINT8(0, openRW()->makeLink("lnk", "nowhere"));
    auto s = open(std::ios_base::in);
    TEST_ASSERT_TRUE(s->seekDirectory(""));
    TEST_ASSERT_TRUE(s->seekEntry(std::string("lnk")));
    TEST_ASSERT_EQUAL_STRING("LNK", s->entry.type.c_str());
}

// @End is exclusive: an allocation never returns a sector at or past it, even
// where the bitmap (an image made with the old off-by-one) marks it free.
void test_alloc_never_passes_partition_end(void)
{
    // Shrink the fixture's partition to 6000 sectors and leave the bits for
    // 6000..8191 FREE in the second group's bitmap.
    const uint32_t end = cfsfix::PART_START + 6000;
    FILE* f = fopen(g_path.c_str(), "r+b");
    uint8_t pd[512];
    fseek(f, 512, SEEK_SET); fread(pd, 1, 512, f);
    cfsfix::lba(pd + 0x14, end, 0x10);
    fseek(f, 512, SEEK_SET); fwrite(pd, 1, 512, f);
    fclose(f);

    auto s = open(std::ios_base::in | std::ios_base::out);
    TEST_ASSERT_TRUE(s->seekDirectory(""));
    uint32_t n = 0, lba;
    while ((lba = s->allocSector(cfsfix::ROOT, true)) != 0)
    {
        TEST_ASSERT_LESS_THAN_UINT32(end, lba);
        n++;
    }
    TEST_ASSERT_EQUAL_UINT32(6000 - 2 * 2 - 2, n);   // two groups' bitmaps, deldir, root
}

// --- partition admin ---------------------------------------------------------

static std::shared_ptr<FileContainerStream> rawRW(const std::string& path)
{
    auto f = std::make_shared<FileContainerStream>(path.c_str());
    f->mode = std::ios_base::in | std::ios_base::out;
    return f;
}

static long fileSectors(const std::string& path)
{
    FILE* f = fopen(path.c_str(), "rb");
    fseek(f, 0, SEEK_END);
    long n = ftell(f) / 512;
    fclose(f);
    return n;
}

static void newEmptyImage()
{
    FILE* f = fopen(g_path.c_str(), "wb");
    fclose(f);
    auto r = rawRW(g_path);
    TEST_ASSERT_EQUAL_UINT8(0, CfsAdmin::createImage(r.get(), "new disk"));
}

static bool parseReg(HDDImageRegistry::Image& img)
{
    auto r = rawRW(g_path);
    return HDDImageRegistry::parseInto(r.get(), img);
}

void test_new_image_is_empty_cfs(void)
{
    newEmptyImage();
    TEST_ASSERT_EQUAL(3, fileSectors(g_path));
    FILE* f = fopen(g_path.c_str(), "rb");
    uint8_t b[512];
    fread(b, 1, 512, f);
    fclose(f);
    TEST_ASSERT_EQUAL_MEMORY("C64 CFS V 0.11B ", b + 8, 16);
    TEST_ASSERT_EQUAL_HEX8(3, b[7]);            // @Last disk sector = count
    TEST_ASSERT_EQUAL_HEX8(1, b[0x1B]);         // partition directory
    TEST_ASSERT_EQUAL_HEX8(2, b[0x1F]);         // backup in the last sector
    HDDImageRegistry::Image img;
    TEST_ASSERT_TRUE(parseReg(img));
    TEST_ASSERT_EQUAL(0, (int)img.parts.size());
    TEST_ASSERT_EQUAL_UINT8(0, img.selected);
}

void test_create_partition_grows_image_and_reads_back(void)
{
    newEmptyImage();
    uint8_t slot = 99;
    {
        auto r = rawRW(g_path);
        TEST_ASSERT_EQUAL_UINT8(0, CfsAdmin::createPartition(r.get(), "work", false, 5000, &slot));
    }
    TEST_ASSERT_EQUAL_UINT8(0, slot);
    TEST_ASSERT_EQUAL(2 + 5000 + 1, fileSectors(g_path));
    HDDImageRegistry::Image img;
    TEST_ASSERT_TRUE(parseReg(img));
    TEST_ASSERT_EQUAL(1, (int)img.parts.size());
    TEST_ASSERT_EQUAL_UINT8(1, img.parts[0].type);
    TEST_ASSERT_EQUAL_UINT32(5000 * 512, img.parts[0].size);
    auto data = pattern(5000, 21);
    TEST_ASSERT_TRUE(writeFile("hello", data));
    std::vector<uint8_t> got;
    TEST_ASSERT_TRUE(readBack("hello", got));
    TEST_ASSERT_EQUAL_MEMORY(data.data(), got.data(), 5000);
    auto s = open(std::ios_base::in);
    TEST_ASSERT_TRUE(s->seekDirectory(""));
    TEST_ASSERT_EQUAL_UINT32(5000 - 2 * 2 - 2 - 11, s->countFreeBlocks());  // 2 groups, deldir, root, file (tree + 10 data)
}

void test_create_in_gap_first_fit(void)
{
    newEmptyImage();
    uint8_t slot;
    { auto r = rawRW(g_path); TEST_ASSERT_EQUAL_UINT8(0, CfsAdmin::createPartition(r.get(), "a", false, 100, &slot)); }
    { auto r = rawRW(g_path); TEST_ASSERT_EQUAL_UINT8(0, CfsAdmin::createPartition(r.get(), "b", false, 100, &slot)); }
    { auto r = rawRW(g_path); TEST_ASSERT_EQUAL_UINT8(0, CfsAdmin::deletePartitions(r.get(), {1})); }
    long before = fileSectors(g_path);
    { auto r = rawRW(g_path); TEST_ASSERT_EQUAL_UINT8(0, CfsAdmin::createPartition(r.get(), "c", false, 50, &slot)); }
    TEST_ASSERT_EQUAL(before, fileSectors(g_path));          // fits where "a" was
    HDDImageRegistry::Image img;
    TEST_ASSERT_TRUE(parseReg(img));
    TEST_ASSERT_EQUAL(2, (int)img.parts.size());
}

void test_create_geos_reserves_type_2(void)
{
    newEmptyImage();
    uint8_t slot;
    { auto r = rawRW(g_path); TEST_ASSERT_EQUAL_UINT8(0, CfsAdmin::createPartition(r.get(), "geos", true, 1000, &slot)); }
    HDDImageRegistry::Image img;
    TEST_ASSERT_TRUE(parseReg(img));
    TEST_ASSERT_EQUAL(1, (int)img.parts.size());
    TEST_ASSERT_EQUAL_UINT8(2, img.parts[0].type);
    TEST_ASSERT_FALSE(img.trySelect(1));
}

void test_create_no_size_on_full_image_is_72(void)
{
    newEmptyImage();
    uint8_t slot;
    { auto r = rawRW(g_path); TEST_ASSERT_EQUAL_UINT8(0, CfsAdmin::createPartition(r.get(), "a", false, 100, &slot)); }
    long before = fileSectors(g_path);
    { auto r = rawRW(g_path); TEST_ASSERT_EQUAL_UINT8(72, CfsAdmin::createPartition(r.get(), "b", false, 0, &slot)); }
    TEST_ASSERT_EQUAL(before, fileSectors(g_path));
    HDDImageRegistry::Image img;
    TEST_ASSERT_TRUE(parseReg(img));
    TEST_ASSERT_EQUAL(1, (int)img.parts.size());
}

void test_default_sets_dp(void)
{
    newEmptyImage();
    uint8_t slot;
    { auto r = rawRW(g_path); CfsAdmin::createPartition(r.get(), "a", false, 100, &slot); }
    { auto r = rawRW(g_path); CfsAdmin::createPartition(r.get(), "b", false, 100, &slot); }
    { auto r = rawRW(g_path); TEST_ASSERT_EQUAL_UINT8(0, CfsAdmin::setDefault(r.get(), 2)); }
    { auto r = rawRW(g_path); TEST_ASSERT_EQUAL_UINT8(77, CfsAdmin::setDefault(r.get(), 5)); }
    HDDImageRegistry::Image img;
    TEST_ASSERT_TRUE(parseReg(img));
    TEST_ASSERT_EQUAL_UINT8(2, img.default_part);
}

void test_delete_removes_entry_and_backup(void)
{
    newEmptyImage();
    uint8_t slot;
    { auto r = rawRW(g_path); CfsAdmin::createPartition(r.get(), "a", false, 100, &slot); }
    { auto r = rawRW(g_path); CfsAdmin::createPartition(r.get(), "b", false, 100, &slot); }
    { auto r = rawRW(g_path); TEST_ASSERT_EQUAL_UINT8(0, CfsAdmin::deletePartitions(r.get(), {1})); }
    { auto r = rawRW(g_path); TEST_ASSERT_EQUAL_UINT8(77, CfsAdmin::deletePartitions(r.get(), {2})); }
    FILE* f = fopen(g_path.c_str(), "rb");
    uint8_t d[512], b[512];
    fseek(f, 512, SEEK_SET); fread(d, 1, 512, f);
    fseek(f, (fileSectors(g_path) - 1) * 512, SEEK_SET); fread(b, 1, 512, f);
    fclose(f);
    TEST_ASSERT_EQUAL_MEMORY(d, b, 512);
    HDDImageRegistry::Image img;
    TEST_ASSERT_TRUE(parseReg(img));
    TEST_ASSERT_EQUAL(1, (int)img.parts.size());
    TEST_ASSERT_EQUAL_STRING("b", mstr::toUTF8(img.parts[0].name).c_str());
}

// Pack moves a CFS partition down; every pointer inside it is absolute, so
// directories, block trees, links and REL data must all still resolve.
void test_pack_moves_partition_files_identical(void)
{
    newEmptyImage();
    uint8_t slot;
    { auto r = rawRW(g_path); CfsAdmin::createPartition(r.get(), "a", false, 300, &slot); }
    { auto r = rawRW(g_path); CfsAdmin::createPartition(r.get(), "b", false, 6000, &slot); }
    auto big = pattern(200000, 31), small = pattern(700, 32);
    TEST_ASSERT_TRUE(writeFile("b/big", big));
    { auto s = openRW(); TEST_ASSERT_EQUAL_UINT8(0, s->makeDirectory("b/dir")); }
    { auto s = openRW(); TEST_ASSERT_EQUAL_UINT8(0, s->makeDirectory("b/dir/deeper")); }
    TEST_ASSERT_TRUE(writeFile("b/dir/deeper/small", small));
    { auto s = openRW(); TEST_ASSERT_EQUAL_UINT8(0, s->makeLink("b/lnk", "dir/deeper/small")); }
    for (int i = 0; i < 20; i++)                 // more than one root directory sector
        TEST_ASSERT_TRUE(writeFile("b/f" + std::to_string(i), pattern(10, 40 + i)));
    uint32_t free_before;
    { auto s = open(std::ios_base::in); TEST_ASSERT_TRUE(s->seekDirectory("b")); free_before = s->countFreeBlocks(); }
    long sectors_before = fileSectors(g_path);

    { auto r = rawRW(g_path); TEST_ASSERT_EQUAL_UINT8(0, CfsAdmin::deletePartitions(r.get(), {1})); }
    uint32_t new_sectors = 0;
    { auto r = rawRW(g_path); TEST_ASSERT_EQUAL_UINT8(0, CfsAdmin::pack(r.get(), &new_sectors)); }
    TEST_ASSERT_EQUAL_UINT32(sectors_before - 300, new_sectors);
    TEST_ASSERT_EQUAL(0, truncate(g_path.c_str(), (off_t)new_sectors * 512));

    HDDImageRegistry::Image img;
    TEST_ASSERT_TRUE(parseReg(img));
    TEST_ASSERT_EQUAL_UINT32(2 + 3, img.parts[0].root_lba);   // moved to the first free sector
    std::vector<uint8_t> got;
    TEST_ASSERT_TRUE(readBack("b/big", got));
    TEST_ASSERT_EQUAL_MEMORY(big.data(), got.data(), big.size());
    TEST_ASSERT_TRUE(readBack("b/lnk", got));
    TEST_ASSERT_EQUAL_MEMORY(small.data(), got.data(), small.size());
    for (int i = 0; i < 20; i++)
    {
        TEST_ASSERT_TRUE(readBack("b/f" + std::to_string(i), got));
        TEST_ASSERT_EQUAL_MEMORY(pattern(10, 40 + i).data(), got.data(), 10);
    }
    auto s = open(std::ios_base::in);
    TEST_ASSERT_TRUE(s->seekDirectory("b"));
    TEST_ASSERT_EQUAL_UINT32(free_before, s->countFreeBlocks());
    // and it can still be written: a scratch frees what it took
    TEST_ASSERT_TRUE(openRW()->removeFile("b/big"));
}

void test_pack_leaves_partition_past_image_end(void)
{
    newEmptyImage();
    uint8_t slot;
    { auto r = rawRW(g_path); CfsAdmin::createPartition(r.get(), "a", false, 100, &slot); }
    { auto r = rawRW(g_path); CfsAdmin::createPartition(r.get(), "b", false, 100, &slot); }
    { auto r = rawRW(g_path); CfsAdmin::deletePartitions(r.get(), {1}); }
    // b claims more than the image holds
    FILE* f = fopen(g_path.c_str(), "r+b");
    uint8_t d[512];
    fseek(f, 512, SEEK_SET); fread(d, 1, 512, f);
    uint32_t bstart = ((d[32 + 0x11]) << 16) | (d[32 + 0x12] << 8) | d[32 + 0x13];
    cfsfix::lba(d + 32 + 0x14, bstart + 900, 0x10);
    fseek(f, 512, SEEK_SET); fwrite(d, 1, 512, f);
    fclose(f);
    long before = fileSectors(g_path);
    uint32_t new_sectors = 0;
    { auto r = rawRW(g_path); TEST_ASSERT_EQUAL_UINT8(0, CfsAdmin::pack(r.get(), &new_sectors)); }
    TEST_ASSERT_EQUAL_UINT32((uint32_t)before, new_sectors);
    f = fopen(g_path.c_str(), "rb");
    fseek(f, 512, SEEK_SET); fread(d, 1, 512, f);
    fclose(f);
    uint32_t after = ((d[32 + 0x11]) << 16) | (d[32 + 0x12] << 8) | d[32 + 0x13];
    TEST_ASSERT_EQUAL_UINT32(bstart, after);
}

int main(int, char**)
{
    UNITY_BEGIN();
    RUN_TEST(test_fixture_reads_as_an_empty_partition);
    RUN_TEST(test_alloc_marks_used_and_free_restores);
    RUN_TEST(test_alloc_never_passes_partition_end);
    RUN_TEST(test_write_small_file_reads_back);
    RUN_TEST(test_write_crosses_128k_reads_back_and_uses_fusecfs_slots);
    RUN_TEST(test_overwrite_replaces_the_file);
    RUN_TEST(test_seventeenth_entry_extends_the_directory);
    RUN_TEST(test_disk_full_mid_write_rolls_back);
    RUN_TEST(test_scratch_frees_everything);
    RUN_TEST(test_rename_keeps_the_data);
    RUN_TEST(test_md_then_file_inside_then_rd);
    RUN_TEST(test_read_only_partition_refuses_writes);
    RUN_TEST(test_rel_create_has_one_ff_record);
    RUN_TEST(test_rel_write_read_record_3);
    RUN_TEST(test_rel_position_past_end_answers_50_then_grows);
    RUN_TEST(test_link_to_file_reads_target);
    RUN_TEST(test_link_to_dir_cd_and_mid_path);
    RUN_TEST(test_link_chain_and_absolute_target);
    RUN_TEST(test_link_loop_is_not_found);
    RUN_TEST(test_scratch_link_keeps_target);
    RUN_TEST(test_link_lists_as_lnk);
    RUN_TEST(test_new_image_is_empty_cfs);
    RUN_TEST(test_create_partition_grows_image_and_reads_back);
    RUN_TEST(test_create_in_gap_first_fit);
    RUN_TEST(test_create_geos_reserves_type_2);
    RUN_TEST(test_create_no_size_on_full_image_is_72);
    RUN_TEST(test_default_sets_dp);
    RUN_TEST(test_delete_removes_entry_and_backup);
    RUN_TEST(test_pack_moves_partition_files_identical);
    RUN_TEST(test_pack_leaves_partition_past_image_end);
    return UNITY_END();
}
