// The afp:// file system over lib/afp, against servers held in memory.
//
// The file system, lib/afp and the session broker are the real ones. Only the
// C calls into afpfs-ng are replaced, by AFPFakeBridge.h.
#include <unity.h>

#include "mdns_stub.h"
#include "../../../lib/meatloaf/network/afp.h"

#include "AFPFakeBridge.h"

#include <chrono>
#include <memory>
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

    // One pass of the broker, 10 s later.
    static void pass()
    {
        const std::chrono::seconds later(10);
        for (auto &entry : SessionBroker::session_repo)
        {
            Clock::back(*entry.second, later);
        }
        SessionBroker::last_keep_alive_check -= later;
        SessionBroker::service();
    }
};

static AFPMFileSystem file_system;

static const std::string SERVER = "afp://jane:secret@server";

static std::unique_ptr<MFile> file_at(const std::string &path)
{
    return std::unique_ptr<MFile>(file_system.getFile(SERVER + path));
}

// Volume Alpha of Jane's server.
static afp_volume &alpha()
{
    return fake.servers.at("jane").volumes[0];
}

static FakeNode file_node(const std::string &data)
{
    FakeNode node;
    node.data = data;
    return node;
}

static FakeNode dir_node()
{
    FakeNode node;
    node.dir = true;
    return node;
}

static uint32_t put(MStream &stream, const std::string &data)
{
    return stream.write(reinterpret_cast<const uint8_t *>(data.data()), data.size());
}

static std::string get(MStream &stream, uint32_t size)
{
    std::string data(size, '\0');
    data.resize(stream.read(reinterpret_cast<uint8_t *>(&data[0]), size));
    return data;
}

// The server ends the session: afpfs-ng unmounts the volume by itself.
static void server_ends_session()
{
    alpha().attached = false;
    alpha().open_files.clear();
    fake.gone(&alpha());
}

void setUp()
{
    SessionBroker::clear();
    fake.reset();

    afp_server &server = fake.servers["jane"];
    server.user = "jane";
    server.volumes.resize(2);
    server.volumes[0].name = "Alpha";
    server.volumes[1].name = "Beta";
    for (auto &volume : server.volumes)
    {
        volume.server = &server;
    }
    alpha().nodes["/games"] = dir_node();
    alpha().nodes["/games/elite.prg"] = file_node("ELITE");
    alpha().nodes["/games/empty"] = dir_node();
    alpha().nodes["/games/zork.prg"] = file_node("ZORK I");
}

void tearDown()
{
    SessionBroker::clear();
}

void test_reads_a_file()
{
    auto file = file_at("/Alpha/games/zork.prg");
    TEST_ASSERT_TRUE(file->exists());
    TEST_ASSERT_FALSE(file->isDirectory());

    auto stream = file->getSourceStream();
    TEST_ASSERT_TRUE(stream && stream->isOpen());
    TEST_ASSERT_EQUAL(6, stream->size());
    TEST_ASSERT_EQUAL_STRING("ZORK", get(*stream, 4).c_str());
    TEST_ASSERT_EQUAL(4, stream->position());
    TEST_ASSERT_EQUAL_STRING(" I", get(*stream, 10).c_str());
    TEST_ASSERT_TRUE(stream->eos());
    TEST_ASSERT_EQUAL(0, stream->error());

    TEST_ASSERT_TRUE(stream->seek(5));
    TEST_ASSERT_EQUAL_STRING("I", get(*stream, 10).c_str());
    TEST_ASSERT_FALSE(stream->seek(7));
    TEST_ASSERT_EQUAL(6, stream->position());

    TEST_ASSERT_EQUAL(1, fake.logins);
    TEST_ASSERT_EQUAL_STRING("jane", fake.last_user.c_str());
    TEST_ASSERT_EQUAL_STRING("secret", fake.last_password.c_str());
}

void test_writes_a_new_file_and_replaces_an_old_one()
{
    for (const char *path : {"/games/new.prg", "/games/zork.prg"})
    {
        auto stream = file_at(std::string("/Alpha") + path)->getSourceStream(std::ios_base::out);
        TEST_ASSERT_TRUE(stream->isOpen());
        TEST_ASSERT_EQUAL(3, put(*stream, "ABC"));
        TEST_ASSERT_EQUAL(3, stream->size());
        stream->close();
        TEST_ASSERT_EQUAL_STRING("ABC", alpha().nodes[path].data.c_str());
    }
}

