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

// How the TNFS client waits for a reply.
//
// The receive loop used to poll the socket until the reply came or the
// transaction timed out. It now waits on the socket. The server here is a
// thread on the loopback interface that answers TNFS MOUNT after a set delay;
// the client and the socket classes are the real ones. recv() and recvfrom()
// are wrapped to count how often the client looks at a socket.

#include <unity.h>

#include <atomic>
#include <chrono>
#include <thread>

#include <arpa/inet.h>
#include <dlfcn.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include "bus.h"
#include "fnSystem.h"
#include "tnfslib.h"

MlStubSystem fnSystem;
MlStubBus SYSTEM_BUS;

// The client logs through this in a debug build
void util_debug_printf(const char *, ...) {}

static thread_local bool is_server = false;
static std::atomic<int> looks;

extern "C" ssize_t recv(int fd, void *buf, size_t len, int flags)
{
    static auto real = (ssize_t(*)(int, void *, size_t, int))dlsym(RTLD_NEXT, "recv");
    if (!is_server)
        looks++;
    return real(fd, buf, len, flags);
}

extern "C" ssize_t recvfrom(int fd, void *buf, size_t len, int flags, struct sockaddr *addr, socklen_t *alen)
{
    static auto real = (ssize_t(*)(int, void *, size_t, int, struct sockaddr *, socklen_t *))dlsym(RTLD_NEXT, "recvfrom");
    if (!is_server)
        looks++;
    return real(fd, buf, len, flags, addr, alen);
}

// Answers MOUNT on one loopback port, over TCP and UDP.
class Server
{
public:
    int delay_ms = 0;
    bool answer_tcp = true;
    bool answer_udp = true;
    bool stale_first = false;     // send a reply with an old sequence number first
    bool close_first_tcp = false; // hang up on the first TCP connection
    uint16_t port = 0;

