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

// The TCP, TLS, TELNET, UDP and SSH protocols of the N: device.
//
// TCP, TELNET and UDP talk to a peer on the loopback interface through the real
// socket classes. send() is wrapped so that a test can make it stop part way.
// libssh is replaced by the small fake below, which counts what it hands out.
// So is esp-tls, whose fake passes the data on without encrypting it.
//
// The TCP, TLS and TELNET cases follow FujiNet's tests/TCPProtocolTests.cpp,
// tests/TLSProtocolTests.cpp and tests/TelnetProtocolTests.cpp (GPL v3).

#include <unity.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <memory>
#include <string>

#include <arpa/inet.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <esp_crt_bundle.h>
#include <esp_tls.h>
#include <fnSystem.h>

#include "../../../lib/network-protocol/SSH.h"
#include "../../../lib/network-protocol/TCP.h"
#include "../../../lib/network-protocol/TLS.h"
#include "../../../lib/network-protocol/Telnet.h"
#include "../../../lib/network-protocol/UDP.h"
#include "../../../lib/network-protocol/status_error_codes.h"

MlStubSystem fnSystem;

static const uint8_t TRANSLATE_NONE = 0;
static const uint8_t TRANSLATE_PETSCII = 4;

// ---------------------------------------------------------------- send()

static long send_limit; // bytes send() still takes, -1 for no limit
static int send_errno;  // what it fails with after that

extern "C" ssize_t send(int fd, const void *buf, size_t len, int flags)
{
    static auto real = (ssize_t(*)(int, const void *, size_t, int))dlsym(RTLD_NEXT, "send");
    if (send_limit < 0)
        return real(fd, buf, len, flags);
    if (send_limit == 0)
    {
        errno = send_errno;
        return -1;
    }
    ssize_t sent = real(fd, buf, std::min(len, (size_t)send_limit), flags);
    send_limit -= sent;
    return sent;
}

// ---------------------------------------------------------------- libssh

struct ssh_session_struct { bool freed; };
struct ssh_channel_struct { bool freed; };
struct ssh_key_struct { int unused; };

static struct
{
    int sessions, channels, keys; // allocated and not freed
    int used_after_free;
    std::string fail; // the call that fails
    std::string sent;
    std::string incoming;
} ssh;

static bool ssh_fails(const char *call) { return ssh.fail == call; }
static void ssh_check(ssh_session s) { if (s == nullptr || s->freed) ssh.used_after_free++; }
static void ssh_check(ssh_channel c) { if (c == nullptr || c->freed) ssh.used_after_free++; }

// Never really freed, so that a use after ssh_free() can be counted.
static ssh_session_struct the_session;
static ssh_channel_struct the_channel;
static ssh_key_struct the_key;
static unsigned char the_hash[2] = {0xAB, 0xCD};

