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

// D64MStream::seek() inside a file. The directory's block count is only a
// label: disks with a decorated listing say 0 or 1 for files of any length, and
// a 1541 follows the links. The fixture is made by VICE's c1541.
#include <unity.h>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>
#include "media/disk/d64.h"
#include "../test_disk_write/file_container_stream.h"
#include "../test_disk_write/c1541_oracle.h"

static const char* kHost = "build_seek_host.bin";
static const char* kD64 = "build_seek.d64";

static const uint32_t kFileSize = 3000;             // 12 blocks, 206 bytes in the last
static const uint16_t kBlocks = 12;
static const long kBlockCount = (17 * 21 + 1) * 256 + 30;   // first entry of 18/1

void setUp(void) {}
void tearDown(void) { remove(kHost); remove(kD64); }

static uint8_t byte_at(uint32_t i) { return (uint8_t)(i * 7 + i / 254); }

// A disk with one file, whose directory entry says it has `blocks` blocks.
static std::shared_ptr<D64MStream> open_file(uint16_t blocks)
{
    std::vector<uint8_t> data(kFileSize);
    for (uint32_t i = 0; i < kFileSize; i++) data[i] = byte_at(i);
    FILE* fp = fopen(kHost, "wb");
    TEST_ASSERT_NOT_NULL(fp);
    fwrite(data.data(), 1, data.size(), fp);
    fclose(fp);

    int rc = 0;
    std::string out = c1541_run("-format " + c1541_quote("t,01") + " d64 " + c1541_quote(kD64) +
                                " -write " + c1541_quote(kHost) + " data", &rc);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, rc, out.c_str());

    fp = fopen(kD64, "r+b");
    TEST_ASSERT_NOT_NULL(fp);
    fseek(fp, kBlockCount, SEEK_SET);
    TEST_ASSERT_EQUAL_INT(kBlocks, fgetc(fp));       // this is the block count
    const uint8_t count[2] = { (uint8_t)(blocks & 0xFF), (uint8_t)(blocks >> 8) };
    fseek(fp, kBlockCount, SEEK_SET);
    fwrite(count, 1, 2, fp);
    fclose(fp);

    auto image = std::make_shared<D64MStream>(std::make_shared<FileContainerStream>(kD64));
    image->mode = std::ios_base::in;
    TEST_ASSERT_TRUE(image->seekPath("data"));
    return image;
}

// Seeks to `offset` and reads the rest of that block. In the last block the
// file has to end where its link says. (That a plain read goes on into the next
// block whatever the count says is readFile()'s part, not tested here.)
static void check_from(D64MStream& image, uint32_t offset)
{
    std::string at = "seek to " + std::to_string(offset);
    TEST_ASSERT_TRUE_MESSAGE(image.seek(offset), at.c_str());

    const bool last = offset / 254 == kBlocks - 1u;
    const uint32_t end = last ? kFileSize : (offset / 254 + 1) * 254;
    uint8_t buf[254];
    uint32_t pos = offset, n;
    while (pos < end && (n = image.read(buf, sizeof(buf))) > 0)
        for (uint32_t i = 0; i < n; i++, pos++)
            TEST_ASSERT_EQUAL_HEX8_MESSAGE(byte_at(pos), buf[i], at.c_str());
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(end, pos, at.c_str());
    if (last)
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, image.read(buf, sizeof(buf)), at.c_str());
}

static void check_offsets(uint16_t blocks)
{
    if (!c1541_available()) TEST_IGNORE_MESSAGE("c1541 not found; set C1541 env var");
    for (uint32_t offset : { 0u, 253u, 254u, 1500u, 2793u, 2794u, 2999u })
        check_from(*open_file(blocks), offset);
}

void test_seek_with_the_right_block_count(void) { check_offsets(kBlocks); }
void test_seek_with_block_count_1(void) { check_offsets(1); }
void test_seek_with_block_count_0(void) { check_offsets(0); }

void test_seek_past_the_end_is_refused(void)
{
    if (!c1541_available()) TEST_IGNORE_MESSAGE("c1541 not found; set C1541 env var");
    TEST_ASSERT_FALSE(open_file(kBlocks)->seek(kFileSize + 1));
    TEST_ASSERT_FALSE(open_file(1)->seek(kFileSize + 1));
}

int main(int, char**)
{
    UNITY_BEGIN();
    RUN_TEST(test_seek_with_the_right_block_count);
    RUN_TEST(test_seek_with_block_count_1);
    RUN_TEST(test_seek_with_block_count_0);
    RUN_TEST(test_seek_past_the_end_is_refused);
    return UNITY_END();
}
