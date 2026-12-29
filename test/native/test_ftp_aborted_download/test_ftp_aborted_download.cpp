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

// FTP downloads that the server breaks off, by answering 426, by hanging up or
// by sending nothing more, and logins that it ends while nobody reads.
//
// The FTP client is the real one, talking to a small server on loopback.
// FileCache is replaced by one that keeps the file in memory.

#include <unity.h>

#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstring>
#include <string>
#include <thread>

#include "fnSystem.h"

#include "../../../lib/FileSystem/fnFileCache.h"
#include "../../../lib/FileSystem/fnFsFTP.h"
#include "../../../lib/meatloaf/network/ftp.h"

MlStubSystem fnSystem;

// ------------------------------------------------------------ the file cache

class MemoryFile : public FileHandler
{
    std::string _data;
    size_t _pos = 0;

public:
    explicit MemoryFile(const std::string &data) : _data(data) {}
    int close(bool destroy) override
    {
        if (destroy)
            delete this;
        return 0;
    }
    int seek(long int, int) override { return -1; }
    long int tell() override { return _pos; }
    size_t read(void *ptr, size_t size, size_t n) override
    {
        size_t len = _data.copy((char *)ptr, size * n, _pos);
        _pos += len;
        return len / size;
    }
    size_t write(const void *, size_t, size_t) override { return 0; }
    int flush() override { return 0; }
};

static std::string cached;

FileHandler *FileCache::open(const char *, const char *, const char *) { return nullptr; }
fc_handle *FileCache::create(const char *, const char *, int, int)
{
    cached.clear();
    return new fc_handle();
}
size_t FileCache::write(fc_handle *, const void *data, size_t len)
{
    cached.append((const char *)data, len);
    return len;
}
FileHandler *FileCache::reopen(fc_handle *fc, const char *)
{
    delete fc;
    return new MemoryFile(cached);
}
void FileCache::remove(fc_handle *fc) { delete fc; }
void FileCache::discard(const char *, const char *) {}

// ---------------------------------------------------------------- the server

enum Failure
{
    REPLY_426,
    HANG_UP,
    HANG_UP_FOR_GOOD, // and take no REST after that
    STALL,            // keep both connections open and say nothing
};

static const size_t FILE_SIZE = 30000;
static const size_t SENT = 10000; // what gets out before the server breaks off

static std::string contents;
static Failure failure;
static bool has_size;             // answers SIZE and REST
static std::atomic<bool> has_rest;
static std::atomic<int> failures; // how many more downloads to break off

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

static void send_all(int fd, const std::string &data)
{
    for (size_t sent = 0; sent < data.size();)
    {
        ssize_t n = send(fd, data.data() + sent, data.size() - sent, MSG_NOSIGNAL);
        if (n <= 0)
            return;
        sent += n;
    }
}

static void serve_login(int control, int data_listener, unsigned short data_port)
{
    send_all(control, "220 ready\r\n");
    size_t offset = 0;
    std::string line;
    for (char c; recv(control, &c, 1, 0) == 1;)
    {
        line += c;
        if (c != '\n')
            continue;
        std::string command = line.substr(0, 4);
        std::string argument = line.size() > 5 ? line.substr(5) : "";
        line.clear();

        if (command == "USER")
            send_all(control, "331 password\r\n");
        else if (command == "PASS")
            send_all(control, "230 logged in\r\n");
        else if (command == "TYPE")
            send_all(control, "200 ok\r\n");
        else if (command == "EPSV")
            send_all(control, "229 ok (|||" + std::to_string(data_port) + "|)\r\n");
        else if (command == "SIZE" && has_size)
            send_all(control, "213 " + std::to_string(contents.size()) + "\r\n");
        else if (command == "REST" && has_rest)
        {
            offset = std::stoul(argument);
            send_all(control, "350 ok\r\n");
        }
        else if (command == "REST" && failure == HANG_UP_FOR_GOOD)
        {
            close(accept(data_listener, nullptr, nullptr)); // opened for the RETR that won't come
            send_all(control, "502 not implemented\r\n");
        }
        else if (command == "RETR")
        {
            bool fail = failures > 0;
            send_all(control, "150 sending\r\n");
            int data = accept(data_listener, nullptr, nullptr);
            send_all(data, contents.substr(offset, fail ? SENT : std::string::npos));
            while (fail && failure == STALL && recv(control, &c, 1, 0) == 1)
                ;
            close(data);
            offset = 0;
            if (fail)
                failures--;
            if (fail && failure == HANG_UP_FOR_GOOD)
                has_rest = false;
            if (fail && failure != REPLY_426)
                return;
            send_all(control, fail ? "426 aborted\r\n" : "226 done\r\n");
        }
        else
            send_all(control, "502 not implemented\r\n");
    }
}

static void serve(int control_listener, int data_listener, unsigned short data_port)
{
    for (int control; (control = accept(control_listener, nullptr, nullptr)) >= 0;)
    {
        serve_login(control, data_listener, data_port);
        close(control);
    }
}

// What a caller gets that reads the file until a read returns nothing.
static std::string download(FileSystemFTP &fs)
{
    FileHandler *fh = fs.filehandler_open("/file.prg", "r");
    if (fh == nullptr)
        return "not opened";
    std::string got;
    char buf[512];
    for (size_t n; (n = fh->read(buf, 1, sizeof(buf))) > 0;)
        got.append(buf, n);
    fh->close(true);
    return got;
}