void test_append_starts_at_the_end()
{
    auto stream = file_at("/Alpha/games/zork.prg")
                      ->getSourceStream(std::ios_base::out | std::ios_base::app);
    TEST_ASSERT_EQUAL(6, stream->position());
    TEST_ASSERT_EQUAL(1, put(*stream, "I"));
    TEST_ASSERT_EQUAL_STRING("ZORK II", alpha().nodes["/games/zork.prg"].data.c_str());
}

void test_changes_a_file_in_place()
{
    auto stream = file_at("/Alpha/games/zork.prg")
                      ->getSourceStream(std::ios_base::in | std::ios_base::out);
    TEST_ASSERT_TRUE(stream->seek(5));
    TEST_ASSERT_EQUAL(1, put(*stream, "X"));
    TEST_ASSERT_EQUAL_STRING("ZORK X", alpha().nodes["/games/zork.prg"].data.c_str());
}

void test_reports_why_an_open_failed()
{
    struct
    {
        const char *path;
        int error;
    } cases[] = {{"/Alpha/games/none.prg", ENOENT}, {"/Alpha", EISDIR}, {"/", EINVAL}};
    for (const auto &entry : cases)
    {
        auto stream = file_at(entry.path)->getSourceStream();
        TEST_ASSERT_FALSE(stream->isOpen());
        TEST_ASSERT_EQUAL(entry.error, stream->error());
    }
}

void test_lists_the_volumes_without_attaching_them()
{
    std::swap(alpha().name, fake.servers["jane"].volumes[1].name); // Beta comes first
    auto root = file_at("/");
    TEST_ASSERT_TRUE(root->exists());
    TEST_ASSERT_TRUE(root->isDirectory());
    TEST_ASSERT_TRUE(root->rewindDirectory());
    for (const char *name : {"Alpha", "Beta"})
    {
        std::unique_ptr<MFile> volume(root->getNextFileInDir());
        TEST_ASSERT_NOT_NULL(volume.get());
        TEST_ASSERT_EQUAL_STRING(name, volume->name.c_str());
        TEST_ASSERT_EQUAL_STRING((SERVER + "/" + name).c_str(), volume->url.c_str());
        TEST_ASSERT_TRUE(volume->isDirectory());
    }
    TEST_ASSERT_NULL(root->getNextFileInDir());
    TEST_ASSERT_EQUAL(0, fake.attaches);
    TEST_ASSERT_EQUAL(1, fake.logins);
}

void test_lists_a_directory()
{
    alpha().nodes["/games/."] = dir_node();
    alpha().nodes["/games/.."] = dir_node();
    alpha().nodes["/games/.hidden"] = file_node("");
    auto dir = file_at("/Alpha/games");
    TEST_ASSERT_TRUE(dir->isDirectory());

    struct
    {
        const char *name;
        bool is_dir;
        uint32_t size;
    } expected[] = {
        {".hidden", false, 0}, {"elite.prg", false, 5}, {"empty", true, 0}, {"zork.prg", false, 6}};
    TEST_ASSERT_TRUE(dir->rewindDirectory());
    for (const auto &want : expected)
    {
        std::unique_ptr<MFile> entry(dir->getNextFileInDir());
        TEST_ASSERT_NOT_NULL(entry.get());
        TEST_ASSERT_EQUAL_STRING(want.name, entry->name.c_str());
        TEST_ASSERT_EQUAL(want.is_dir, entry->isDirectory());
        TEST_ASSERT_EQUAL(want.size, entry->size);
    }
    TEST_ASSERT_NULL(dir->getNextFileInDir());
    TEST_ASSERT_EQUAL(1, fake.lists);
    TEST_ASSERT_EQUAL(1, fake.logins);

    // It starts over by itself.
    std::unique_ptr<MFile> first(dir->getNextFileInDir());
    TEST_ASSERT_EQUAL_STRING(".hidden", first->name.c_str());
}

void test_an_entry_of_a_listing_opens()
{
    auto dir = file_at("/Alpha/games");
    std::unique_ptr<MFile> entry(dir->getNextFileInDir());
    dir.reset();
    TEST_ASSERT_TRUE(entry->exists());
    TEST_ASSERT_EQUAL_STRING("ELITE", get(*entry->getSourceStream(), 10).c_str());
}

