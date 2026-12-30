// Closing an SMB file on a connection that has failed.
//
// Run: pio test -e native -f native/test_smb_close
#include <unity.h>

#include "smb_close_fake.h"

void setUp(void) {}
void tearDown(void) {}

void test_failed_close_keeps_its_data_for_the_queued_request(void)
{
    TEST_ASSERT_LESS_THAN(0, smb_close_run(0, 1));
    TEST_ASSERT_TRUE(smb_close_is_queued());
    TEST_ASSERT_TRUE(smb_close_data_is_live());

    smb_close_cancel_queued();
    TEST_ASSERT_FALSE(smb_close_data_is_live());
    TEST_ASSERT_EQUAL(1, smb_close_frees());
    smb_close_release();
}

void test_connection_lost_after_the_reply_frees_once(void)
{
    TEST_ASSERT_LESS_THAN(0, smb_close_run(1, 1));
    TEST_ASSERT_FALSE(smb_close_is_queued());
    TEST_ASSERT_FALSE(smb_close_data_is_live());
    TEST_ASSERT_EQUAL(1, smb_close_frees());
    smb_close_release();
}

void test_successful_close_frees_once(void)
{
    TEST_ASSERT_EQUAL(0, smb_close_run(1, 0));
    TEST_ASSERT_FALSE(smb_close_data_is_live());
    TEST_ASSERT_EQUAL(1, smb_close_frees());
    smb_close_release();
}

int main(int argc, char **argv)
{
    UNITY_BEGIN();
    RUN_TEST(test_failed_close_keeps_its_data_for_the_queued_request);
    RUN_TEST(test_connection_lost_after_the_reply_frees_once);
    RUN_TEST(test_successful_close_frees_once);
    return UNITY_END();
}
