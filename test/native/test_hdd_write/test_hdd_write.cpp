// IDE64 CFS (.hdd) write support, against a CFS image built by cfs_fixture.h.
// Every write is read back through the existing READ code, which is proven on
// real images; layout details that the read side cannot see (which tree slot
// a block lands in, bitmap bits) are checked against fusecfs 2.0.4's rules.
#include <unity.h>

#include <cstdio>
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

int main(int, char**)
{
    UNITY_BEGIN();
    RUN_TEST(test_fixture_reads_as_an_empty_partition);
    RUN_TEST(test_alloc_marks_used_and_free_restores);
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
    return UNITY_END();
}