extern "C" {
int ssh_init(void) { return 0; }
ssh_session ssh_new(void) { ssh.sessions++; the_session.freed = false; return &the_session; }
void ssh_free(ssh_session s) { ssh_check(s); s->freed = true; ssh.sessions--; }
void ssh_disconnect(ssh_session s) { ssh_check(s); }
int ssh_options_set(ssh_session s, enum ssh_options_e, const void *) { ssh_check(s); return 0; }
int ssh_connect(ssh_session s) { ssh_check(s); return ssh_fails("connect") ? SSH_ERROR : SSH_OK; }
const char *ssh_get_error(void *s) { ssh_check((ssh_session)s); return "fake"; }
int ssh_get_server_publickey(ssh_session s, ssh_key *key) { ssh_check(s); ssh.keys++; *key = &the_key; return SSH_OK; }
int ssh_get_publickey_hash(const ssh_key, enum ssh_publickey_hash_type, unsigned char **hash, size_t *len)
{
    *hash = the_hash;
    *len = sizeof(the_hash);
    return ssh_fails("hash") ? -1 : 0;
}
void ssh_key_free(ssh_key) { ssh.keys--; }
void ssh_clean_pubkey_hash(unsigned char **hash) { *hash = nullptr; }
int ssh_userauth_none(ssh_session s, const char *) { ssh_check(s); return SSH_AUTH_DENIED; }
int ssh_userauth_list(ssh_session s, const char *) { ssh_check(s); return SSH_AUTH_METHOD_PASSWORD; }
int ssh_userauth_password(ssh_session s, const char *, const char *)
{
    ssh_check(s);
    return ssh_fails("password") ? SSH_AUTH_DENIED : SSH_AUTH_SUCCESS;
}
ssh_channel ssh_channel_new(ssh_session s) { ssh_check(s); ssh.channels++; the_channel.freed = false; return &the_channel; }
void ssh_channel_free(ssh_channel c) { ssh_check(c); c->freed = true; ssh.channels--; }
int ssh_channel_open_session(ssh_channel c) { ssh_check(c); return SSH_OK; }
int ssh_channel_request_pty_size(ssh_channel c, const char *, int, int) { ssh_check(c); return ssh_fails("pty") ? SSH_ERROR : SSH_OK; }
int ssh_channel_request_shell(ssh_channel c) { ssh_check(c); return SSH_OK; }
void ssh_channel_set_blocking(ssh_channel c, int) { ssh_check(c); }
int ssh_channel_send_eof(ssh_channel c) { ssh_check(c); return SSH_OK; }
int ssh_channel_close(ssh_channel c) { ssh_check(c); return SSH_OK; }
int ssh_channel_is_eof(ssh_channel c) { ssh_check(c); return 0; }
int ssh_channel_read(ssh_channel c, void *dest, uint32_t count, int)
{
    ssh_check(c);
    if (ssh_fails("read"))
        return SSH_ERROR;
    size_t len = std::min(ssh.incoming.size(), (size_t)count);
    memcpy(dest, ssh.incoming.data(), len);
    ssh.incoming.erase(0, len);
    return len;
}
int ssh_channel_write(ssh_channel c, const void *data, uint32_t len)
{
    ssh_check(c);
    ssh.sent.append((const char *)data, len);
    return len;
}
}

// ---------------------------------------------------------------- esp-tls

struct esp_tls { int fd; };

static struct
{
    int sessions; // allocated and not freed
    int attempts;
    std::string host;
    bool checks_certificate, sends_name;
    int timeout_ms;
    bool refuse; // the handshake fails
    bool half_a_record; // the rest of it has not arrived
} tls;

esp_err_t esp_crt_bundle_attach(void *) { return ESP_OK; }

esp_tls_t *esp_tls_init()
{
    tls.sessions++;
    return new esp_tls{-1};
}

int esp_tls_conn_new_sync(const char *hostname, int hostlen, int port, const esp_tls_cfg_t *cfg, esp_tls_t *t)
{
    tls.attempts++;
    tls.host = std::string(hostname, hostlen);
    tls.checks_certificate = cfg->crt_bundle_attach == esp_crt_bundle_attach;
    tls.sends_name = !cfg->skip_common_name;
    tls.timeout_ms = cfg->timeout_ms;

    struct sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK); // whatever the name
    addr.sin_port = htons(port);
    t->fd = socket(AF_INET, SOCK_STREAM, 0);
    if (connect(t->fd, (struct sockaddr *)&addr, sizeof(addr)) != 0 || tls.refuse)
        return -1;
    return 1;
}

esp_err_t esp_tls_get_conn_sockfd(esp_tls_t *t, int *sockfd)
{
    *sockfd = t->fd;
    return ESP_OK;
}

// Reads and writes would wait here on a blocking socket, as mbedTLS does.
static void check_nonblocking(esp_tls_t *t) { TEST_ASSERT_TRUE(fcntl(t->fd, F_GETFL, 0) & O_NONBLOCK); }

ssize_t esp_tls_conn_read(esp_tls_t *t, void *data, size_t datalen)
{
    check_nonblocking(t);
    if (tls.half_a_record)
        return ESP_TLS_ERR_SSL_WANT_READ;
    ssize_t n = recv(t->fd, data, datalen, 0);
    return n >= 0 ? n : errno == EAGAIN ? ESP_TLS_ERR_SSL_WANT_READ : -0x50;
}

ssize_t esp_tls_conn_write(esp_tls_t *t, const void *data, size_t datalen)
{
    check_nonblocking(t);
    ssize_t n = send(t->fd, data, datalen, MSG_NOSIGNAL);
    return n >= 0 ? n : errno == EAGAIN ? ESP_TLS_ERR_SSL_WANT_WRITE : -0x50;
}

int esp_tls_conn_destroy(esp_tls_t *t)
{
    if (t->fd >= 0)
        ::close(t->fd);
    delete t;
    tls.sessions--;
    return 0;
}

// ---------------------------------------------------------------- helpers