void test_an_empty_directory_is_no_error()
{
    auto dir = file_at("/Alpha/games/empty");
    TEST_ASSERT_TRUE(dir->rewindDirectory());
    TEST_ASSERT_NULL(dir->getNextFileInDir());
    TEST_ASSERT_FALSE(file_at("/Alpha/none")->rewindDirectory());
}

void test_a_wildcard_picks_the_first_match()
{
    auto file = file_at("/Alpha/games/z*");
    TEST_ASSERT_EQUAL_STRING("zork.prg", file->name.c_str());
    TEST_ASSERT_EQUAL_STRING((SERVER + "/Alpha/games/zork.prg").c_str(), file->url.c_str());
    TEST_ASSERT_TRUE(file->exists());
    TEST_ASSERT_EQUAL_STRING("ZORK I", get(*file->getSourceStream(), 10).c_str());
    TEST_ASSERT_FALSE(file_at("/Alpha/games/q*")->exists());

    alpha().nodes["/."] = dir_node();
    TEST_ASSERT_EQUAL_STRING("games", file_at("/Alpha/*")->name.c_str());
}

void test_rename_keeps_the_file_in_its_directory()
{
    TEST_ASSERT_TRUE(file_at("/Alpha/games/zork.prg")->rename("zork2.prg"));
    TEST_ASSERT_EQUAL(1, alpha().nodes.count("/games/zork2.prg"));
    TEST_ASSERT_EQUAL(0, alpha().nodes.count("/games/zork.prg"));

    alpha().nodes["/top"] = file_node("");
    TEST_ASSERT_TRUE(file_at("/Alpha/top")->rename("first"));
    TEST_ASSERT_EQUAL(1, alpha().nodes.count("/first"));
    TEST_ASSERT_FALSE(file_at("/Alpha/first")->rename(""));
}

void test_makes_and_removes()
{
    TEST_ASSERT_TRUE(file_at("/Alpha/games/saves")->mkDir());
    TEST_ASSERT_TRUE(alpha().nodes.at("/games/saves").dir);
    TEST_ASSERT_TRUE(file_at("/Alpha/games/saves")->remove());
    TEST_ASSERT_TRUE(file_at("/Alpha/games/empty")->rmDir());
    TEST_ASSERT_TRUE(file_at("/Alpha/games/zork.prg")->remove());
    TEST_ASSERT_FALSE(file_at("/Alpha/games/zork.prg")->remove());
    TEST_ASSERT_FALSE(file_at("/Alpha/games")->remove()); // not empty
    TEST_ASSERT_EQUAL(2, alpha().nodes.size());
}

void test_reports_dates_and_free_space()
{
    alpha().nodes["/games/zork.prg"].created = 1000;
    alpha().nodes["/games/zork.prg"].modified = 2000;
    fake.free_bytes = 5ULL << 30;
    auto file = file_at("/Alpha/games/zork.prg");
    TEST_ASSERT_EQUAL(1000, file->getCreationTime());
    TEST_ASSERT_EQUAL(2000, file->getLastWrite());
    TEST_ASSERT_EQUAL_UINT64(5ULL << 30, file->getAvailableSpace());
    fake.free_error = -EIO;
    TEST_ASSERT_EQUAL_UINT64(0, file->getAvailableSpace());
}

void test_a_failed_login_or_volume_gives_no_file()
{
    TEST_ASSERT_FALSE(file_at("/Gamma/file")->exists());
    fake.login_error = -EACCES;
    auto file = file_at("/Alpha/games/zork.prg");
    TEST_ASSERT_FALSE(file->exists());
    TEST_ASSERT_FALSE(file->rewindDirectory());
    const int logins = fake.logins;
    TEST_ASSERT_NULL(file->getNextFileInDir());
    TEST_ASSERT_EQUAL(logins, fake.logins); // it does not try again
    TEST_ASSERT_EQUAL(0, SessionBroker::count());
}

void test_a_port_that_is_no_number_gives_no_file()
{
    std::unique_ptr<MFile> file(file_system.getFile("afp://server:x/Alpha"));
    TEST_ASSERT_FALSE(file->exists());
    TEST_ASSERT_EQUAL(0, fake.logins);
}

