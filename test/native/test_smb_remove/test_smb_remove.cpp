// Removing folders on a server that answers success for a folder that is not
// empty and keeps it, as Samba does.
//
// The SMB file system is the real one; the libsmb2 calls are replaced below.
#include <unity.h>

#include "mdns_stub.h"
#include "../../../lib/meatloaf/network/smb.h"

#include <cerrno>
#include <set>
#include <string>

static std::set<std::string> folders, files;

static bool has_entries(const std::string &folder)
{
    for (const auto &list : {folders, files})
    {
        auto entry = list.lower_bound(folder + "/");
        if (entry != list.end() && entry->compare(0, folder.size() + 1, folder + "/") == 0)
        {
            return true;
        }
    }
    return false;
}

int smb2_rmdir(struct smb2_context *, const char *path)
{
    if (folders.count(path) == 0)
    {
        return -ENOENT;
    }
    if (!has_entries(path))
    {
        folders.erase(path);
    }
    return 0;
}
int smb2_unlink(struct smb2_context *, const char *path)
{
    return files.erase(path) ? 0 : -ENOENT;
}
int smb2_stat(struct smb2_context *, const char *path, struct smb2_stat_64 *info)
{
    *info = {};
    info->smb2_type = folders.count(path) ? SMB2_TYPE_DIRECTORY : SMB2_TYPE_FILE;
    return folders.count(path) || files.count(path) ? 0 : -ENOENT;
}

static struct smb2_context *const CONTEXT = reinterpret_cast<struct smb2_context *>(1);
struct smb2_context *smb2_init_context(void) { return CONTEXT; }
void smb2_destroy_context(struct smb2_context *) {}
int smb2_connect_share(struct smb2_context *, const char *, const char *, const char *) { return 0; }
void smb2_set_version(struct smb2_context *, enum smb2_negotiate_version) {}
void smb2_set_authentication(struct smb2_context *, int) {}
void smb2_set_user(struct smb2_context *, const char *) {}
void smb2_set_password(struct smb2_context *, const char *) {}
void smb2_set_domain(struct smb2_context *, const char *) {}
const char *smb2_get_error(struct smb2_context *) { return ""; }

// Only the calls smb.cpp makes elsewhere
struct smb2fh *smb2_open(struct smb2_context *, const char *, int) { return nullptr; }
int smb2_close(struct smb2_context *, struct smb2fh *) { return -1; }
int smb2_fstat(struct smb2_context *, struct smb2fh *, struct smb2_stat_64 *) { return -1; }
int smb2_read(struct smb2_context *, struct smb2fh *, uint8_t *, uint32_t) { return -1; }
int smb2_write(struct smb2_context *, struct smb2fh *, const uint8_t *, uint32_t) { return -1; }
int64_t smb2_lseek(struct smb2_context *, struct smb2fh *, int64_t, int, uint64_t *) { return -1; }
int smb2_mkdir(struct smb2_context *, const char *) { return -1; }
int smb2_rename(struct smb2_context *, const char *, const char *) { return -1; }
int smb2_statvfs(struct smb2_context *, const char *, struct smb2_statvfs *) { return -1; }
struct smb2dir *smb2_opendir(struct smb2_context *, const char *) { return nullptr; }
struct smb2dirent *smb2_readdir(struct smb2_context *, struct smb2dir *) { return nullptr; }
void smb2_closedir(struct smb2_context *, struct smb2dir *) {}
void smb2_free_data(struct smb2_context *, void *) {}
int smb2_share_enum_async(struct smb2_context *, smb2_command_cb, void *) { return -1; }
t_socket smb2_get_fd(struct smb2_context *) { return -1; }
int smb2_which_events(struct smb2_context *) { return 0; }
int smb2_service(struct smb2_context *, int) { return -1; }

static bool removeIt(const char *path)
{
    return SMBMFile(std::string("smb://server/share/") + path).remove();
}
static bool rmDir(const char *path)
{
    return SMBMFile(std::string("smb://server/share/") + path).rmDir();
}

void setUp()
{
    SessionBroker::clear();
    folders = {"games", "games/new", "empty"};
    files = {"games/one.prg", "games/new/two.prg"};
}
void tearDown()
{
    SessionBroker::clear();
}

void test_folder_with_files_is_not_reported_as_removed()
{
    TEST_ASSERT_FALSE(removeIt("games"));
    TEST_ASSERT_FALSE(rmDir("games"));
    TEST_ASSERT_EQUAL(1, folders.count("games"));
}

void test_empty_folder_is_removed()
{
    TEST_ASSERT_TRUE(removeIt("empty"));
    TEST_ASSERT_EQUAL(0, folders.count("empty"));
    TEST_ASSERT_FALSE(rmDir("empty"));
}

void test_tree_is_removed_from_the_inside_out()
{
    TEST_ASSERT_TRUE(removeIt("games/one.prg"));
    TEST_ASSERT_FALSE(removeIt("games/new"));
    TEST_ASSERT_TRUE(removeIt("games/new/two.prg"));
    TEST_ASSERT_TRUE(rmDir("games/new"));
    TEST_ASSERT_TRUE(rmDir("games"));
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_folder_with_files_is_not_reported_as_removed);
    RUN_TEST(test_empty_folder_is_removed);
    RUN_TEST(test_tree_is_removed_from_the_inside_out);
    return UNITY_END();
}