static int loopback_socket(int type, uint16_t &port)
{
    struct sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t len = sizeof(addr);
    int fd = socket(AF_INET, type, 0);
    TEST_ASSERT_EQUAL(0, bind(fd, (struct sockaddr *)&addr, len));
    getsockname(fd, (struct sockaddr *)&addr, &len);
    port = ntohs(addr.sin_port);
    return fd;
}

static bool readable(int fd, int timeout_ms = 1000)
{
    struct pollfd p = {fd, POLLIN, 0};
    return poll(&p, 1, timeout_ms) > 0;
}

// What arrives at fd until nothing has for a moment
static std::string drain(int fd)
{
    std::string got;
    char buf[256];
    while (readable(fd, 50))
    {
        ssize_t n = recv(fd, buf, sizeof(buf), 0);
        if (n <= 0)
            break;
        got.append(buf, n);
    }
    return got;
}

// The protocols answer with an error, the checks below with a bool
static bool failed(fujiError_t err) { return err != FUJI_ERROR::NONE; }

// One N: channel: a protocol and the buffers iecNetwork gives it
template <class P>
struct Channel
{
    std::string rx, tx, sp;
    std::unique_ptr<PeoplesUrlParser> url; // the protocol keeps pointers into it
    P protocol{&rx, &tx, &sp};

    bool open(const std::string &spec, uint8_t translation = TRANSLATE_NONE)
    {
        url = PeoplesUrlParser::parseURL(spec);
        return failed(protocol.open(url.get(), (fileAccessMode_t)0, (netProtoTranslation_t)translation));
    }

    bool write(const std::string &data)
    {
        tx += data;
        return failed(protocol.write(tx.length()));
    }

    uint8_t error()
    {
        NetworkStatus status = {};
        protocol.status(&status);
        return (uint8_t)status.error;
    }

    bool special(char command)
    {
        cmdFrame_t frame = {};
        frame.comnd = command;
        return failed(protocol.special_00(&frame));
    }
};

// A channel with a client connection, and the peer's end of it
template <class P>
struct Connection : Channel<P>
{
    int listener, peer;

    Connection(const char *scheme, uint8_t translation = TRANSLATE_NONE, const char *rest = "/", const char *host = "127.0.0.1")
    {
        uint16_t port;
        listener = loopback_socket(SOCK_STREAM, port);
        TEST_ASSERT_EQUAL(0, listen(listener, 1));
        TEST_ASSERT_FALSE(this->open(std::string(scheme) + "://" + host + ":" + std::to_string(port) + rest, translation));
        peer = accept(listener, nullptr, nullptr);
    }

    ~Connection()
    {
        ::close(peer);
        ::close(listener);
    }

    void say(const std::string &data)
    {
        ::write(peer, data.data(), data.size());
        // Loopback delivers before write() returns.
    }
};

struct Tcp : Connection<NetworkProtocolTCP>
{
    Tcp(uint8_t translation = TRANSLATE_NONE) : Connection("TCP", translation) {}
};

struct Tls : Connection<NetworkProtocolTLS>
{
    Tls(uint8_t translation = TRANSLATE_NONE, const char *rest = "/", const char *host = "host.example")
        : Connection("TLS", translation, rest, host) {}

    void hang_up()
    {
        shutdown(peer, SHUT_RDWR);
    }
};

struct Telnet : Connection<NetworkProtocolTELNET>
{
    Telnet(uint8_t translation = TRANSLATE_NONE) : Connection("TELNET", translation) {}
};

static int dial(uint16_t port)
{
    struct sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(port);
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    TEST_ASSERT_EQUAL(0, connect(fd, (struct sockaddr *)&addr, sizeof(addr)));
    return fd;
}

static uint16_t free_port()
{
    uint16_t port;
    ::close(loopback_socket(SOCK_STREAM, port));
    return port;
}

#define ASSERT_STR(expected, actual) TEST_ASSERT_EQUAL_STRING((expected), (actual).c_str())

void setUp()
{
    send_limit = -1;
    send_errno = EAGAIN;
    ssh = {};
    tls = {};
    errno = 0;
}
void tearDown() {}

// ---------------------------------------------------------------- TCP

void test_tcp_short_read_keeps_what_arrived()
{
    Tcp c;
    c.say("HELLO");
    TEST_ASSERT_FALSE(failed(c.protocol.read(10)));
    ASSERT_STR("HELLO", c.rx);
}

