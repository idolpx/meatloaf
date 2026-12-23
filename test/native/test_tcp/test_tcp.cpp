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

// Native loopback socket tests for tcp:// (MeatSocket, TCPMSession, TCPMStream,
// TCPMFile, TCPMFileSystem) and the iecChannelHandlerFile non-blocking read/write
// contract.

#include <unity.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <chrono>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "network/tcp.h"

namespace {

// Ephemeral 127.0.0.1 TCP listener for real kernel socket testing.
class LoopbackServer {
public:
    LoopbackServer() {
        listen_fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
        TEST_ASSERT_TRUE(listen_fd_ >= 0);

        int opt = 1;
        setsockopt(listen_fd_, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

        struct sockaddr_in addr = {};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = 0; // ephemeral port
        TEST_ASSERT_EQUAL(0, ::bind(listen_fd_, (struct sockaddr *)&addr, sizeof(addr)));
        TEST_ASSERT_EQUAL(0, ::listen(listen_fd_, 8));

        socklen_t len = sizeof(addr);
        TEST_ASSERT_EQUAL(0, ::getsockname(listen_fd_, (struct sockaddr *)&addr, &len));
        port_ = ntohs(addr.sin_port);
    }

    ~LoopbackServer() {
        if (listen_fd_ >= 0) ::close(listen_fd_);
    }

    uint16_t port() const { return port_; }
    std::string url() const { return "tcp://127.0.0.1:" + std::to_string(port_); }

    int acceptClient() {
        struct sockaddr_in peer = {};
        socklen_t len = sizeof(peer);
        int fd = ::accept(listen_fd_, (struct sockaddr *)&peer, &len);
        TEST_ASSERT_TRUE(fd >= 0);
        return fd;
    }

private:
    int listen_fd_ = -1;
    uint16_t port_ = 0;
};

// Returns a port that is currently closed (not listening) on 127.0.0.1.
uint16_t unusedLoopbackPort() {
    int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    ::bind(fd, (struct sockaddr *)&addr, sizeof(addr));
    socklen_t len = sizeof(addr);
    ::getsockname(fd, (struct sockaddr *)&addr, &len);
    uint16_t p = ntohs(addr.sin_port);
    ::close(fd);
    return p;
}

// Wait up to timeout_ms until stream.read() returns something other than _MEAT_NO_DATA_AVAIL.
uint32_t pollRead(MStream &s, uint8_t *buf, uint32_t size, int timeout_ms = 500) {
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    for (;;) {
        uint32_t n = s.read(buf, size);
        if (n != _MEAT_NO_DATA_AVAIL) return n;
        if (std::chrono::steady_clock::now() >= deadline) return _MEAT_NO_DATA_AVAIL;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

void sendAll(int fd, const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *)data;
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = ::send(fd, p + sent, len - sent, 0);
        TEST_ASSERT_TRUE(n > 0);
        sent += (size_t)n;
    }
}

void recvExact(int fd, void *buf, size_t len) {
    uint8_t *p = (uint8_t *)buf;
    size_t got = 0;
    while (got < len) {
        ssize_t n = ::recv(fd, p + got, len - got, 0);
        TEST_ASSERT_TRUE(n > 0);
        got += (size_t)n;
    }
}

void forceResetClose(int fd) {
    struct linger lg = {1, 0};
    setsockopt(fd, SOL_SOCKET, SO_LINGER, &lg, sizeof(lg));
    ::close(fd);
}

// Mirrors iecChannelHandlerFile::readBufferData() + iecChannelHandler::read()
// and iecChannelHandlerFile::write() from lib/device/iec/drive.cpp so we verify
// the exact channel state machine against a real TCPMStream.
struct SimulatedChannel {
    static constexpr size_t BUF_SIZE = 512;
    std::shared_ptr<MStream> stream;
    uint8_t data[BUF_SIZE] = {};
    size_t len = 0;
    size_t ptr = 0;
    bool eos = false;
    bool wouldBlock = false;
    uint32_t byteCount = 0;
    uint8_t statusCode = 0; // 0 = ST_OK, 25 = ST_WRITE_VERIFY, 74 = ST_DRIVE_NOT_READY