    Server()
    {
        struct sockaddr_in addr = {};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        socklen_t len = sizeof(addr);
        udp = socket(AF_INET, SOCK_DGRAM, 0);
        TEST_ASSERT_EQUAL(0, bind(udp, (struct sockaddr *)&addr, len));
        getsockname(udp, (struct sockaddr *)&addr, &len);
        port = ntohs(addr.sin_port);
        tcp = socket(AF_INET, SOCK_STREAM, 0);
        int on = 1;
        setsockopt(tcp, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
        TEST_ASSERT_EQUAL(0, bind(tcp, (struct sockaddr *)&addr, len));
        TEST_ASSERT_EQUAL(0, listen(tcp, 4));
    }

    void start() { worker = std::thread([this] { run(); }); }

    ~Server()
    {
        stop = true;
        if (worker.joinable())
            worker.join();
        if (conn >= 0)
            close(conn);
        close(tcp);
        close(udp);
    }

private:
    int udp, tcp, conn = -1;
    std::atomic<bool> stop{false};
    std::thread worker;

    void reply(int fd, uint8_t *req, struct sockaddr_in *to)
    {
        // Header (session, sequence, command), result, version 1.2, retry 10 ms
        uint8_t res[] = {0x34, 0x12, req[2], req[3], TNFS_RESULT_SUCCESS, 0x02, 0x01, 10, 0};
        std::this_thread::sleep_for(std::chrono::milliseconds(delay_ms));
        if (stale_first)
        {
            res[2] = req[2] - 1;
            sendto(fd, res, sizeof(res), MSG_NOSIGNAL, (struct sockaddr *)to, to ? sizeof(*to) : 0);
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            res[2] = req[2];
        }
        sendto(fd, res, sizeof(res), MSG_NOSIGNAL, (struct sockaddr *)to, to ? sizeof(*to) : 0);
    }

    void run()
    {
        is_server = true;
        uint8_t req[600];
        while (!stop)
        {
            struct pollfd fds[3] = {{udp, POLLIN, 0}, {tcp, POLLIN, 0}, {conn, POLLIN, 0}};
            if (poll(fds, 3, 10) <= 0)
                continue;
            if (fds[0].revents)
            {
                struct sockaddr_in from;
                socklen_t len = sizeof(from);
                if (recvfrom(udp, req, sizeof(req), 0, (struct sockaddr *)&from, &len) > 0 && answer_udp)
                    reply(udp, req, &from);
            }
            if (fds[1].revents)
            {
                if (conn >= 0)
                    close(conn);
                conn = accept(tcp, nullptr, nullptr);
            }
            else if (conn >= 0 && fds[2].revents)
            {
                if (recv(conn, req, sizeof(req), 0) <= 0 || close_first_tcp)
                {
                    close_first_tcp = false;
                    close(conn);
                    conn = -1;
                }
                else if (answer_tcp)
                    reply(conn, req, nullptr);
            }
        }
    }
};

static int elapsed_ms;

static int mount(Server &server, tnfsMountInfo &info, uint8_t protocol)
{
    info.port = server.port;
    info.protocol = protocol;
    looks = 0;
    uint64_t start = fnSystem.millis();
    int res = tnfs_mount(&info);
    elapsed_ms = (int)(fnSystem.millis() - start);
    info.session = TNFS_INVALID_SESSION; // nothing to unmount
    return res;
}

void setUp() { SYSTEM_BUS.shutting_down = false; }
void tearDown() {}

static void late_reply(uint8_t protocol)
{
    Server server;
    server.delay_ms = 250;
    server.start();
    tnfsMountInfo info(htonl(INADDR_LOOPBACK));
    TEST_ASSERT_EQUAL(TNFS_RESULT_SUCCESS, mount(server, info, protocol));
    TEST_ASSERT_GREATER_OR_EQUAL(249, elapsed_ms);
    TEST_ASSERT_LESS_THAN(1000, elapsed_ms);
    // One pass at the start and one per 100 ms wait. Polling took over 30.
    TEST_ASSERT_GREATER_THAN(0, looks.load());
    TEST_ASSERT_LESS_OR_EQUAL(14, looks.load());
}

void test_udp_waits_for_a_late_reply() { late_reply(TNFS_PROTOCOL_UDP); }
void test_tcp_waits_for_a_late_reply() { late_reply(TNFS_PROTOCOL_TCP); }

static void stale_reply(uint8_t protocol)
{
    Server server;
    server.stale_first = true;
    server.start();
    tnfsMountInfo info(htonl(INADDR_LOOPBACK));
    info.max_retries = 1;
    TEST_ASSERT_EQUAL(TNFS_RESULT_SUCCESS, mount(server, info, protocol));
}

void test_udp_keeps_waiting_after_a_stale_reply() { stale_reply(TNFS_PROTOCOL_UDP); }
void test_tcp_keeps_waiting_after_a_stale_reply() { stale_reply(TNFS_PROTOCOL_TCP); }

void test_no_reply_times_out_on_time()
{
    Server server;
    server.answer_udp = false;
    server.start();
    tnfsMountInfo info(htonl(INADDR_LOOPBACK));
    info.timeout_ms = 350; // not a multiple of the wait
    info.max_retries = 1;
    info.min_retry_ms = 0;
    TEST_ASSERT_EQUAL(-1, mount(server, info, TNFS_PROTOCOL_UDP));
    TEST_ASSERT_GREATER_OR_EQUAL(349, elapsed_ms);
    TEST_ASSERT_LESS_THAN(700, elapsed_ms);
}

void test_silent_tcp_server_falls_back_to_udp()
{
    Server server;
    server.answer_tcp = false;
    server.start();
    tnfsMountInfo info(htonl(INADDR_LOOPBACK));
    info.timeout_ms = 300;
    TEST_ASSERT_EQUAL(TNFS_RESULT_SUCCESS, mount(server, info, TNFS_PROTOCOL_UNKNOWN));
    TEST_ASSERT_EQUAL(TNFS_PROTOCOL_UDP, info.protocol);
}

void test_closed_tcp_connection_is_opened_again()
{
    Server server;
    server.close_first_tcp = true;
    server.start();
    tnfsMountInfo info(htonl(INADDR_LOOPBACK));
    info.timeout_ms = 300;
    info.min_retry_ms = 10;
    TEST_ASSERT_EQUAL(TNFS_RESULT_SUCCESS, mount(server, info, TNFS_PROTOCOL_TCP));
    // A closed socket is always readable, so waiting on it would spin
    TEST_ASSERT_LESS_THAN(40, looks.load());
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_udp_waits_for_a_late_reply);
    RUN_TEST(test_tcp_waits_for_a_late_reply);
    RUN_TEST(test_udp_keeps_waiting_after_a_stale_reply);
    RUN_TEST(test_tcp_keeps_waiting_after_a_stale_reply);
    RUN_TEST(test_no_reply_times_out_on_time);
    RUN_TEST(test_silent_tcp_server_falls_back_to_udp);
    RUN_TEST(test_closed_tcp_connection_is_opened_again);
    return UNITY_END();
}