void test_tcp_read_with_nothing_waiting_is_an_error()
{
    Tcp c;
    TEST_ASSERT_TRUE(failed(c.protocol.read(10)));
    TEST_ASSERT_EQUAL(0, c.rx.size());
    TEST_ASSERT_EQUAL(NDEV_STATUS::SOCKET_TIMEOUT, c.error());
}

void test_tcp_stale_errno_does_not_fail_a_read_or_write()
{
    Tcp c;
    c.say("HELLO");
    errno = ECONNRESET;
    TEST_ASSERT_FALSE(failed(c.protocol.read(5)));
    ASSERT_STR("HELLO", c.rx);
    errno = ECONNRESET;
    TEST_ASSERT_FALSE(c.write("Z"));
    ASSERT_STR("Z", drain(c.peer));
}

void test_tcp_short_write_is_not_sent_again()
{
    Tcp c;
    send_limit = 4;
    TEST_ASSERT_TRUE(c.write("BBBBBBBBBB"));
    TEST_ASSERT_EQUAL(NDEV_STATUS::SOCKET_TIMEOUT, c.error());
    send_limit = -1;
    TEST_ASSERT_FALSE(c.write("Z"));
    ASSERT_STR("BBBBZ", drain(c.peer));
}

void test_tcp_write_to_a_reset_or_closed_connection_is_an_error()
{
    Tcp c;
    send_limit = 0;
    send_errno = ECONNRESET;
    TEST_ASSERT_TRUE(c.write("B"));
    TEST_ASSERT_EQUAL(0, c.tx.size());
    TEST_ASSERT_TRUE(c.write("B")); // the client has stopped itself
    TEST_ASSERT_EQUAL(0, c.tx.size());
}

void test_tcp_petscii_is_translated_once()
{
    Tcp c(TRANSLATE_PETSCII);
    c.say("\xC1" "B"); // a shifted A and a B
    // As iecNetwork::receive() does: status() fetches, then read() is called.
    TEST_ASSERT_EQUAL(1, c.error());
    TEST_ASSERT_FALSE(failed(c.protocol.read(2)));
    ASSERT_STR("Ab", c.rx);
}

void test_tcp_client_turns_nagle_off()
{
    struct Peek : NetworkProtocolTCP
    {
        using NetworkProtocolTCP::NetworkProtocolTCP;
        int nodelay() { return client.getNoDelay(); }
    };
    Connection<Peek> c("TCP");
    TEST_ASSERT_TRUE(c.protocol.nodelay());
}

void test_tcp_accept_leaves_a_live_client_alone()
{
    Channel<NetworkProtocolTCP> c;
    uint16_t port = free_port();
    TEST_ASSERT_FALSE(c.open("TCP://:" + std::to_string(port) + "/"));
    TEST_ASSERT_TRUE(c.special('A')); // nobody there
    int first = dial(port);
    TEST_ASSERT_FALSE(c.special('A'));
    TEST_ASSERT_EQUAL(1, c.error()); // not the error from before

    int second = dial(port);
    TEST_ASSERT_TRUE(c.special('A'));
    TEST_ASSERT_EQUAL(NDEV_STATUS::CONNECTION_ALREADY_IN_PROGRESS, c.error());
    TEST_ASSERT_FALSE(c.write("hi"));
    ASSERT_STR("hi", drain(first));

    TEST_ASSERT_FALSE(c.special('c'));
    TEST_ASSERT_FALSE(c.special('A'));
    TEST_ASSERT_FALSE(c.write("yo"));
    ASSERT_STR("yo", drain(second));
    ::close(first);
    ::close(second);
}

void test_tcp_close_client_without_a_server_is_an_error()
{
    Tcp c;
    TEST_ASSERT_TRUE(c.special('c'));
    TEST_ASSERT_EQUAL(NDEV_STATUS::SERVER_NOT_RUNNING, c.error());
}

void test_tcp_listener_needs_a_port_number()
{
    Channel<NetworkProtocolTCP> c;
    TEST_ASSERT_TRUE(c.open("TCP://:abc/"));
    TEST_ASSERT_TRUE(c.special('A'));
    TEST_ASSERT_FALSE(failed(c.protocol.close()));
}

void test_port_that_is_not_a_number_is_zero()
{
    auto url = PeoplesUrlParser::parseURL("TCP://host/");
    for (const char *bad : {"", "abc", "12x", "-1", "65536", "99999999999999999999"})
    {
        url->port = bad;
        TEST_ASSERT_EQUAL_MESSAGE(0, url->getPort(), bad);
    }
    url->port = "65535";
    TEST_ASSERT_EQUAL(65535, url->getPort());
}