    uint8_t readBufferData() {
        len = 0;
        wouldBlock = false;
        do {
            uint32_t got = stream->read(data + len, (uint32_t)(BUF_SIZE - len));
            if (got == _MEAT_NO_DATA_AVAIL) {
                if (len == 0) wouldBlock = true;
                break;
            }
            if (got == 0) {
                break;
            }
            if (got > BUF_SIZE - len) {
                eos = true;
                return 74;
            }
            len += got;
            if (stream->error()) {
                return 74;
            }
        } while (len < BUF_SIZE && !stream->eos());

        byteCount += (uint32_t)len;
        if (len == 0 && stream->error()) {
            eos = true;
            return 74;
        }
        if (len == 0 && !wouldBlock) {
            eos = true;
        }
        return 0;
    }

    uint8_t read(uint8_t *out, uint8_t n) {
        if (ptr >= len) {
            if (eos) return 0;
            ptr = 0;
            len = 0;
            wouldBlock = false;
            uint8_t st = readBufferData();
            if (st != 0) {
                statusCode = st;
                return 0;
            }
            if (len == 0) {
                if (!wouldBlock) eos = true;
                return 0;
            }
        }
        size_t avail = len - ptr;
        uint8_t take = (uint8_t)(n < avail ? n : avail);
        memcpy(out, data + ptr, take);
        ptr += take;
        return take;
    }

