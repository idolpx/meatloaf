// What libsmb2 sends to remove a folder.
#include <unity.h>

#include <cerrno>
#include <ctime>

#include "smb2.h"
#include "smb_rmdir_fake.h"

void setUp() { smb_rmdir_start(); }
void tearDown() {}

void test_a_folder_is_opened_deleted_and_closed()
{
    TEST_ASSERT_EQUAL(SMB2_CREATE, smb_rmdir_command());
    TEST_ASSERT_EQUAL_HEX32(SMB2_FILE_DIRECTORY_FILE, smb_rmdir_create_options());

    smb_rmdir_answer(SMB2_STATUS_SUCCESS);
    TEST_ASSERT_EQUAL(SMB2_SET_INFO, smb_rmdir_command());
    TEST_ASSERT_TRUE(smb_rmdir_deletes());

    smb_rmdir_answer(SMB2_STATUS_SUCCESS);
    TEST_ASSERT_EQUAL(SMB2_CLOSE, smb_rmdir_command());
    TEST_ASSERT_EQUAL(0, smb_rmdir_calls());

    smb_rmdir_answer(SMB2_STATUS_SUCCESS);
    TEST_ASSERT_EQUAL(-1, smb_rmdir_command());
    TEST_ASSERT_EQUAL(1, smb_rmdir_calls());
    TEST_ASSERT_EQUAL(0, smb_rmdir_result());
}

void test_a_folder_that_is_not_empty_is_closed_and_reported()
{
    smb_rmdir_answer(SMB2_STATUS_SUCCESS);
    TEST_ASSERT_EQUAL(SMB2_SET_INFO, smb_rmdir_command());
    smb_rmdir_answer(SMB2_STATUS_DIRECTORY_NOT_EMPTY);
    TEST_ASSERT_EQUAL(SMB2_CLOSE, smb_rmdir_command());
    smb_rmdir_answer(SMB2_STATUS_SUCCESS);
    TEST_ASSERT_EQUAL(1, smb_rmdir_calls());
    TEST_ASSERT_EQUAL(-ENOTEMPTY, smb_rmdir_result());
}

void test_a_file_is_not_deleted()
{
    smb_rmdir_answer(SMB2_STATUS_NOT_A_DIRECTORY);
    TEST_ASSERT_EQUAL(-1, smb_rmdir_command());
    TEST_ASSERT_EQUAL(1, smb_rmdir_calls());
    TEST_ASSERT_EQUAL(-ENOTDIR, smb_rmdir_result());
}

void test_a_lost_connection_sends_nothing_more()
{
    smb_rmdir_answer(SMB2_STATUS_SUCCESS);
    TEST_ASSERT_EQUAL(SMB2_SET_INFO, smb_rmdir_command());
    smb_rmdir_answer(SMB2_STATUS_CANCELLED);
    TEST_ASSERT_EQUAL(-1, smb_rmdir_command());
    TEST_ASSERT_EQUAL(1, smb_rmdir_calls());
    TEST_ASSERT_LESS_THAN(0, smb_rmdir_result());
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_a_folder_is_opened_deleted_and_closed);
    RUN_TEST(test_a_folder_that_is_not_empty_is_closed_and_reported);
    RUN_TEST(test_a_file_is_not_deleted);
    RUN_TEST(test_a_lost_connection_sends_nothing_more);
    return UNITY_END();
}