// ---------------------------------------------------------------- TLS

void test_tls_checks_the_certificate_unless_told_not_to()
{
    {
        Tls c;
        ASSERT_STR("host.example", tls.host);
        TEST_ASSERT_TRUE(tls.checks_certificate);
        TEST_ASSERT_TRUE(tls.sends_name);
        TEST_ASSERT_EQUAL(10000, tls.timeout_ms);
    }
    {
        Tls c(TRANSLATE_NONE, "?verify=1");
        TEST_ASSERT_TRUE(tls.checks_certificate);
    }
    for (const char *rest : {"?verify=0", "/?verify=0"})
    {
        Tls c(TRANSLATE_NONE, rest);
        TEST_ASSERT_FALSE(tls.checks_certificate);
        TEST_ASSERT_TRUE(tls.sends_name);
    }
    TEST_ASSERT_EQUAL(0, tls.sessions);
}

void test_tls_sends_no_name_for_an_unchecked_address()
{
    {
        Tls c(TRANSLATE_NONE, "?verify=0", "127.0.0.1");
        TEST_ASSERT_FALSE(tls.sends_name);
    }
    {
        Tls c(TRANSLATE_NONE, "/", "127.0.0.1"); // the certificate has to name it
        TEST_ASSERT_TRUE(tls.sends_name);
    }
}

void test_tls_needs_a_host_and_a_port()
{
    for (const char *bad : {"TLS://host/", "TLS://:443/", "TLS://host:abc/", "TLS:///"})
    {
        Channel<NetworkProtocolTLS> c;
        TEST_ASSERT_TRUE_MESSAGE(c.open(bad), bad);
        TEST_ASSERT_EQUAL_MESSAGE(NDEV_STATUS::INVALID_DEVICESPEC, c.protocol.error, bad);
    }
    TEST_ASSERT_EQUAL(0, tls.attempts);
}

void test_tls_failed_handshake_fails_the_open_and_frees()
{
    uint16_t port;
    int listener = loopback_socket(SOCK_STREAM, port);
    listen(listener, 1);
    tls.refuse = true;
    Channel<NetworkProtocolTLS> c;
    TEST_ASSERT_TRUE(c.open("TLS://host:" + std::to_string(port) + "/"));
    TEST_ASSERT_EQUAL(NDEV_STATUS::CONNECTION_REFUSED, c.protocol.error);
    TEST_ASSERT_EQUAL(1, tls.attempts);
    TEST_ASSERT_EQUAL(0, tls.sessions);
    TEST_ASSERT_TRUE(c.write("X"));
    TEST_ASSERT_EQUAL(NDEV_STATUS::NOT_CONNECTED, c.protocol.error);
    ::close(listener);
}

void test_tls_reads_and_writes()
{
    Tls c;
    TEST_ASSERT_FALSE(c.write("GET\r\n"));
    ASSERT_STR("GET\r\n", drain(c.peer));
    TEST_ASSERT_TRUE(failed(c.protocol.read(10))); // no answer yet
    TEST_ASSERT_EQUAL(NDEV_STATUS::SOCKET_TIMEOUT, c.error());

    c.say("HELLO");
    TEST_ASSERT_FALSE(failed(c.protocol.read(3)));
    ASSERT_STR("HEL", c.rx);
    c.rx.clear();
    NetworkStatus status = {};
    c.protocol.status(&status);
    TEST_ASSERT_EQUAL(2, status.rxBytesWaiting);
    TEST_ASSERT_TRUE(status.connected);
    TEST_ASSERT_FALSE(failed(c.protocol.read(10)));
    ASSERT_STR("LO", c.rx);
    TEST_ASSERT_EQUAL(1, c.error());
}

void test_tls_half_a_record_does_not_end_the_session()
{
    Tls c;
    c.say("HELLO");
    tls.half_a_record = true;
    TEST_ASSERT_TRUE(failed(c.protocol.read(5)));
    TEST_ASSERT_EQUAL(NDEV_STATUS::SOCKET_TIMEOUT, c.error());
    tls.half_a_record = false;
    TEST_ASSERT_FALSE(failed(c.protocol.read(5)));
    ASSERT_STR("HELLO", c.rx);
}