    uint8_t write(const uint8_t *buf, uint8_t n) {
        size_t written = stream->write(buf, n);
        if (written > n) written = 0;
        byteCount += (uint32_t)written;
        if (written < n || stream->error()) {
            statusCode = 25;
            return (uint8_t)written;
        }
        if (stream->discardsReadAheadOnWrite()) {
            ptr = 0;
            len = 0;
            eos = false;
        }
        return (uint8_t)written;
    }
};

} // namespace

void setUp() { SessionBroker::clear(); }
void tearDown() { SessionBroker::clear(); }

static void test_tcp_file_metadata() {
    TCPMFileSystem fs;
    TEST_ASSERT_TRUE(fs.handles("tcp:"));
    TEST_ASSERT_TRUE(fs.handles("TCP://127.0.0.1:1234"));
    TEST_ASSERT_FALSE(fs.handles("http://127.0.0.1:1234"));

    std::unique_ptr<MFile> f(fs.getFile("tcp://127.0.0.1:1234"));
    TEST_ASSERT_NOT_NULL(f.get());
    TEST_ASSERT_FALSE(f->isDirectory());
    TEST_ASSERT_TRUE(f->exists());
    TEST_ASSERT_EQUAL(MFILE_OTHER, f->type);
    TEST_ASSERT_FALSE(f->rewindDirectory());
    TEST_ASSERT_NULL(f->getNextFileInDir());
}

static void test_tcp_read_nothing_waiting_returns_sentinel_not_eof() {
    LoopbackServer srv;
    TCPMStream s(srv.url());
    TEST_ASSERT_TRUE(s.open(std::ios_base::in | std::ios_base::out));
    int peer = srv.acceptClient();

    uint8_t buf[64];
    TEST_ASSERT_EQUAL_UINT32(_MEAT_NO_DATA_AVAIL, s.read(buf, sizeof(buf)));
    TEST_ASSERT_FALSE(s.eos());
    TEST_ASSERT_EQUAL(0, (int)s.error());
    TEST_ASSERT_TRUE(s.isOpen());
    TEST_ASSERT_EQUAL(0, (int)s.position());

    const char *msg = "hello";
    sendAll(peer, msg, 5);
    uint32_t got = pollRead(s, buf, sizeof(buf));
    TEST_ASSERT_EQUAL_UINT32(5, got);
    TEST_ASSERT_EQUAL_MEMORY(msg, buf, 5);
    TEST_ASSERT_EQUAL_UINT32(5, s.position());

    // Idle again -> sentinel, still open
    TEST_ASSERT_EQUAL_UINT32(_MEAT_NO_DATA_AVAIL, s.read(buf, sizeof(buf)));
    TEST_ASSERT_FALSE(s.eos());
    TEST_ASSERT_TRUE(s.isOpen());

    ::close(peer);
    s.close();
}

static void test_tcp_channel_fill_handles_no_data_avail_and_short_bursts() {
    LoopbackServer srv;
    auto s = std::make_shared<TCPMStream>(srv.url());
    TEST_ASSERT_TRUE(s->open(std::ios_base::in | std::ios_base::out));
    int peer = srv.acceptClient();

    SimulatedChannel ch;
    ch.stream = s;

    // 1. Nothing waiting -> 0 bytes, no EOS latch, byteCount stays 0 (not 4294967294!)
    uint8_t out[128];
    TEST_ASSERT_EQUAL_UINT8(0, ch.read(out, 2));
    TEST_ASSERT_FALSE(ch.eos);
    TEST_ASSERT_EQUAL_UINT32(0, ch.byteCount);
    TEST_ASSERT_EQUAL_UINT8(0, ch.statusCode);

    // 2. Single-byte ACK -> delivered immediately without waiting for 512B
    uint8_t ack = 0x06;
    sendAll(peer, &ack, 1);
    uint8_t got = 0;
    for (int i = 0; i < 50 && got == 0; ++i) {
        got = ch.read(out, 2);
        if (got == 0) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    TEST_ASSERT_EQUAL_UINT8(1, got);
    TEST_ASSERT_EQUAL_UINT8(0x06, out[0]);
    TEST_ASSERT_FALSE(ch.eos);
    TEST_ASSERT_EQUAL_UINT32(1, ch.byteCount);

    // 3. Another empty poll while peer "compiles" -> still open, no EOS
    TEST_ASSERT_EQUAL_UINT8(0, ch.read(out, 2));
    TEST_ASSERT_FALSE(ch.eos);
    TEST_ASSERT_EQUAL_UINT8(0, ch.statusCode);

    // 4. Binary payload with NUL, CR, 0xFF arrives cleanly
    uint8_t payload[100];
    for (int i = 0; i < 100; ++i) payload[i] = (uint8_t)(i * 3);
    payload[0] = 0x00;
    payload[1] = 0x0D;
    payload[2] = 0xFF;
    sendAll(peer, payload, sizeof(payload));

    std::vector<uint8_t> received;
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
    while (received.size() < sizeof(payload) && std::chrono::steady_clock::now() < deadline) {
        uint8_t n = ch.read(out, 64);
        if (n > 0) received.insert(received.end(), out, out + n);
        else std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    TEST_ASSERT_EQUAL(sizeof(payload), received.size());
    TEST_ASSERT_EQUAL_MEMORY(payload, received.data(), sizeof(payload));
    TEST_ASSERT_EQUAL_UINT32(101, ch.byteCount);
    TEST_ASSERT_EQUAL_UINT8(0, ch.statusCode);

    ::close(peer);
    s->close();
}

static void test_tcp_independent_connections_same_host_port() {
    LoopbackServer srv;
    TCPMStream s1(srv.url());
    TCPMStream s2(srv.url());

    TEST_ASSERT_TRUE(s1.open(std::ios_base::in | std::ios_base::out));
    int peer1 = srv.acceptClient();
    TEST_ASSERT_TRUE(s2.open(std::ios_base::in | std::ios_base::out));
    int peer2 = srv.acceptClient();

    TEST_ASSERT_TRUE(s1.sessionKey() != s2.sessionKey());
    TEST_ASSERT_EQUAL(2, (int)SessionBroker::count());

    // Closing channel 1 must NOT close channel 2
    s1.close();
    ::close(peer1);
    TEST_ASSERT_EQUAL(1, (int)SessionBroker::count());
    TEST_ASSERT_TRUE(s2.isOpen());

    const char *req = "ping";
    TEST_ASSERT_EQUAL_UINT32(4, s2.write((const uint8_t *)req, 4));
    char got_req[4] = {};
    recvExact(peer2, got_req, 4);
    TEST_ASSERT_EQUAL_MEMORY(req, got_req, 4);

    const char *rep = "pong";
    sendAll(peer2, rep, 4);
    uint8_t got_rep[4] = {};
    TEST_ASSERT_EQUAL_UINT32(4, pollRead(s2, got_rep, 4));
    TEST_ASSERT_EQUAL_MEMORY(rep, got_rep, 4);

    ::close(peer2);
    s2.close();
    TEST_ASSERT_EQUAL(0, (int)SessionBroker::count());
}

static void test_tcp_clean_fin_latches_eof_without_error() {
    LoopbackServer srv;
    auto s = std::make_shared<TCPMStream>(srv.url());
    TEST_ASSERT_TRUE(s->open(std::ios_base::in | std::ios_base::out));
    int peer = srv.acceptClient();

    sendAll(peer, "done", 4);
    ::close(peer); // orderly TCP FIN

    SimulatedChannel ch;
    ch.stream = s;

    uint8_t out[16] = {};
    std::string collected;
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
    while (!ch.eos && std::chrono::steady_clock::now() < deadline) {
        uint8_t n = ch.read(out, sizeof(out));
        if (n > 0) collected.append((const char *)out, n);
        else if (!ch.eos) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }

    TEST_ASSERT_EQUAL_STRING("done", collected.c_str());
    TEST_ASSERT_TRUE(ch.eos);
    TEST_ASSERT_EQUAL_UINT8(0, ch.statusCode); // clean FIN stays 00,OK
    TEST_ASSERT_TRUE(s->eos());
    TEST_ASSERT_EQUAL(0, (int)s->error());
    TEST_ASSERT_FALSE(s->isOpen());

    // Subsequent read does not redial
    TEST_ASSERT_EQUAL_UINT32(0, s->read(out, sizeof(out)));
    TEST_ASSERT_FALSE(s->isOpen());
    s->close();
}

static void test_tcp_rst_sets_error_and_latches_eof() {
    LoopbackServer srv;
    auto s = std::make_shared<TCPMStream>(srv.url());
    TEST_ASSERT_TRUE(s->open(std::ios_base::in | std::ios_base::out));
    int peer = srv.acceptClient();

    forceResetClose(peer); // TCP RST

    SimulatedChannel ch;
    ch.stream = s;

    uint8_t out[16];
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
    while (!ch.eos && ch.statusCode == 0 && std::chrono::steady_clock::now() < deadline) {
        ch.read(out, sizeof(out));
        if (!ch.eos && ch.statusCode == 0)
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }

    TEST_ASSERT_TRUE(ch.eos);
    TEST_ASSERT_EQUAL_UINT8(74, ch.statusCode); // ST_DRIVE_NOT_READY
    TEST_ASSERT_TRUE(s->error() != 0);
    TEST_ASSERT_FALSE(s->isOpen());
    s->close();
}

static void test_tcp_write_after_peer_gone_fails_with_zero_not_255() {
    // Case A: Peer closes with RST, then client writes
    {
        LoopbackServer srv;
        auto s = std::make_shared<TCPMStream>(srv.url());
        TEST_ASSERT_TRUE(s->open(std::ios_base::in | std::ios_base::out));
        int peer = srv.acceptClient();

        forceResetClose(peer);
        std::this_thread::sleep_for(std::chrono::milliseconds(20));

        SimulatedChannel ch;
        ch.stream = s;

        const uint8_t msg[4] = {'T', 'E', 'S', 'T'};
        // On Linux loopback, the first write after peer close may or may not
        // see ECONNRESET immediately; at most two writes always surface it.
        uint8_t w = ch.write(msg, sizeof(msg));
        if (w == sizeof(msg)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            w = ch.write(msg, sizeof(msg));
        }
        TEST_ASSERT_EQUAL_UINT8(0, w); // MUST be 0, never 255!
        TEST_ASSERT_EQUAL_UINT8(25, ch.statusCode); // ST_WRITE_VERIFY
        TEST_ASSERT_TRUE(s->error() != 0);
        TEST_ASSERT_FALSE(s->isOpen());
        s->close();
    }

    // Case B: Peer closes with FIN and reader observes EOF, then client writes
    {
        LoopbackServer srv;
        auto s = std::make_shared<TCPMStream>(srv.url());
        TEST_ASSERT_TRUE(s->open(std::ios_base::in | std::ios_base::out));
        int peer = srv.acceptClient();

        ::close(peer);
        uint8_t tmp[8];
        TEST_ASSERT_EQUAL_UINT32(0, pollRead(*s, tmp, sizeof(tmp)));
        TEST_ASSERT_TRUE(s->eos());

        SimulatedChannel ch;
        ch.stream = s;
        const uint8_t msg[4] = {'A', 'B', 'C', 'D'};
        uint8_t w = ch.write(msg, sizeof(msg));
        TEST_ASSERT_EQUAL_UINT8(0, w);
        TEST_ASSERT_EQUAL_UINT32(0, ch.byteCount);
        TEST_ASSERT_EQUAL_UINT8(25, ch.statusCode);
        TEST_ASSERT_TRUE(s->error() != 0);
        s->close();
    }
}

static void test_tcp_write_preserves_buffered_read_ahead() {
    LoopbackServer srv;
    auto s = std::make_shared<TCPMStream>(srv.url());
    TEST_ASSERT_TRUE(s->open(std::ios_base::in | std::ios_base::out));
    int peer = srv.acceptClient();

    TEST_ASSERT_FALSE(s->discardsReadAheadOnWrite());

    SimulatedChannel ch;
    ch.stream = s;

    // Server sends 2 bytes; client reads only 1 byte (leaving 2nd buffered)
    sendAll(peer, "OK", 2);
    uint8_t b = 0;
    for (int i = 0; i < 50; ++i) {
        if (ch.read(&b, 1) == 1) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    TEST_ASSERT_EQUAL_UINT8('O', b);

    // Client writes before reading the 2nd byte: buffered 'K' must survive!
    const uint8_t req[2] = {'G', 'O'};
    TEST_ASSERT_EQUAL_UINT8(2, ch.write(req, 2));

    uint8_t b2 = 0;
    TEST_ASSERT_EQUAL_UINT8(1, ch.read(&b2, 1));
    TEST_ASSERT_EQUAL_UINT8('K', b2);

    ::close(peer);
    s->close();
}

static void test_tcp_file_get_source_stream_vs_create_stream() {
    LoopbackServer srv;
    TCPMFile f(srv.url());

    // createStream() returns an unopened stream (for modem S7 / telnet)
    auto lazy = f.createStream(std::ios_base::in | std::ios_base::out);
    TEST_ASSERT_NOT_NULL(lazy.get());
    TEST_ASSERT_FALSE(lazy->isOpen());

    // getSourceStream() connects eagerly (for iecDrive::open())
    auto opened = f.getSourceStream(std::ios_base::in | std::ios_base::out);
    TEST_ASSERT_NOT_NULL(opened.get());
    TEST_ASSERT_TRUE(opened->isOpen());
    TEST_ASSERT_EQUAL(std::ios_base::in | std::ios_base::out, opened->mode);
    int peer = srv.acceptClient();
    ::close(peer);
    opened->close();

    // getSourceStream() on a refused port returns nullptr
    TCPMFile refused("tcp://127.0.0.1:" + std::to_string(unusedLoopbackPort()));
    TEST_ASSERT_NULL(refused.getSourceStream(std::ios_base::in | std::ios_base::out).get());
}

// A client socket dialling 127.0.0.1:port; -1 if the connect is refused.
static int dialLoopback(uint16_t port) {
    int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    TEST_ASSERT_TRUE(fd >= 0);
    struct sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(port);
    if (::connect(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        ::close(fd);
        return -1;
    }
    return fd;
}

static std::string listenUrl(uint16_t port) {
    return "tcp://:" + std::to_string(port);
}

// tcp://:port listens; the first client is accepted on a read, and data then
// flows both ways. Bytes written before anyone connected are discarded.
static void test_tcp_listen_accepts_a_client_and_exchanges_data() {
    uint16_t port = unusedLoopbackPort();
    TCPMStream s(listenUrl(port));
    TEST_ASSERT_TRUE(s.open(std::ios_base::in | std::ios_base::out));
    TEST_ASSERT_TRUE(s.isOpen());
    TEST_ASSERT_FALSE(s.eos());

    uint8_t buf[64];
    TEST_ASSERT_EQUAL_UINT32(_MEAT_NO_DATA_AVAIL, s.read(buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_UINT32(5, s.write((const uint8_t *)"early", 5)); // discarded
    TEST_ASSERT_TRUE(s.isOpen());

    int peer = dialLoopback(port);
    TEST_ASSERT_TRUE(peer >= 0);

    sendAll(peer, "hi", 2);
    uint32_t got = pollRead(s, buf, sizeof(buf));
    TEST_ASSERT_EQUAL_UINT32(2, got);
    TEST_ASSERT_EQUAL_MEMORY("hi", buf, 2);

    TEST_ASSERT_EQUAL_UINT32(4, s.write((const uint8_t *)"back", 4));
    char reply[4];
    recvExact(peer, reply, 4); // "early" never went out, so "back" comes first
    TEST_ASSERT_EQUAL_MEMORY("back", reply, 4);

    ::close(peer);
    s.close();
}

// One client per open: once the first is accepted the listener is closed,
// so a second dial is refused.
static void test_tcp_listen_serves_one_client() {
    uint16_t port = unusedLoopbackPort();
    TCPMStream s(listenUrl(port));
    TEST_ASSERT_TRUE(s.open(std::ios_base::in | std::ios_base::out));

    int first = dialLoopback(port);
    TEST_ASSERT_TRUE(first >= 0);
    sendAll(first, "1", 1);
    uint8_t buf[8];
    TEST_ASSERT_EQUAL_UINT32(1, pollRead(s, buf, sizeof(buf)));

    TEST_ASSERT_EQUAL(-1, dialLoopback(port));

    ::close(first);
    s.close();
}

// The client hanging up ends the channel cleanly (00, OK), as a dialled
// connection does, and it does not go back to listening.
static void test_tcp_listen_client_hangup_ends_channel() {
    uint16_t port = unusedLoopbackPort();
    auto s = std::make_shared<TCPMStream>(listenUrl(port));
    TEST_ASSERT_TRUE(s->open(std::ios_base::in | std::ios_base::out));

    SimulatedChannel ch;
    ch.stream = s;
    uint8_t out[16] = {};
    TEST_ASSERT_EQUAL_UINT8(0, ch.read(out, sizeof(out))); // waiting: no data, not EOS
    TEST_ASSERT_FALSE(ch.eos);

    int peer = dialLoopback(port);
    TEST_ASSERT_TRUE(peer >= 0);
    sendAll(peer, "bye", 3);
    ::close(peer);

    std::string collected;
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
    while (!ch.eos && std::chrono::steady_clock::now() < deadline) {
        uint8_t n = ch.read(out, sizeof(out));
        if (n > 0) collected.append((const char *)out, n);
        else if (!ch.eos) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }

    TEST_ASSERT_EQUAL_STRING("bye", collected.c_str());
    TEST_ASSERT_TRUE(ch.eos);
    TEST_ASSERT_EQUAL_UINT8(0, ch.statusCode);
    TEST_ASSERT_FALSE(s->isOpen());
    TEST_ASSERT_EQUAL(-1, dialLoopback(port)); // not listening any more
    s->close();
}

// Closing a stream that is still listening releases the port.
static void test_tcp_listen_close_releases_the_port() {
    uint16_t port = unusedLoopbackPort();
    {
        TCPMStream s(listenUrl(port));
        TEST_ASSERT_TRUE(s.open(std::ios_base::in | std::ios_base::out));
        s.close();
    }
    TEST_ASSERT_EQUAL(-1, dialLoopback(port));

    TCPMStream again(listenUrl(port));
    TEST_ASSERT_TRUE(again.open(std::ios_base::in | std::ios_base::out));
    again.close();
}

// The drive's path: getSourceStream() hands back an open, listening stream.
static void test_tcp_listen_through_get_source_stream() {
    uint16_t port = unusedLoopbackPort();
    TCPMFile f(listenUrl(port));
    // The parser must keep the "//" with no host, or the port is lost.
    TEST_ASSERT_EQUAL_STRING((listenUrl(port) + "/").c_str(), f.url.c_str());
    TEST_ASSERT_EQUAL_UINT16(port, f.getPort());
    auto s = f.getSourceStream(std::ios_base::in | std::ios_base::out);
    TEST_ASSERT_NOT_NULL(s.get());
    TEST_ASSERT_TRUE(s->isOpen());
    int peer = dialLoopback(port);
    TEST_ASSERT_TRUE(peer >= 0);
    ::close(peer);
    s->close();
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_tcp_file_metadata);
    RUN_TEST(test_tcp_read_nothing_waiting_returns_sentinel_not_eof);
    RUN_TEST(test_tcp_channel_fill_handles_no_data_avail_and_short_bursts);
    RUN_TEST(test_tcp_independent_connections_same_host_port);
    RUN_TEST(test_tcp_clean_fin_latches_eof_without_error);
    RUN_TEST(test_tcp_rst_sets_error_and_latches_eof);
    RUN_TEST(test_tcp_write_after_peer_gone_fails_with_zero_not_255);
    RUN_TEST(test_tcp_write_preserves_buffered_read_ahead);
    RUN_TEST(test_tcp_file_get_source_stream_vs_create_stream);
    RUN_TEST(test_tcp_listen_accepts_a_client_and_exchanges_data);
    RUN_TEST(test_tcp_listen_serves_one_client);
    RUN_TEST(test_tcp_listen_client_hangup_ends_channel);
    RUN_TEST(test_tcp_listen_close_releases_the_port);
    RUN_TEST(test_tcp_listen_through_get_source_stream);
    return UNITY_END();
}
