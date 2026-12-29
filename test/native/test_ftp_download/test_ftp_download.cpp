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

// FTP downloads from a server that does not report file sizes. Those are cached
// whole by FileSystemFTP::cache_file(), which used to stop as soon as the server
// had finished, with received data still unread.
//
// The FTP client is the real one, talking to a small server on loopback.
// FileCache is replaced by one that keeps the file in memory.

#include <unity.h>

#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>

#include "fnSystem.h"

#include "../../../lib/FileSystem/fnFileCache.h"
#include "../../../lib/FileSystem/fnFsFTP.h"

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

enum Ending
{
    REPLY_AT_ONCE, // 226 right behind the data
    REPLY_FIRST,   // 150 and 226 together, when all data is out
    REPLY_LATE,    // 226 some time after the data connection closed
};

static std::string contents;
static Ending ending;
static bool knows_passive;  // if not, it connects to the client
static std::string stored;  // what STOR sent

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

static int connect_to(unsigned short port)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(port);
    if (connect(fd, reinterpret_cast<struct sockaddr *>(&addr), sizeof(addr)) == 0)
        return fd;
    close(fd);
    return -1;
}

static void serve(int control_listener, int data_listener, unsigned short data_port)
{
    int control = accept(control_listener, nullptr, nullptr);
    send_all(control, "220 ready\r\n");
    unsigned short client_port = 0;
    auto open_data = [&] {
        return knows_passive ? accept(data_listener, nullptr, nullptr) : connect_to(client_port);
    };
    std::string line;
    for (char c; recv(control, &c, 1, 0) == 1;)
    {
        line += c;
        if (c != '\n')
            continue;
        std::string command = line.substr(0, 4);
        unsigned int high, low;
        if (sscanf(line.c_str(), "PORT 127,0,0,1,%u,%u", &high, &low) == 2)
            client_port = high * 256 + low;
        line.clear();

        if (command == "USER")
            send_all(control, "331 password\r\n");
        else if (command == "PASS")
            send_all(control, "230 logged in\r\n");
        else if (command == "TYPE" || command == "PORT")
            send_all(control, "200 ok\r\n");
        else if (command == "EPSV" && knows_passive)
            send_all(control, "229 ok (|||" + std::to_string(data_port) + "|)\r\n");
        else if (command == "RETR")
        {
            if (ending != REPLY_FIRST)
                send_all(control, "150 sending\r\n");
            int data = open_data();
            send_all(data, contents);
            close(data);
            if (ending == REPLY_FIRST)
                send_all(control, "150 sending\r\n");
            if (ending == REPLY_LATE)
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
            send_all(control, "226 done\r\n");
        }
        else if (command == "STOR")
        {
            send_all(control, "150 receiving\r\n");
            int data = open_data();
            char buf[512];
            for (ssize_t got; (got = recv(data, buf, sizeof(buf), 0)) > 0;)
                stored.append(buf, got);
            close(data);
            send_all(control, "226 done\r\n");
        }
        else // SIZE among them
            send_all(control, "502 not implemented\r\n");
    }
    close(control);
}

// Downloads a file of `size` bytes three times over one login.
static void check_downloads(size_t size, Ending how)
{
    contents.clear();
    for (size_t i = 0; i < size; i++)
        contents += (char)(i * 7 + i / 251);
    ending = how;

    unsigned short control_port, data_port;
    int control_listener = listen_on_loopback(control_port);
    int data_listener = listen_on_loopback(data_port);
    std::thread server(serve, control_listener, data_listener, data_port);

    bool started;
    std::string got[3];
    {
        FileSystemFTP fs;
        started = fs.start(("ftp://127.0.0.1:" + std::to_string(control_port) + "/").c_str());
        for (std::string &file : got)
        {
            FileHandler *fh = started ? fs.filehandler_open("/file.prg", "r") : nullptr;
            if (fh == nullptr)
                continue;
            char buf[512];
            for (size_t n; (n = fh->read(buf, 1, sizeof(buf))) > 0;)
                file.append(buf, n);
            fh->close(true);
        }
    } // hangs up, which ends the server
    server.join();
    close(control_listener);
    close(data_listener);

    TEST_ASSERT_TRUE(started);
    for (const std::string &file : got)
    {
        TEST_ASSERT_EQUAL(size, file.size());
        TEST_ASSERT_TRUE(file == contents);
    }
}

void setUp() { knows_passive = true; }
void tearDown() {}

void test_short_file() { check_downloads(1, REPLY_AT_ONCE); }
void test_file_of_a_few_blocks() { check_downloads(30000, REPLY_AT_ONCE); }
void test_large_file() { check_downloads(1000000, REPLY_AT_ONCE); }
void test_server_finished_before_the_first_read() { check_downloads(30000, REPLY_FIRST); }
void test_reply_after_the_data_connection_closed() { check_downloads(30000, REPLY_LATE); }

// Without EPSV and PASV the client opens the port and the server connects to it.
void test_download_without_passive_mode()
{
    knows_passive = false;
    check_downloads(30000, REPLY_AT_ONCE);
}

void test_upload_without_passive_mode()
{
    knows_passive = false;
    stored.clear();
    unsigned short control_port, data_port;
    int control_listener = listen_on_loopback(control_port);
    int data_listener = listen_on_loopback(data_port);
    std::thread server(serve, control_listener, data_listener, data_port);

    bool started;
    int closed = -1;
    {
        FileSystemFTP fs;
        started = fs.start(("ftp://127.0.0.1:" + std::to_string(control_port) + "/").c_str());
        FileHandler *file = started ? fs.filehandler_open("/file.prg", "w") : nullptr;
        if (file != nullptr)
        {
            file->write("data", 1, 4);
            closed = file->close(true);
        }
    } // hangs up, which ends the server
    server.join();
    close(control_listener);
    close(data_listener);

    TEST_ASSERT_TRUE(started);
    TEST_ASSERT_EQUAL(0, closed);
    TEST_ASSERT_EQUAL_STRING("data", stored.c_str());
}

void test_listener_on_port_0_gets_a_free_port_each_time()
{
    fnTcpServer first, second;
    TEST_ASSERT_EQUAL(1, first.begin(0));
    uint16_t first_port = first.port();
    TEST_ASSERT_NOT_EQUAL(80, first_port); // the constructor's default
    TEST_ASSERT_EQUAL(1, second.begin(0));
    second.stop();

    first.stop();
    TEST_ASSERT_EQUAL(1, second.begin(first_port));
    TEST_ASSERT_EQUAL(1, first.begin(0));
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_short_file);
    RUN_TEST(test_file_of_a_few_blocks);
    RUN_TEST(test_large_file);
    RUN_TEST(test_server_finished_before_the_first_read);
    RUN_TEST(test_reply_after_the_data_connection_closed);
    RUN_TEST(test_download_without_passive_mode);
    RUN_TEST(test_upload_without_passive_mode);
    RUN_TEST(test_listener_on_port_0_gets_a_free_port_each_time);
    return UNITY_END();
}