void test_tls_everything_sent_before_a_close_is_read()
{
    std::string sent, got;
    for (int i = 0; i < 5000; i++)
        sent += 'A' + i % 26;
    Tls c;
    c.say(sent);
    c.hang_up();
    // As iecNetwork::receive() does it
    NetworkStatus status = {};
    for (c.protocol.status(&status); status.rxBytesWaiting > 0; c.protocol.status(&status))
    {
        TEST_ASSERT_FALSE(failed(c.protocol.read(std::min<int>(status.rxBytesWaiting, 2048))));
        got += c.rx;
        c.rx.clear();
    }
    TEST_ASSERT_EQUAL(sent.size(), got.size());
    TEST_ASSERT_TRUE(sent == got);
    TEST_ASSERT_FALSE(status.connected);
    TEST_ASSERT_EQUAL(136, status.error);
    TEST_ASSERT_TRUE(failed(c.protocol.read(1)));
    TEST_ASSERT_EQUAL(NDEV_STATUS::NOT_CONNECTED, c.protocol.error);
    TEST_ASSERT_EQUAL(0, tls.sessions);
}

void test_tls_short_write_is_an_error_and_not_sent_again()
{
    Tls c;
    send_limit = 4;
    TEST_ASSERT_TRUE(c.write("BBBBBBBBBB"));
    TEST_ASSERT_EQUAL(NDEV_STATUS::SOCKET_TIMEOUT, c.error());
    send_limit = -1;
    TEST_ASSERT_FALSE(c.write("Z"));
    ASSERT_STR("BBBBZ", drain(c.peer));

    send_limit = 0;
    send_errno = ECONNRESET;
    TEST_ASSERT_TRUE(c.write("B"));
    TEST_ASSERT_EQUAL(NDEV_STATUS::CONNECTION_RESET, c.protocol.error);
    TEST_ASSERT_EQUAL(0, c.tx.size());
}

void test_tls_petscii_is_translated_once()
{
    Tls c(TRANSLATE_PETSCII);
    c.say("\xC1" "B");
    TEST_ASSERT_EQUAL(1, c.error());
    TEST_ASSERT_FALSE(failed(c.protocol.read(2)));
    ASSERT_STR("Ab", c.rx);
}

void test_tls_never_listens()
{
    Tls c;
    for (char command : {'A', 'c'})
    {
        TEST_ASSERT_TRUE(c.special(command));
        TEST_ASSERT_EQUAL(NDEV_STATUS::SERVER_NOT_RUNNING, c.protocol.error);
    }
}

void test_tls_close_ends_the_session()
{
    Tls c;
    TEST_ASSERT_FALSE(failed(c.protocol.close()));
    TEST_ASSERT_EQUAL(0, tls.sessions);
    char byte;
    TEST_ASSERT_TRUE(readable(c.peer));
    TEST_ASSERT_EQUAL(0, recv(c.peer, &byte, 1, 0));
}

// ---------------------------------------------------------------- TELNET

void test_telnet_read_takes_only_what_arrived()
{
    Telnet c;
    c.say("HELLO");
    TEST_ASSERT_FALSE(failed(c.protocol.read(10)));
    TEST_ASSERT_EQUAL(5, c.rx.size());
    ASSERT_STR("HELLO", c.rx);
    c.rx.clear();
    TEST_ASSERT_TRUE(failed(c.protocol.read(10)));
    TEST_ASSERT_EQUAL(0, c.rx.size());
    TEST_ASSERT_EQUAL(NDEV_STATUS::SOCKET_TIMEOUT, c.error());
}

void test_telnet_channels_do_not_share_a_parser()
{
    Telnet a;
    {
        Telnet b;
        a.say("HELLO");
        TEST_ASSERT_FALSE(failed(a.protocol.read(5)));
        ASSERT_STR("HELLO", a.rx);
        TEST_ASSERT_EQUAL(0, b.rx.size());
        b.say("WORLD");
        TEST_ASSERT_FALSE(failed(b.protocol.read(5)));
        ASSERT_STR("WORLD", b.rx);
    }
    // b is gone, a still works
    a.rx.clear();
    a.say("AGAIN");
    TEST_ASSERT_FALSE(failed(a.protocol.read(5)));
    ASSERT_STR("AGAIN", a.rx);
}

