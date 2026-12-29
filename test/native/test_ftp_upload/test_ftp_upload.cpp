// FTP uploads: what the server gets, and what close() says about it. Also the
// seek arithmetic that the file handlers share.
//
// The FTP client is the real one, talking to a small server on loopback.
// FileCache is replaced by one that only notes what it is told to forget.

#include <unity.h>

#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <string>
#include <thread>

#include "fnSystem.h"

#include "../../../lib/FileSystem/fnFileCache.h"
#include "../../../lib/FileSystem/fnFileMem.h"
#include "../../../lib/FileSystem/fnFsFTP.h"

MlStubSystem fnSystem;

static std::string discarded;

FileHandler *FileCache::open(const char *, const char *, const char *) { return nullptr; }
fc_handle *FileCache::create(const char *, const char *, int, int) { return nullptr; }
size_t FileCache::write(fc_handle *, const void *, size_t) { return 0; }
FileHandler *FileCache::reopen(fc_handle *, const char *) { return nullptr; }
void FileCache::remove(fc_handle *) {}
void FileCache::discard(const char *, const char *path) { discarded += path; }

// ---------------------------------------------------------------- the server

enum Behaviour
{
    STORE,
    REFUSE,        // answers STOR with 550
    FAIL_AT_END,   // takes the data, then answers 452
    CUT_SHORT,     // closes the data connection early, then confirms the file
};

static Behaviour behaviour;
static std::string stored;
static bool is_stored;

static int listen_on_loopback(unsigned short &port)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t len = sizeof(addr);
    TEST_ASSERT_EQUAL(0, bind(fd, (struct sockaddr *)&addr, len));
    TEST_ASSERT_EQUAL(0, listen(fd, 1));
    getsockname(fd, (struct sockaddr *)&addr, &len);
    port = ntohs(addr.sin_port);
    return fd;
}

static void reply(int fd, const std::string &text)
{
    send(fd, text.data(), text.size(), MSG_NOSIGNAL);
}

static void serve_stor(int control, int data_listener)
{
    if (behaviour == REFUSE)
    {
        reply(control, "550 no\r\n");
        return;
    }
    stored.clear();
    is_stored = true;
    reply(control, "150 send it\r\n");
    int data = accept(data_listener, nullptr, nullptr);
    char buf[4096];
    for (ssize_t n; (n = recv(data, buf, sizeof(buf), 0)) > 0;)
    {
        stored.append(buf, n);
        if (behaviour == CUT_SHORT)
            break;
    }
    close(data);
    reply(control, behaviour == FAIL_AT_END ? "452 no room\r\n" : "226 done\r\n");
}

static void serve(int listener, int data_listener, unsigned short data_port)
{
    int control = accept(listener, nullptr, nullptr);
    reply(control, "220 ready\r\n");
    std::string line;
    for (char c; recv(control, &c, 1, 0) == 1;)
    {
        line += c;
        if (c != '\n')
            continue;
        std::string command = line.substr(0, 4);
        line.clear();

        if (command == "USER")
            reply(control, "331 password\r\n");
        else if (command == "PASS")
            reply(control, "230 logged in\r\n");
        else if (command == "TYPE")
            reply(control, "200 ok\r\n");
        else if (command == "EPSV")
            reply(control, "229 ok (|||" + std::to_string(data_port) + "|)\r\n");
        else if (command == "LIST")
        {
            reply(control, "150 list\r\n");
            int data = accept(data_listener, nullptr, nullptr);
            reply(data, "-rw-r--r-- 1 u g 5 Jan 01 2026 old.prg\r\n");
            if (is_stored)
                reply(data, "-rw-r--r-- 1 u g 5 Jan 01 2026 new.prg\r\n");
            close(data);
            reply(control, "226 done\r\n");
        }
        else if (command == "STOR")
            serve_stor(control, data_listener);
        else
            reply(control, "502 not implemented\r\n");
    }
    close(control);
}

template <typename Client>
static void with_server(Behaviour how, Client client)
{
    behaviour = how;
    stored.clear();
    is_stored = false;
    discarded.clear();

    unsigned short port, data_port;
    int listener = listen_on_loopback(port);
    int data_listener = listen_on_loopback(data_port);
    std::thread server(serve, listener, data_listener, data_port);

    alarm(20); // ends a run that waits forever
    bool started;
    {
        FileSystemFTP fs;
        started = fs.start(("ftp://127.0.0.1:" + std::to_string(port) + "/").c_str());
        if (started)
            client(fs);
    }
    alarm(0);

    server.join();
    close(listener);
    close(data_listener);
    TEST_ASSERT_TRUE(started);
}

