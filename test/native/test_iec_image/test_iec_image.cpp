// Native tests for lib/bus/iec/iec_image.h: which code image a transfer needs,
// and whether the build stored the images.
#include <unity.h>
#include "../../../lib/bus/iec/iec_image.h"

void setUp() {}
void tearDown() {}

void test_image_for_transfer()
{
    TEST_ASSERT_TRUE(iecTransferImage(false, false) == IECImage::Standard);
    TEST_ASSERT_TRUE(iecTransferImage(true,  false) == IECImage::JiffyDOS);
    TEST_ASSERT_TRUE(iecTransferImage(false, true)  == IECImage::None);
    TEST_ASSERT_TRUE(iecTransferImage(true,  true)  == IECImage::JiffyDOS);  // task() tests JiffyDOS first
}

void test_unfilled_slot_is_not_stored()
{
    const uint32_t empty[2] = {0x1ECCA5E5, 0}, zero[2] = {0, 0}, code[2] = {0x3ff44004, 1};
    TEST_ASSERT_FALSE(iecImageStored(empty));
    TEST_ASSERT_FALSE(iecImageStored(zero));
    TEST_ASSERT_TRUE(iecImageStored(code));
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_image_for_transfer);
    RUN_TEST(test_unfilled_slot_is_not_stored);
    return UNITY_END();
}
