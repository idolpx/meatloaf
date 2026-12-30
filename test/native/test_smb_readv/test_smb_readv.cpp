// Large SMB reads on a board with little free memory.
//
// Run: pio test -e native -f native/test_smb_readv
#include <unity.h>

#include <cerrno>
#include <vector>

#include "readv_fake.h"

static const size_t FILE_SIZE = 2500000;
static std::vector<uint8_t> file;

void setUp(void)
{
    file.resize(FILE_SIZE);
    for (size_t i = 0; i < FILE_SIZE; i++)
        file[i] = (i * 7 + i / 251) & 0xFF;
}
void tearDown(void) {}

void test_large_read_needs_little_memory(void)
{
    const size_t header = 80;
    std::vector<uint8_t> got(FILE_SIZE);
    readv_fake_socket(file.data(), FILE_SIZE, 100000);

    size_t done = 0;
    while (done < FILE_SIZE)
    {
        size_t first = done < header ? header - done : 0;
        int count = readv_two(&got[done], first, &got[done] + first, FILE_SIZE - done - first);
        TEST_ASSERT_GREATER_THAN(0, count);
        done += count;
    }
    TEST_ASSERT_TRUE(got == file);
}

void test_small_read_fills_both_buffers(void)
{
    uint8_t first[4], second[8];
    readv_fake_socket(file.data(), 10, 100000);

    TEST_ASSERT_EQUAL(10, readv_two(first, 4, second, 8));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(&file[0], first, 4);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(&file[4], second, 6);
}

void test_no_memory_is_reported_as_such(void)
{
    uint8_t first[4], second[8];
    readv_fake_socket(file.data(), 12, 0);

    TEST_ASSERT_EQUAL(-1, readv_two(first, 4, second, 8));
    TEST_ASSERT_EQUAL(ENOMEM, errno);
}

int main(int argc, char **argv)
{
    UNITY_BEGIN();
    RUN_TEST(test_large_read_needs_little_memory);
    RUN_TEST(test_small_read_fills_both_buffers);
    RUN_TEST(test_no_memory_is_reported_as_such);
    return UNITY_END();
}