void test_telnet_short_write_is_an_error_and_not_sent_again()
{
    Telnet c;
    send_limit = 4;
    TEST_ASSERT_TRUE(c.write("BBBBBBBBBB"));
    TEST_ASSERT_EQUAL(NDEV_STATUS::SOCKET_TIMEOUT, c.error());
    send_limit = -1;
    TEST_ASSERT_FALSE(c.write("Z"));
    TEST_ASSERT_FALSE(c.write("A\xFF" "A")); // libtelnet sends this in pieces
    ASSERT_STR("BBBBZA\xFF\xFF" "A", drain(c.peer));
}

void test_telnet_negotiation_leaves_unsent_data_alone()
{
    Telnet c;
    c.tx = "typed";
    c.say("\xFF\xFD\x18"); // IAC DO TTYPE, which libtelnet answers
    TEST_ASSERT_FALSE(failed(c.protocol.read(3)));
    ASSERT_STR("\xFF\xFB\x18", drain(c.peer));
    ASSERT_STR("typed", c.tx);
    TEST_ASSERT_EQUAL(0, c.rx.size());
}

void test_telnet_petscii_is_translated_once()
{
    Telnet c(TRANSLATE_PETSCII);
    c.say("\xC1" "B");
    TEST_ASSERT_EQUAL(1, c.error());
    TEST_ASSERT_FALSE(failed(c.protocol.read(2)));
    ASSERT_STR("Ab", c.rx);
}

// ---------------------------------------------------------------- UDP

void test_udp_answers_whoever_sent_the_first_packet()
{
    uint16_t port, peer_port;
    ::close(loopback_socket(SOCK_DGRAM, port));
    int peer = loopback_socket(SOCK_DGRAM, peer_port);
    struct Peek : NetworkProtocolUDP
    {
        using NetworkProtocolUDP::NetworkProtocolUDP;
        std::string destination() { return dest + ":" + std::to_string(port); }
    };
    Channel<Peek> c;
    TEST_ASSERT_FALSE(c.open("UDP://:" + std::to_string(port) + "/", TRANSLATE_PETSCII));

    struct sockaddr_in to = {};
    to.sin_family = AF_INET;
    to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    to.sin_port = htons(port);
    sendto(peer, "\xC1" "B", 2, 0, (struct sockaddr *)&to, sizeof(to));
    TEST_ASSERT_EQUAL(1, c.error());
    ASSERT_STR(("127.0.0.1:" + std::to_string(peer_port)).c_str(), c.protocol.destination());
    TEST_ASSERT_FALSE(failed(c.protocol.read(2)));
    ASSERT_STR("Ab", c.rx); // translated once

    TEST_ASSERT_EQUAL(0x40, c.protocol.special_inquiry('r'));
    char remote[64];
    cmdFrame_t frame = {};
    frame.comnd = 'r';
    TEST_ASSERT_FALSE(failed(c.protocol.special_40((uint8_t *)remote, sizeof(remote), &frame)));
    ASSERT_STR(remote, "127.0.0.1:" + std::to_string(peer_port));

    c.protocol.set_open_params((fileAccessMode_t)0, NETPROTO_TRANS::NONE);
    TEST_ASSERT_FALSE(c.write("reply"));
    ASSERT_STR("reply", drain(peer));
    ::close(peer);
}

void test_udp_read_adds_only_what_arrived()
{
    uint16_t port, peer_port;
    ::close(loopback_socket(SOCK_DGRAM, port));
    int peer = loopback_socket(SOCK_DGRAM, peer_port);
    Channel<NetworkProtocolUDP> c;
    TEST_ASSERT_FALSE(c.open("UDP://:" + std::to_string(port) + "/"));
    struct sockaddr_in to = {};
    to.sin_family = AF_INET;
    to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    to.sin_port = htons(port);
    sendto(peer, "abc", 3, 0, (struct sockaddr *)&to, sizeof(to));
    TEST_ASSERT_FALSE(failed(c.protocol.read(10)));
    TEST_ASSERT_EQUAL(3, c.rx.size());
    ::close(peer);
}

// ---------------------------------------------------------------- SSH

static const char *SSH_URL = "SSH://me:secret@host/";

static void ssh_open_fails(const char *call, nDevStatus_t error)
{
    ssh.fail = call;
    {
        Channel<NetworkProtocolSSH> c;
        TEST_ASSERT_TRUE_MESSAGE(c.open(SSH_URL), call);
        TEST_ASSERT_EQUAL(error, c.protocol.error);
        // iecNetwork destroys the protocol without calling close()
    }
    TEST_ASSERT_EQUAL_MESSAGE(0, ssh.used_after_free, call);
    TEST_ASSERT_EQUAL_MESSAGE(0, ssh.sessions, call);
    TEST_ASSERT_EQUAL_MESSAGE(0, ssh.channels, call);
    TEST_ASSERT_EQUAL_MESSAGE(0, ssh.keys, call);
}

