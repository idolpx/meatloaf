// Burst commands of the 1571/1581 and their status bytes.
#include <unity.h>
#include <string.h>
#include <initializer_list>

#include "../../../lib/bus/iec/iec_burst.h"
#include "../../../lib/bus/iec/iec_burst.cpp"

void setUp() {}
void tearDown() {}

static void test_sector_commands()
{
    uint8_t cmd[8];
    const uint8_t read71[] = { 'U', '0', 0x00, 1, 20, 3 }, read81[] = { 'U', '0', 0x80, 40, 0, 40 };
    const uint8_t write71[] = { 'U', '0', 0x02, 1, 20, 3 }, write81[] = { 'U', '0', 0x82, 40, 0, 40 };

    TEST_ASSERT_EQUAL(6, iecBurstRead(cmd, false, 1, 20, 3));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(read71, cmd, 6);
    TEST_ASSERT_EQUAL(6, iecBurstRead(cmd, true, 40, 0, 40));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(read81, cmd, 6);
    TEST_ASSERT_EQUAL(6, iecBurstWrite(cmd, false, 1, 20, 3));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(write71, cmd, 6);
    TEST_ASSERT_EQUAL(6, iecBurstWrite(cmd, true, 40, 0, 40));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(write81, cmd, 6);
}

static void test_interleave_command()
{
    uint8_t cmd[4];
    const uint8_t want[] = { 'U', '0', 0x08, 5 };
    TEST_ASSERT_EQUAL(4, iecBurstInterleave(cmd, 5));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, cmd, 4);
}

static void test_load_command()
{
    uint8_t cmd[8];
    const uint8_t want[] = { 'U', '0', 0x9F, 'H', 'E', 'L', 'L', 'O' };
    TEST_ASSERT_EQUAL(8, iecBurstLoad(cmd, sizeof cmd, "HELLO"));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, cmd, 8);
    TEST_ASSERT_EQUAL(0, iecBurstLoad(cmd, sizeof cmd, "HELLO6"));
    TEST_ASSERT_EQUAL(0, iecBurstLoad(cmd, sizeof cmd, ""));
}

static void test_status()
{
    TEST_ASSERT_FALSE(iecBurstFailed(0x00));
    TEST_ASSERT_FALSE(iecBurstFailed(0x01));
    TEST_ASSERT_FALSE(iecBurstFailed(0x80));
    TEST_ASSERT_TRUE(iecBurstFailed(0x02));
    TEST_ASSERT_TRUE(iecBurstFailed(0x15));
    TEST_ASSERT_EQUAL_STRING("write protect", iecBurstErrorText(0x08));
    TEST_ASSERT_EQUAL_STRING("drive not ready", iecBurstErrorText(0x8F));
}

// Interleave 5 reaches every sector of every 1541/1571 zone
static void test_interleave_covers_a_track()
{
    for (uint8_t sectors : { 21, 19, 18, 17 }) {
        uint32_t seen = 0;
        uint8_t s = 0;
        for (int i = 0; i < sectors; i++) {
            TEST_ASSERT_FALSE(seen & (1u << s));
            seen |= 1u << s;
            s = iecBurstNextSector(s, 5, sectors);
        }
        TEST_ASSERT_EQUAL_HEX32((1u << sectors) - 1, seen);
        TEST_ASSERT_EQUAL(0, s);
    }
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_sector_commands);
    RUN_TEST(test_interleave_command);
    RUN_TEST(test_load_command);
    RUN_TEST(test_status);
    RUN_TEST(test_interleave_covers_a_track);
    return UNITY_END();
}
