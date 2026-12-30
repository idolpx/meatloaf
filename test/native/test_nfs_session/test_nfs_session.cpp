// An NFS server that takes longer to mount than the session broker's grace
// period. The broker must leave the session alone until the file is open.
//
// The NFS file system and the broker are the real ones. The libnfs calls are
// replaced below, and a slow one runs a pass of the broker 10 s later.
#include <unity.h>

#include "mdns_stub.h"
#include "../../../lib/meatloaf/network/nfs.h"
#include "../../components/libnfs/mount/libnfs-raw-mount.h"

#include <chrono>
#include <string>

struct SessionBrokerTestAccess
{
    struct Clock : MSession
    {
        static void back(MSession &session, std::chrono::seconds time)
        {
            session.*(&Clock::last_activity) -= time;
        }
    };

    static void pass(int seconds)
    {
        for (auto &entry : SessionBroker::session_repo)
        {
            Clock::back(*entry.second, std::chrono::seconds(seconds));
        }
        SessionBroker::last_keep_alive_check -= std::chrono::seconds(seconds);
        SessionBroker::service();
    }
};

static int mounts;
static bool slow_mount, slow_open, slow_exports, open_fails;
static std::string server_file;
static struct exportnode server_export;

static void take(bool slow)
{
    if (slow)
    {
        SessionBrokerTestAccess::pass(10);
    }
}

static struct nfs_context *const CONTEXT = reinterpret_cast<struct nfs_context *>(1);
static struct nfsfh *const HANDLE = reinterpret_cast<struct nfsfh *>(1);

struct nfs_context *nfs_init_context(void) { return CONTEXT; }
void nfs_destroy_context(struct nfs_context *) {}
char *nfs_get_error(struct nfs_context *) { return const_cast<char *>(""); }
int nfs_get_version(struct nfs_context *) { return 4; }
int nfs_set_version(struct nfs_context *, int) { return 0; }
void nfs_set_dircache(struct nfs_context *, int) {}
void nfs_set_readmax(struct nfs_context *, size_t) {}
void nfs_set_writemax(struct nfs_context *, size_t) {}
void nfs_set_timeout(struct nfs_context *, int) {}
int nfs_mount(struct nfs_context *, const char *, const char *)
{
    mounts++;
    take(slow_mount);
    return 0;
}
int nfs_open(struct nfs_context *, const char *, int, struct nfsfh **handle)
{
    take(slow_open);
    if (open_fails)
    {
        return -EACCES;
    }
    *handle = HANDLE;
    return 0;
}
int nfs_close(struct nfs_context *, struct nfsfh *) { return 0; }
int nfs_fstat64(struct nfs_context *, struct nfsfh *, struct nfs_stat_64 *info)
{
    *info = {};
    return 0;
}
int nfs_write(struct nfs_context *, struct nfsfh *, const void *data, size_t len)
{
    server_file.append(static_cast<const char *>(data), len);
    return len;
}
struct exportnode *mount_getexports_timeout(const char *, int)
{
    take(slow_exports);
    return &server_export;
}
void mount_free_export_list(struct exportnode *) {}

// Only the calls nfs.cpp makes elsewhere
int nfs_read(struct nfs_context *, struct nfsfh *, void *, size_t) { return -1; }
int nfs_lseek(struct nfs_context *, struct nfsfh *, int64_t, int, uint64_t *) { return -1; }
int nfs_stat64(struct nfs_context *, const char *, struct nfs_stat_64 *) { return -1; }
int nfs_statvfs(struct nfs_context *, const char *, struct statvfs *) { return -1; }
int nfs_mkdir(struct nfs_context *, const char *) { return -1; }
int nfs_rmdir(struct nfs_context *, const char *) { return -1; }
int nfs_unlink(struct nfs_context *, const char *) { return -1; }
int nfs_rename(struct nfs_context *, const char *, const char *) { return -1; }
int nfs_opendir(struct nfs_context *, const char *, struct nfsdir **) { return -1; }
struct nfsdirent *nfs_readdir(struct nfs_context *, struct nfsdir *) { return nullptr; }
void nfs_closedir(struct nfs_context *, struct nfsdir *) {}

static std::string file_url = "nfs://server/storage/copy.bin";

void setUp()
{
    SessionBroker::clear();
    mounts = 0;
    slow_mount = slow_open = slow_exports = open_fails = false;
    server_file.clear();
    server_export = {};
    server_export.ex_dir = const_cast<char *>("/storage");
}
void tearDown()
{
    SessionBroker::clear();
}

// What cp does with its destination
static void check_copy()
{
    NFSMFile file(file_url);
    auto out = file.getSourceStream(std::ios_base::out);
    TEST_ASSERT_TRUE(out && out->isOpen());
    SessionBrokerTestAccess::pass(10); // also safe while the file is open
    TEST_ASSERT_EQUAL(4, out->write(reinterpret_cast<const uint8_t *>("DATA"), 4));
    TEST_ASSERT_EQUAL_STRING("DATA", server_file.c_str());
    TEST_ASSERT_EQUAL(1, mounts);
}

void test_copy_to_a_server_that_mounts_slowly()
{
    slow_mount = true;
    check_copy();
}

void test_copy_to_a_server_that_opens_slowly()
{
    slow_open = true;
    check_copy();
}

void test_exports_from_a_slow_server()
{
    slow_exports = true;
    auto session = SessionBroker::obtain<NFSMSession>("server", 2049);
    TEST_ASSERT_EQUAL(1, session->getExports().size());
    TEST_ASSERT_TRUE(session->isConnected());
}

void test_session_goes_when_the_copy_is_done()
{
    check_copy();
    TEST_ASSERT_EQUAL(1, SessionBroker::count());
    SessionBrokerTestAccess::pass(10);
    TEST_ASSERT_EQUAL(0, SessionBroker::count());
}

void test_session_goes_after_a_failed_open()
{
    open_fails = true;
    {
        NFSMStream stream(file_url);
        TEST_ASSERT_FALSE(stream.open(std::ios_base::out));
        TEST_ASSERT_FALSE(stream.isOpen());
    }
    SessionBrokerTestAccess::pass(10);
    TEST_ASSERT_EQUAL(0, SessionBroker::count());
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_copy_to_a_server_that_mounts_slowly);
    RUN_TEST(test_copy_to_a_server_that_opens_slowly);
    RUN_TEST(test_exports_from_a_slow_server);
    RUN_TEST(test_session_goes_when_the_copy_is_done);
    RUN_TEST(test_session_goes_after_a_failed_open);
    return UNITY_END();
}