void test_an_open_session_needs_the_same_password()
{
    auto file = file_at("/Alpha/games/zork.prg");
    std::unique_ptr<MFile> other(file_system.getFile("afp://jane:wrong@server/Alpha"));
    TEST_ASSERT_FALSE(other->exists());
    std::unique_ptr<MFile> guest(file_system.getFile("afp://server/Alpha"));
    TEST_ASSERT_TRUE(guest->exists());
    TEST_ASSERT_EQUAL(2, SessionBroker::count());
}

void test_logs_in_again_after_the_server_ended_the_session()
{
    auto file = file_at("/Alpha/games/zork.prg");
    auto stream = file->getSourceStream();
    server_ends_session();

    TEST_ASSERT_FALSE(stream->isOpen());
    TEST_ASSERT_EQUAL(0, get(*stream, 4).size());
    TEST_ASSERT_EQUAL(ENOTCONN, stream->error());

    TEST_ASSERT_TRUE(file->exists());
    TEST_ASSERT_EQUAL(2, fake.logins);
    TEST_ASSERT_EQUAL_STRING("ZORK", get(*file->getSourceStream(), 4).c_str());

    stream.reset(); // the old stream leaves the new session alone
    TEST_ASSERT_TRUE(alpha().attached);
}

void test_the_broker_leaves_a_busy_session_alone()
{
    fake.while_busy = SessionBrokerTestAccess::pass;
    auto file = file_at("/Alpha/games/zork.prg");
    TEST_ASSERT_TRUE(file->exists());
    TEST_ASSERT_TRUE(file_at("/Beta")->exists());
    TEST_ASSERT_TRUE(file_at("/Alpha/games")->rewindDirectory());
    TEST_ASSERT_TRUE(file_at("/Alpha/games/z*")->exists());
    TEST_ASSERT_TRUE(file_at("/Alpha/new")->mkDir());
    TEST_ASSERT_TRUE(file_at("/Alpha/new")->rename("old"));
    TEST_ASSERT_TRUE(file_at("/Alpha/old")->rmDir());
    file->getAvailableSpace();
    TEST_ASSERT_EQUAL(0, fake.logouts);

    auto stream = file->getSourceStream();
    SessionBrokerTestAccess::pass(); // also while only the stream is open
    TEST_ASSERT_TRUE(stream->isOpen());
    TEST_ASSERT_EQUAL(1, SessionBroker::count());
    TEST_ASSERT_EQUAL(0, fake.logouts);
}

void test_logs_out_when_nothing_is_open()
{
    {
        auto stream = file_at("/Alpha/games/zork.prg")->getSourceStream();
        stream->close();
        stream->close();
        file_at("/Alpha/none")->getSourceStream(); // a failed open holds nothing
    }
    SessionBrokerTestAccess::pass();
    TEST_ASSERT_EQUAL(0, SessionBroker::count());
    TEST_ASSERT_FALSE(alpha().attached);
    TEST_ASSERT_EQUAL(1, fake.logouts);
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_reads_a_file);
    RUN_TEST(test_writes_a_new_file_and_replaces_an_old_one);
    RUN_TEST(test_append_starts_at_the_end);
    RUN_TEST(test_changes_a_file_in_place);
    RUN_TEST(test_reports_why_an_open_failed);
    RUN_TEST(test_lists_the_volumes_without_attaching_them);
    RUN_TEST(test_lists_a_directory);
    RUN_TEST(test_an_entry_of_a_listing_opens);
    RUN_TEST(test_an_empty_directory_is_no_error);
    RUN_TEST(test_a_wildcard_picks_the_first_match);
    RUN_TEST(test_rename_keeps_the_file_in_its_directory);
    RUN_TEST(test_makes_and_removes);
    RUN_TEST(test_reports_dates_and_free_space);
    RUN_TEST(test_a_failed_login_or_volume_gives_no_file);
    RUN_TEST(test_a_port_that_is_no_number_gives_no_file);
    RUN_TEST(test_an_open_session_needs_the_same_password);
    RUN_TEST(test_logs_in_again_after_the_server_ended_the_session);
    RUN_TEST(test_the_broker_leaves_a_busy_session_alone);
    RUN_TEST(test_logs_out_when_nothing_is_open);
    return UNITY_END();
}