// Returns what close() said, or 1 if the file did not open.
static int upload(FileSystemFTP &fs, const std::string &data)
{
    FileHandler *fh = fs.filehandler_open("/new.prg", "w");
    if (fh == nullptr)
        return 1;
    for (size_t sent = 0; sent < data.size();)
    {
        std::string part = data.substr(sent, 1000);
        if (fh->write(part.data(), 1, part.size()) != part.size())
            break;
        sent += part.size();
    }
    return fh->close(true);
}

static int count_files(FileSystemFTP &fs)
{
    int count = 0;
    if (!fs.dir_open("/", "", DIR_OPTION_UNSORTED))
        return -1;
    while (fs.dir_read() != nullptr)
        count++;
    fs.dir_close();
    return count;
}

void setUp() {}
void tearDown() {}

// ----------------------------------------------------------------- the tests

void test_upload_arrives()
{
    std::string data;
    for (size_t i = 0; i < 300000; i++)
        data += (char)(i * 7 + i / 251);
    int closed = 1;
    with_server(STORE, [&](FileSystemFTP &fs) { closed = upload(fs, data); });
    TEST_ASSERT_EQUAL(0, closed);
    TEST_ASSERT_TRUE(stored == data);
}

void test_upload_forgets_the_old_copy_and_listing()
{
    int before = 0, after = 0;
    with_server(STORE, [&](FileSystemFTP &fs) {
        before = count_files(fs);
        upload(fs, "hello");
        after = count_files(fs);
    });
    TEST_ASSERT_EQUAL(1, before);
    TEST_ASSERT_EQUAL(2, after);
    TEST_ASSERT_EQUAL_STRING("/new.prg", discarded.c_str());
}

void test_refused_upload_keeps_the_old_copy()
{
    int closed = 0;
    with_server(REFUSE, [&](FileSystemFTP &fs) { closed = upload(fs, "hello"); });
    TEST_ASSERT_EQUAL(1, closed);
    TEST_ASSERT_EQUAL_STRING("", discarded.c_str());
}

void test_upload_refused_at_the_end_fails()
{
    int closed = 0;
    with_server(FAIL_AT_END, [&](FileSystemFTP &fs) { closed = upload(fs, "hello"); });
    TEST_ASSERT_EQUAL(-1, closed);
}

// The server cannot tell a file that was cut short from a complete one.
void test_upload_cut_short_fails_although_confirmed()
{
    int closed = 0;
    with_server(CUT_SHORT, [&](FileSystemFTP &fs) { closed = upload(fs, std::string(8000000, 'x')); });
    TEST_ASSERT_EQUAL(-1, closed);
}

struct SeekProbe : FileHandlerMem
{
    using FileHandler::seek_target;
};

void test_seek_target()
{
    long target = 0;
    TEST_ASSERT_TRUE(SeekProbe::seek_target(5, SEEK_SET, 10, 100, &target));
    TEST_ASSERT_EQUAL(5, target);
    TEST_ASSERT_TRUE(SeekProbe::seek_target(-4, SEEK_CUR, 10, 100, &target));
    TEST_ASSERT_EQUAL(6, target);
    TEST_ASSERT_TRUE(SeekProbe::seek_target(-1, SEEK_END, 10, 100, &target));
    TEST_ASSERT_EQUAL(99, target);
}

void test_impossible_seek_changes_nothing()
{
    long target = 7;
    errno = 0;
    TEST_ASSERT_FALSE(SeekProbe::seek_target(-1, SEEK_SET, 10, 100, &target));
    TEST_ASSERT_EQUAL(EINVAL, errno);
    TEST_ASSERT_FALSE(SeekProbe::seek_target(-11, SEEK_CUR, 10, 100, &target));
    TEST_ASSERT_FALSE(SeekProbe::seek_target(0, 99, 10, 100, &target));
    TEST_ASSERT_FALSE(SeekProbe::seek_target(5, SEEK_END, 10, -1, &target)); // unknown size
    TEST_ASSERT_EQUAL(7, target);
}

void test_file_in_memory_seeks_back_from_its_end()
{
    FileHandlerMem file;
    TEST_ASSERT_EQUAL(6, file.write("abcdef", 1, 6));
    char last[3] = {};
    TEST_ASSERT_EQUAL(0, file.seek(-2, SEEK_END));
    TEST_ASSERT_EQUAL(2, file.read(last, 1, 2));
    TEST_ASSERT_EQUAL_STRING("ef", last);
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_upload_arrives);
    RUN_TEST(test_upload_forgets_the_old_copy_and_listing);
    RUN_TEST(test_refused_upload_keeps_the_old_copy);
    RUN_TEST(test_upload_refused_at_the_end_fails);
    RUN_TEST(test_upload_cut_short_fails_although_confirmed);
    RUN_TEST(test_seek_target);
    RUN_TEST(test_impossible_seek_changes_nothing);
    RUN_TEST(test_file_in_memory_seeks_back_from_its_end);
    return UNITY_END();
}