void test_ssh_wrong_password_fails_the_open() { ssh_open_fails("password", NDEV_STATUS::ACCESS_DENIED); }

void test_ssh_failed_open_frees_everything()
{
    ssh_open_fails("connect", NDEV_STATUS::NOT_CONNECTED);
    ssh_open_fails("hash", NDEV_STATUS::GENERAL);
    ssh_open_fails("pty", NDEV_STATUS::GENERAL);
}

void test_ssh_close_sends_what_is_left_and_frees()
{
    {
        Channel<NetworkProtocolSSH> c;
        TEST_ASSERT_FALSE(c.open(SSH_URL));
        c.rx = "unread";
        c.tx = "exit\n";
        TEST_ASSERT_FALSE(failed(c.protocol.close()));
        ASSERT_STR("exit\n", ssh.sent);
        TEST_ASSERT_EQUAL(0, c.rx.size());
        TEST_ASSERT_EQUAL(0, ssh.sessions);
        TEST_ASSERT_EQUAL(0, ssh.channels);
    }
    TEST_ASSERT_EQUAL(0, ssh.used_after_free);
    TEST_ASSERT_EQUAL(0, ssh.sessions); // not freed twice
}

void test_ssh_read_error_adds_nothing()
{
    Channel<NetworkProtocolSSH> c;
    TEST_ASSERT_FALSE(c.open(SSH_URL));
    ssh.incoming = "$ ";
    TEST_ASSERT_EQUAL(1, c.error());
    ASSERT_STR("$ ", c.rx);
    c.rx.clear();
    ssh.fail = "read";
    c.error();
    TEST_ASSERT_EQUAL(0, c.rx.size());
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_tcp_short_read_keeps_what_arrived);
    RUN_TEST(test_tcp_read_with_nothing_waiting_is_an_error);
    RUN_TEST(test_tcp_stale_errno_does_not_fail_a_read_or_write);
    RUN_TEST(test_tcp_short_write_is_not_sent_again);
    RUN_TEST(test_tcp_write_to_a_reset_or_closed_connection_is_an_error);
    RUN_TEST(test_tcp_petscii_is_translated_once);
    RUN_TEST(test_tcp_client_turns_nagle_off);
    RUN_TEST(test_tcp_accept_leaves_a_live_client_alone);
    RUN_TEST(test_tcp_close_client_without_a_server_is_an_error);
    RUN_TEST(test_tcp_listener_needs_a_port_number);
    RUN_TEST(test_port_that_is_not_a_number_is_zero);
    RUN_TEST(test_tls_checks_the_certificate_unless_told_not_to);
    RUN_TEST(test_tls_sends_no_name_for_an_unchecked_address);
    RUN_TEST(test_tls_needs_a_host_and_a_port);
    RUN_TEST(test_tls_failed_handshake_fails_the_open_and_frees);
    RUN_TEST(test_tls_reads_and_writes);
    RUN_TEST(test_tls_half_a_record_does_not_end_the_session);
    RUN_TEST(test_tls_everything_sent_before_a_close_is_read);
    RUN_TEST(test_tls_short_write_is_an_error_and_not_sent_again);
    RUN_TEST(test_tls_petscii_is_translated_once);
    RUN_TEST(test_tls_never_listens);
    RUN_TEST(test_tls_close_ends_the_session);
    RUN_TEST(test_telnet_read_takes_only_what_arrived);
    RUN_TEST(test_telnet_channels_do_not_share_a_parser);
    RUN_TEST(test_telnet_short_write_is_an_error_and_not_sent_again);
    RUN_TEST(test_telnet_negotiation_leaves_unsent_data_alone);
    RUN_TEST(test_telnet_petscii_is_translated_once);
    RUN_TEST(test_udp_answers_whoever_sent_the_first_packet);
    RUN_TEST(test_udp_read_adds_only_what_arrived);
    RUN_TEST(test_ssh_wrong_password_fails_the_open);
    RUN_TEST(test_ssh_failed_open_frees_everything);
    RUN_TEST(test_ssh_close_sends_what_is_left_and_frees);
    RUN_TEST(test_ssh_read_error_adds_nothing);
    return UNITY_END();
}