// The first download is broken off `times` times, the second one is not.
static void run(Failure how, bool size, int times, std::string &first, std::string &second)
{
    contents.clear();
    for (size_t i = 0; i < FILE_SIZE; i++)
        contents += (char)(i * 7 + i / 251);
    failure = how;
    has_size = size;
    has_rest = size;
    failures = times;

    unsigned short control_port, data_port;
    int control_listener = listen_on_loopback(control_port);
    int data_listener = listen_on_loopback(data_port);
    std::thread server(serve, control_listener, data_listener, data_port);

    alarm(20); // ends a run that waits forever
    {
        FileSystemFTP fs;
        if (fs.start(("ftp://127.0.0.1:" + std::to_string(control_port) + "/").c_str()))
        {
            first = download(fs);
            failures = 0;
            second = download(fs);
        }
    }
    alarm(0);

    shutdown(control_listener, SHUT_RDWR);
    server.join();
    close(control_listener);
    close(data_listener);
}

void setUp() {}
void tearDown() {}

// Without a size the file is cached whole before it is opened, so a part of it
// must not pass for the file.
static void check_without_size(Failure how)
{
    std::string first, second;
    run(how, false, 1, first, second);
    TEST_ASSERT_EQUAL_STRING("not opened", first.c_str());
    TEST_ASSERT_TRUE(second != "not opened");
}

void test_426_without_size() { check_without_size(REPLY_426); }
void test_hang_up_without_size() { check_without_size(HANG_UP); }
void test_stall_without_size() { check_without_size(STALL); }

// With a size the file is streamed, and the rest is asked for.
static void check_resumes(Failure how, int times)
{
    std::string first, second;
    run(how, true, times, first, second);
    TEST_ASSERT_EQUAL(FILE_SIZE, first.size());
    TEST_ASSERT_TRUE(first == contents);
    TEST_ASSERT_TRUE(second == contents);
}

void test_426_with_size_resumes() { check_resumes(REPLY_426, 1); }
void test_hang_up_with_size_resumes() { check_resumes(HANG_UP, 1); }
void test_stall_with_size_resumes() { check_resumes(STALL, 1); }
void test_repeated_hang_ups_with_size_resume() { check_resumes(HANG_UP, 2); }

void test_hang_up_without_resume_ends()
{
    std::string first, second;
    run(HANG_UP_FOR_GOOD, true, 1, first, second);
    TEST_ASSERT_EQUAL(SENT, first.size());
    TEST_ASSERT_TRUE(first == contents.substr(0, SENT));
    TEST_ASSERT_TRUE(second == contents);
}

// The server ends the login where a reply is due.
void test_no_wait_for_a_server_that_hung_up()
{
    unsigned short port;
    int listener = listen_on_loopback(port);
    std::thread server([listener] {
        int control = accept(listener, nullptr, nullptr);
        send_all(control, "220 ready\r\n");
        char buf[64];
        recv(control, buf, sizeof(buf), 0); // USER
        close(control);
    });

    auto start = std::chrono::steady_clock::now();
    fnFTP ftp;
    bool failed = ftp.login("user", "password", "127.0.0.1", port);
    auto took = std::chrono::steady_clock::now() - start;
    server.join();
    close(listener);

    TEST_ASSERT_TRUE(failed);
    TEST_ASSERT_TRUE(took < std::chrono::seconds(2)); // FTP_TIMEOUT is 3
}

// A drive reads through FTPMStream, which must tell a broken off file from a
// complete one.
void test_stream_reports_a_broken_off_download()
{
    contents.assign(FILE_SIZE, 'x');
    failure = HANG_UP_FOR_GOOD;
    has_size = true;
    has_rest = true;

    unsigned short control_port, data_port;
    int control_listener = listen_on_loopback(control_port);
    int data_listener = listen_on_loopback(data_port);
    std::thread server(serve, control_listener, data_listener, data_port);

    size_t got[2] = {};
    size_t error[2] = {};
    alarm(20);
    for (int i = 0; i < 2; i++)
    {
        failures = i == 0 ? 1 : 0;
        std::string url = "ftp://127.0.0.1:" + std::to_string(control_port) + "/file.prg";
        FTPMStream stream(url);
        if (!stream.open(std::ios_base::in))
            continue;
        uint8_t buf[512];
        for (uint32_t n; (n = stream.read(buf, sizeof(buf))) > 0;)
            got[i] += n;
        error[i] = stream.error();
    }
    SessionBroker::clear();
    alarm(0);

    shutdown(control_listener, SHUT_RDWR);
    server.join();
    close(control_listener);
    close(data_listener);

    TEST_ASSERT_EQUAL(SENT, got[0]);
    TEST_ASSERT_EQUAL(EIO, error[0]);
    TEST_ASSERT_EQUAL(FILE_SIZE, got[1]);
    TEST_ASSERT_EQUAL(0, error[1]);
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_426_without_size);
    RUN_TEST(test_hang_up_without_size);
    RUN_TEST(test_stall_without_size);
    RUN_TEST(test_426_with_size_resumes);
    RUN_TEST(test_hang_up_with_size_resumes);
    RUN_TEST(test_stall_with_size_resumes);
    RUN_TEST(test_repeated_hang_ups_with_size_resume);
    RUN_TEST(test_hang_up_without_resume_ends);
    RUN_TEST(test_no_wait_for_a_server_that_hung_up);
    RUN_TEST(test_stream_reports_a_broken_off_download);
    return UNITY_END();
}
