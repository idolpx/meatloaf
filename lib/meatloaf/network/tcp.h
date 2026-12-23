// Meatloaf - A Commodore 64/128 multi-device emulator
// https://github.com/idolpx/meatloaf
// Copyright(C) 2020 James Johnston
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

// TCP:// - Transmission Control Protocol
// https://en.wikipedia.org/wiki/Transmission_Control_Protocol
//

#ifndef MEATLOAF_SCHEME_TCP
#define MEATLOAF_SCHEME_TCP

#ifdef TEST_NATIVE
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <unistd.h>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <fcntl.h>
#ifndef closesocket
#define closesocket ::close
#endif
typedef uint16_t u16_t;
static inline int64_t tcp_now_us() {
    return std::chrono::duration_cast<std::chrono::microseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}
#else
#include "lwip/sockets.h"
#include "lwip/netdb.h"

#include <fcntl.h>
#include <esp_timer.h>
#include <esp_tls.h>
static inline int64_t tcp_now_us() { return esp_timer_get_time(); }
#endif

#include <atomic>

#include "meatloaf.h"
#include "meat_session.h"

#include "../../include/debug.h"

#define TCP_DEFAULT_CONNECT_TIMEOUT_MS 5000
#define TCP_DEFAULT_WRITE_TIMEOUT_MS   5000

//
// This is a standard "reading socket" - i.e. if you connect to a remote server
//
class MeatSocket {
    int sock = -1;
    uint8_t iecPort = 0;
    bool blocking = false;

    // tcp://:port (no host) listens instead of dialling. The listener lives
    // only until the first client connects; that client becomes `sock` and the
    // listener is closed, so one open serves one client, as a dial does.
    int listen_sock = -1;
    // Kept so a client accepted after setPlainWriteTimeout() still gets it.
    uint32_t plain_write_timeout_ms = 0;

    // Optional TLS transport (setTLS() before open()). In TLS mode `sock`
    // stays -1: esp-tls owns the descriptor and esp_tls_conn_destroy() closes
    // it, so it must never also be closesocket()'d here. tls_fd is a copy for
    // select() only.
    bool use_tls = false;
#ifndef TEST_NATIVE
    esp_tls_t *tls = nullptr;
    int tls_fd = -1;
    // Bound on one TLS write (ms). Plain TCP writes are untouched by it.
    uint32_t tls_write_timeout_ms = 10000;

    // A fatal TLS error (peer RST = MBEDTLS_ERR_NET_CONN_RESET, a Wi-Fi drop)
    // ends the connection for good. Destroy the handle so isOpen() answers
    // false, TCPMSession::keep_alive() lets the session go, and the next read
    // does not hit the same error forever.
    void dropTLS()
    {
        if (tls != nullptr)
            esp_tls_conn_destroy(tls); // owns and closes tls_fd
        tls = nullptr;
        tls_fd = -1;
    }

    bool openTLS(const char *address, u16_t port, uint32_t timeout_ms)
    {
        esp_tls_t *t = esp_tls_init();
        if (t == nullptr) {
            Debug_printv("TLS: esp_tls_init() failed (out of memory)");
            return false;
        }

        // No CA bundle and no name check: the peers this exists for (a
        // Chromecast's control port) present self-signed certificates. With no
        // verification option set, esp-tls relies on
        // CONFIG_ESP_TLS_SKIP_SERVER_CERT_VERIFY, which every board sets.
        // A NAMED host still gets its name set: skip_common_name also drops
        // SNI, and a shared front end (echo.websocket.org on Fly) closes a
        // handshake without one (-0x7280). With verification off the name is
        // only sent, never checked. An IP literal is not a valid SNI name.
        esp_tls_cfg_t cfg = {};
        cfg.timeout_ms = timeout_ms ? timeout_ms : 10000;
        struct in_addr a4;
        struct in6_addr a6;
        cfg.skip_common_name = inet_pton(AF_INET, address, &a4) == 1 || inet_pton(AF_INET6, address, &a6) == 1;

        int res = esp_tls_conn_new_sync(address, strlen(address), port, &cfg, t);
        if (res != 1) {
            Debug_printv("TLS: connect/handshake to %s:%d failed (%d)", address, port, res);
            esp_tls_conn_destroy(t); // closes whatever descriptor it opened
            return false;
        }

        int fd = -1;
        if (esp_tls_get_conn_sockfd(t, &fd) != ESP_OK || fd < 0) {
            Debug_printv("TLS: no descriptor after handshake");
            esp_tls_conn_destroy(t);
            return false;
        }

        // Reads are polled from here on, so a partly-arrived record must not
        // block. The handshake itself had to block, hence only now.
        int flags = fcntl(fd, F_GETFL, 0);
        if (flags >= 0)
            fcntl(fd, F_SETFL, flags | O_NONBLOCK);

        tls = t;
        tls_fd = fd;
        Debug_printv("TLS: connected to %s:%d (peer not verified)", address, port);
        return true;
    }

    // Wait until `deadline` (esp_timer us) for the TLS descriptor to become writable (or readable,
    // since a renegotiation can make a write want a read). Returns false on
    // timeout or error.
    bool waitTLS(bool for_write, int64_t deadline)
    {
        int64_t left = deadline - tcp_now_us();
        if (left <= 0)
            return false;
        struct timeval tv;
        tv.tv_sec = (time_t)(left / 1000000);
        tv.tv_usec = (suseconds_t)(left % 1000000);
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(tls_fd, &fds);
        int r = for_write ? select(tls_fd + 1, NULL, &fds, NULL, &tv)
                          : select(tls_fd + 1, &fds, NULL, NULL, &tv);
        return r > 0 || (r < 0 && errno == EINTR);
    }

    size_t writeTLS(const void *buffer, size_t bufsize)
    {
        const uint8_t *p = (const uint8_t *)buffer;
        size_t done = 0;
        int64_t deadline = tcp_now_us() + (int64_t)tls_write_timeout_ms * 1000;
        while (done < bufsize) {
            ssize_t n = esp_tls_conn_write(tls, p + done, bufsize - done);
            if (n > 0) {
                done += (size_t)n;
                continue;
            }
            if (n == ESP_TLS_ERR_SSL_WANT_WRITE || n == ESP_TLS_ERR_SSL_WANT_READ) {
                if (!waitTLS(n == ESP_TLS_ERR_SSL_WANT_WRITE, deadline)) {
                    Debug_printv("TLS: write timed out after %u of %u bytes",
                                 (unsigned)done, (unsigned)bufsize);
                    // A record may be half sent: the stream cannot be resumed.
                    dropTLS();
                    break;
                }
                continue;
            }
            Debug_printv("TLS: write failed (%d) after %u of %u bytes",
                         (int)n, (unsigned)done, (unsigned)bufsize);
            dropTLS();
            break;
        }
        // Same shape as send(): -1 when nothing at all went out.
        return (done == 0 && bufsize > 0) ? (size_t)-1 : done;
    }

    // Non-blocking. Returns bytes read, _MEAT_NO_DATA_AVAIL when nothing is
    // ready (the convention plain read() uses), and 0 when the connection has
    // ended -- an orderly close by the peer, or a fatal TLS error, after which
    // the handle is destroyed so the socket reports itself closed.
    int readTLS(void *buffer, size_t bufsize)
    {
        // mbedTLS may already hold a decrypted record while the socket reads
        // empty, so ask it before polling the descriptor.
        if (esp_tls_get_bytes_avail(tls) <= 0) {
            fd_set rfds;
            FD_ZERO(&rfds);
            FD_SET(tls_fd, &rfds);
            struct timeval tv = {0, 0};
            if (select(tls_fd + 1, &rfds, NULL, NULL, &tv) <= 0)
                return _MEAT_NO_DATA_AVAIL;
        }

        ssize_t n = esp_tls_conn_read(tls, buffer, bufsize);
        if (n > 0)
            return (int)n;
        if (n == 0)
            return 0; // close_notify or FIN: orderly close
        if (n == ESP_TLS_ERR_SSL_WANT_READ || n == ESP_TLS_ERR_SSL_WANT_WRITE)
            return _MEAT_NO_DATA_AVAIL;
        Debug_printv("TLS: read failed (%d), connection dropped", (int)n);
        dropTLS();
        return 0;
    }
#endif

private:
    // A connect bounded by timeout_ms. Returns 0 on success and -1 on failure
    // with errno set to something worth logging (ETIMEDOUT when the bound
    // expired), so the caller's existing failure path reads the same either way.
    //
    // The descriptor is restored to BLOCKING on every exit, success included.
    // write() calls send() with no flags, so a descriptor left O_NONBLOCK would
    // answer EAGAIN instead of blocking -- and only on dials that set a bound,
    // which is the worst shape of divergence: the default path stays correct
    // and nobody notices.
    int connectBounded(struct sockaddr_in &dest_addr, uint32_t timeout_ms)
    {
        int flags = fcntl(sock, F_GETFL, 0);
        if (flags < 0 || fcntl(sock, F_SETFL, flags | O_NONBLOCK) < 0)
        {
            // Cannot go non-blocking. Dial unbounded rather than refuse to dial
            // at all -- an unbounded connect is what this did before.
            return connect(sock, (struct sockaddr *)&dest_addr, sizeof(dest_addr));
        }

        int err = connect(sock, (struct sockaddr *)&dest_addr, sizeof(dest_addr));
        if (err == 0)
        {
            fcntl(sock, F_SETFL, flags);
            return 0;
        }

        // A refused port answers HERE, immediately, not through select() --
        // loopback does exactly that with errno 104. Only EINPROGRESS means
        // "ask again later"; anything else is the real answer already, and
        // waiting out the bound would turn a one-second failure into a slow one
        // and replace its errno with whatever SO_ERROR reports.
        if (errno != EINPROGRESS)
        {
            int saved = errno;
            fcntl(sock, F_SETFL, flags);
            errno = saved;
            return -1;
        }

        // An ABSOLUTE deadline, because select() may return early: one call is
        // not the bound, it has to be re-armed with the time that is left.
        int64_t deadline = tcp_now_us() + (int64_t)timeout_ms * 1000;
        for (;;)
        {
            int64_t left = deadline - tcp_now_us();
            if (left <= 0)
            {
                fcntl(sock, F_SETFL, flags);
                errno = ETIMEDOUT;
                return -1;
            }

            struct timeval tv;
            tv.tv_sec = (time_t)(left / 1000000);
            tv.tv_usec = (suseconds_t)(left % 1000000);

            fd_set wfds;
            FD_ZERO(&wfds);
            FD_SET(sock, &wfds);

            // nfds is the highest descriptor PLUS ONE. Passing sock alone never
            // reports ready, which presents as the bound always firing.
            int r = select(sock + 1, NULL, &wfds, NULL, &tv);
            if (r > 0)
            {
                int so_err = 0;
                socklen_t len = sizeof(so_err);
                if (getsockopt(sock, SOL_SOCKET, SO_ERROR, &so_err, &len) < 0)
                    so_err = errno;
                fcntl(sock, F_SETFL, flags);
                if (so_err != 0)
                {
                    errno = so_err;
                    return -1;
                }
                return 0;
            }
            if (r == 0 || errno == EINTR)
                continue;  // expired or woken early: re-arm with what is left

            int saved = errno;
            fcntl(sock, F_SETFL, flags);
            errno = saved;
            return -1;
        }
    }

public:
    MeatSocket() {};
    MeatSocket(int s, uint8_t iecp) : sock(s), iecPort(iecp) {
        // for socket created by our server
    }

    // timeout_ms bounds the connect. Zero means UNBOUNDED, which is exactly
    // what every caller got before this parameter existed -- real modems split
    // on what S7=0 should mean, and preserving the old behaviour is the reading
    // that cannot regress anything. Only the modem passes a non-zero value.
    bool open(const char *address, u16_t port, uint32_t timeout_ms = 0) {
#ifndef TEST_NATIVE
        if (use_tls)
            return openTLS(address, port, timeout_ms);
#else
        if (use_tls)
            return false;
#endif

        struct sockaddr_in dest_addr;
        memset(&dest_addr, 0, sizeof(dest_addr));
        dest_addr.sin_family = AF_INET;
        dest_addr.sin_port = htons(port);
        dest_addr.sin_addr.s_addr = inet_addr(address);
        //Debug_printv("dest_addr.sin_addr.s_addr=%x", dest_addr.sin_addr.s_addr);
        if (dest_addr.sin_addr.s_addr == 0xffffffff) {
            // Resolve with an explicit AF_INET hint. This was gethostbyname(),
            // whose answer carries the family it found in h_addrtype -- and the
            // old code never read it, casting whatever came back to an
            // ip4_addr. CONFIG_LWIP_IPV6 is enabled on these boards and lwIP's
            // default resolution order falls through to AAAA when a host has no
            // A record, so an IPv6-only name had the first FOUR bytes of a
            // 16-byte address used as an IPv4 address. That is not a failure
            // anything reports: it connects to an unrelated address, or fails
            // with EHOSTUNREACH, which the modem shows as NO ANSWER --
            // indistinguishable from a host that is simply down. Reproduced on
            // hardware with ipv6.google.com, which answers AAAA only.
            //
            // The hint does better here than merely checking h_addrtype would:
            // a DUAL-STACK host still resolves, because getaddrinfo returns its
            // A record rather than failing on the AAAA. An IPv6-only host now
            // fails cleanly and says so -- this socket is AF_INET throughout,
            // so it could never have reached one anyway.
            struct addrinfo hints;
            memset(&hints, 0, sizeof(hints));
            hints.ai_family = AF_INET;
            hints.ai_socktype = SOCK_STREAM;

            struct addrinfo *res = NULL;
            int rc = getaddrinfo(address, NULL, &hints, &res);

            struct sockaddr_in *found = NULL;
            for (struct addrinfo *ai = res; ai != NULL; ai = ai->ai_next) {
                if (ai->ai_family == AF_INET && ai->ai_addr != NULL) {
                    found = (struct sockaddr_in *)ai->ai_addr;
                    break;
                }
            }

            if (rc != 0 || found == NULL) {
                Debug_printv("TCP Client Error: no IPv4 address for %s (rc %d)",
                             address, rc);
                if (res != NULL)
                    freeaddrinfo(res);
                return false;
            }

            dest_addr.sin_addr.s_addr = found->sin_addr.s_addr;
            freeaddrinfo(res);

            // Log what the name actually became. A wrong answer here is
            // otherwise invisible -- it surfaces four layers up as NO ANSWER,
            // which is where the whole of this bug hid.
            Debug_printv("resolved %s to %s", address,
                         inet_ntoa(dest_addr.sin_addr));
        }
        
        sock =	socket(AF_INET, SOCK_STREAM, IPPROTO_IP); // SCOK_STREAM = TCP/IP SOCK_DGRAM = UDP
        if (sock < 0) {
            Debug_printv("Unable to create socket: errno %d", errno);
            return false;
        }
        //Debug_printv("Socket created, connecting to %s:%d (%x)", address, port, dest_addr.sin_addr.s_addr);

        int err = (timeout_ms == 0)
                      ? connect(sock, (struct sockaddr *)&dest_addr, sizeof(dest_addr))
                      : connectBounded(dest_addr, timeout_ms);

        if (err != 0) {
            Debug_printv("Socket unable to connect: errno %d", errno);
            // Close it here, because nothing else will. TCPMSession::disconnect()
            // returns early unless `connected` is set, and a failed connect()
            // never sets it -- so the session destructor does not clean this up
            // and every failed dial cost a descriptor permanently. Measured on a
            // freenove-esp32-s3-wroom-1: eleven refused dials exhausted all 16
            // sockets (CONFIG_LWIP_MAX_SOCKETS) and the twelfth could not create
            // one at all (errno 23), leaving the board unable to open any
            // connection until it was rebooted.
            //
            // Resetting sock matters as much as closing it: isOpen() is
            // `sock != -1`, so the object would otherwise report itself OPEN on a
            // dead descriptor. closesocket() directly rather than the member
            // close(), because shutdown() is meaningless on a connection that was
            // never established.
            closesocket(sock);
            sock = -1;
            return false;
        }
        Debug_printv("After connect for socket");

        return true;
    }

    // Listen on `port` on every interface for one client. Non-blocking: the
    // client is picked up later by acceptPending(), from read() and write(),
    // so nothing waits here and the bus is never held.
    bool openListener(u16_t port)
    {
        if (use_tls)
        {
            Debug_printv("TCP listen: not supported over TLS");
            return false;
        }

        listen_sock = socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
        if (listen_sock < 0)
        {
            Debug_printv("TCP listen: unable to create socket: errno %d", errno);
            return false;
        }

        int opt = 1;
        setsockopt(listen_sock, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

        struct sockaddr_in addr;
        memset(&addr, 0, sizeof(addr));
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_ANY);
        addr.sin_port = htons(port);

        int flags = -1;
        if (bind(listen_sock, (struct sockaddr *)&addr, sizeof(addr)) != 0 ||
            listen(listen_sock, 1) != 0 ||
            (flags = fcntl(listen_sock, F_GETFL, 0)) < 0 ||
            fcntl(listen_sock, F_SETFL, flags | O_NONBLOCK) < 0)
        {
            Debug_printv("TCP listen on port %u failed: errno %d", port, errno);
            closesocket(listen_sock);
            listen_sock = -1;
            return false;
        }

        Debug_printv("TCP listening on port %u", port);
        return true;
    }

    // True once there is a client. While listening, takes a waiting client if
    // one has connected and closes the listener (one client per open; a second
    // dial is then refused, and the client hanging up ends the channel).
    bool acceptPending()
    {
        if (sock >= 0)
        {
            return true;
        }
        if (listen_sock < 0)
        {
            return false;
        }

        struct sockaddr_in peer;
        socklen_t len = sizeof(peer);
        int fd = accept(listen_sock, (struct sockaddr *)&peer, &len);
        if (fd < 0)
        {
            return false; // nobody yet (EAGAIN), or a client that gave up
        }

        // write() relies on a BLOCKING send() bounded by SO_SNDTIMEO, the same
        // as a dialled socket; don't let the client inherit O_NONBLOCK.
        int flags = fcntl(fd, F_GETFL, 0);
        if (flags >= 0)
        {
            fcntl(fd, F_SETFL, flags & ~O_NONBLOCK);
        }

        closesocket(listen_sock);
        listen_sock = -1;
        sock = fd;
        setPlainWriteTimeout(plain_write_timeout_ms);
        Debug_printv("TCP accepted %s:%u", inet_ntoa(peer.sin_addr), ntohs(peer.sin_port));
        return true;
    }

    // Select the TLS transport for the next open(). Plain is the default.
    void setTLS(bool on) { use_tls = on; }
    // Bound the next TLS writes (default 10 s). A caller on the IEC task sets
    // what is left of its own command deadline so a stalled peer cannot hold
    // the bus for the full default.
    void setTLSWriteTimeout(uint32_t ms) {
#ifndef TEST_NATIVE
        tls_write_timeout_ms = ms ? ms : 1;
#else
        (void)ms;
#endif
    }
    // Bound each plain (non-TLS) send() to ms (SO_SNDTIMEO); 0 = no bound, the default. A peer
    // that stops reading otherwise blocks send() until lwIP gives up retransmitting (minutes).
    void setPlainWriteTimeout(uint32_t ms) {
        plain_write_timeout_ms = ms;
        if (sock < 0) return;
#ifndef TEST_NATIVE
        if (tls != nullptr) return;
#endif
        struct timeval tv;
        tv.tv_sec = ms / 1000;
        tv.tv_usec = (ms % 1000) * 1000;
        setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    }

    void close() {
        if (listen_sock >= 0)
        {
            closesocket(listen_sock);
            listen_sock = -1;
        }
#ifndef TEST_NATIVE
        if (tls != nullptr) {
            dropTLS();
            return;
        }
#endif
        if (sock >= 0) {
            shutdown(sock, SHUT_RDWR);
            closesocket(sock);
            sock = -1;
        }
    }

    size_t write(const void* buffer, size_t bufsize) {
        if(!isOpen())
            return -1;
#ifndef TEST_NATIVE
        if (tls != nullptr)
            return writeTLS(buffer, bufsize);
#endif
        if (!acceptPending())
        {
            // Listening, no client yet: nobody to send to, so the bytes are
            // discarded (reported as sent so the caller carries on).
            return bufsize;
        }
#ifdef MSG_NOSIGNAL
        int flags = MSG_NOSIGNAL;
#else
        int flags = 0;
#endif
        return send(sock, buffer, bufsize, flags);
    }

    int read(void* buffer, size_t bufsize) {
        if(!isOpen()) {
            Debug_println("tcp read - NOT OPEN!\r\n");
            return -100;
        }
#ifndef TEST_NATIVE
        if (tls != nullptr)
            return readTLS(buffer, bufsize);
#endif
        if (!acceptPending())
        {
            return _MEAT_NO_DATA_AVAIL; // listening, no client yet
        }
        errno = 0;
        int byteCount = recv(sock, buffer, bufsize, (blocking) ? 0 : MSG_DONTWAIT);
        if (!blocking && byteCount == -1) {
            int e = errno;
            if (e == EAGAIN || e == EWOULDBLOCK || e == EINTR)
                return _MEAT_NO_DATA_AVAIL;
            // Real socket error (ECONNRESET, ETIMEDOUT, ENOTCONN, EPIPE, ECONNABORTED, ...):
            // drop the dead descriptor and report error rather than "no data yet".
            Debug_printv("tcp::read error: errno %d, closing socket", e);
            closesocket(sock);
            sock = -1;
            errno = e;
            return -1;
        }

        return byteCount;
    }

    bool isOpen() {
#ifndef TEST_NATIVE
        if (tls != nullptr)
            return true;
#endif
        return sock != -1 || listen_sock != -1;
    }
};

/********************************************************
 * MSession - TCP Session Management
 ********************************************************/

class TCPMSession : public MSession {
public:
    TCPMSession(std::string host, uint16_t port = 0)
        : MSession("tcp://" + host + ":" + std::to_string(port), host, port)
    {
        Debug_printv("TCPMSession created for %s:%d", host.c_str(), port);
    }
    TCPMSession(std::string host, uint16_t port, std::string unique_key)
        : MSession(std::move(unique_key), host, port)
    {
        keep_alive_interval = 0;
        Debug_printv("TCPMSession created for %s:%d [%s]", host.c_str(), port, key.c_str());
    }
    ~TCPMSession() override {
        Debug_printv("TCPMSession destroyed for %s:%d", host.c_str(), port);
        disconnect();
    }

    // Get the scheme for this session type
    static std::string getScheme() { return "tcp"; }

    // TCPSMSession answers true; the socket then runs over esp-tls.
    virtual bool useTLS() const { return false; }

    bool connect() override {
        if (connected) return true;
        if (port == 0) {
            Debug_printv("TCPMSession connect failed: port is 0 for host %s", host.c_str());
            connected = false;
            return false;
        }

        _socket.setTLS(useTLS());
        // No host (tcp://:port) listens for a client instead of dialling.
        bool ok = host.empty() ? _socket.openListener(port)
                               : _socket.open(host.c_str(), port, connect_timeout_ms);
        if (!ok) {
            Debug_printv("TCPMSession connect failed for %s:%d", host.c_str(), port);
            connected = false;
            return false;
        }

        connected = true;
        updateActivity();
        return true;
    }

    void disconnect() override {
        if (!connected && !_socket.isOpen()) return;
        if (_socket.isOpen()) {
            _socket.close();
        }
        connected = false;
    }

    bool keep_alive() override {
        if (!connected) return false;
        if (!_socket.isOpen()) {
            connected = false;
            return false;
        }
        updateActivity();
        return true;
    }

    MeatSocket* socket() { return &_socket; }

private:
    MeatSocket _socket;
};

/********************************************************
 * tcps:// - the same session over TLS
 *
 * A separate class so SessionBroker keys it separately: obtain<T>() builds
 * the key from T::getScheme(), and a plain and a TLS connection to the same
 * host:port must never be handed out for each other. The constructor is
 * explicit rather than inherited because TCPMSession's builds the session's
 * own `key` from a literal "tcp://", and that member must be spelled exactly
 * as obtain() spells it (same rule as FTPSMSession).
 ********************************************************/

class TCPSMSession : public TCPMSession {
public:
    TCPSMSession(std::string host, uint16_t port = 0)
        : TCPMSession(host, port)
    {
        key = getScheme() + "://" + host + ":" + std::to_string(port);
    }

    static std::string getScheme() { return "tcps"; }
    bool useTLS() const override { return true; }
};

#ifndef TEST_NATIVE
//
// This is a local server socket
// It waits for a connection and then opens a new "reading socket" for exclusive communication with anyone that connects to ML
//
class MeatSocketServer {
    bool isAlive = false;
    int port = 0;
    uint8_t iecPort = 0;
    TaskHandle_t *htask = nullptr;

    void start(int p) {
        port = p;
        std::string tcp_svr_name = "tcp_svr_" + std::to_string(p);
        xTaskCreatePinnedToCore(tcp_server_task, tcp_svr_name.c_str(), 4096, (void*)this, 5, htask, 0);
    }

    void shutdown() {
        // openSockets.foreach { it.close() }
        // openScokets.clear()
        isAlive = false;
    }

    static void tcp_server_task(void *param)
    {
        MeatSocketServer* meatServer = (MeatSocketServer*)param;
        struct sockaddr_storage dest_addr;
        int ip_protocol = 0;
        int keepAlive = 1;
        int keepIdle = 10;
        int keepInterval = 5;
        int keepCount = 5;
        char addr_str[128];
        
        int port = meatServer->port;

        struct sockaddr_in *dest_addr_ip4 = (struct sockaddr_in *)&dest_addr;
        dest_addr_ip4->sin_addr.s_addr = htonl(INADDR_ANY);
        dest_addr_ip4->sin_family = AF_INET;
        dest_addr_ip4->sin_port = htons(port);
        ip_protocol = IPPROTO_IP;

        int listen_sock = socket(AF_INET, SOCK_STREAM, ip_protocol);
        if (listen_sock < 0) {
            Debug_printv("Unable to create socket: errno %d", errno);
            vTaskDelete(NULL);
            return;
        }
        int opt = 1;
        setsockopt(listen_sock, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

        Debug_printv("Socket created");

        int err = bind(listen_sock, (struct sockaddr *)&dest_addr, sizeof(dest_addr));
        if (err != 0) {
            Debug_printv("Socket unable to bind: errno %d", errno);
            Debug_printv("IPPROTO: %d", AF_INET);
            goto CLEAN_UP;
        }
        Debug_printv("Socket bound, port %d", port);

        err = listen(listen_sock, 1);
        if (err != 0) {
            Debug_printv("Error occurred during listen: errno %d", errno);
            goto CLEAN_UP;
        }

        meatServer->isAlive = true;

        while (meatServer->isAlive) {

            Debug_printv("Socket listening");

            struct sockaddr_storage source_addr; // Large enough for both IPv4 or IPv6
            socklen_t addr_len = sizeof(source_addr);
            int sock = accept(listen_sock, (struct sockaddr *)&source_addr, &addr_len);
            if (sock < 0) {
                Debug_printv("Unable to accept connection: errno %d", errno);
                break;
            }

            // Set tcp keepalive option
            setsockopt(sock, SOL_SOCKET, SO_KEEPALIVE, &keepAlive, sizeof(int));
            setsockopt(sock, IPPROTO_TCP, TCP_KEEPIDLE, &keepIdle, sizeof(int));
            setsockopt(sock, IPPROTO_TCP, TCP_KEEPINTVL, &keepInterval, sizeof(int));
            setsockopt(sock, IPPROTO_TCP, TCP_KEEPCNT, &keepCount, sizeof(int));
            // Convert ip address to string
            if (source_addr.ss_family == PF_INET) {
                inet_ntoa_r(((struct sockaddr_in *)&source_addr)->sin_addr, addr_str, sizeof(addr_str) - 1);
            }
    #ifdef CONFIG_EXAMPLE_IPV6
            else if (source_addr.ss_family == PF_INET6) {
                inet6_ntoa_r(((struct sockaddr_in6 *)&source_addr)->sin6_addr, addr_str, sizeof(addr_str) - 1);
            }
    #endif
            Debug_printv("Socket accepted ip address: %s", addr_str);

            // do_retransmit(sock);
            //
            // we'll do this here instead: add a new socket that starts one IEC port above server or currently open ports
            // if(openSocket.count < 9) {
            //  auto newSock = new MeatSocket(sock, iecPort + openSocket.count +1);
            //  openSockets.Add(newSock);
            // }
            // purgeClosedSockets();


        }

    CLEAN_UP:
        close(listen_sock);
        vTaskDelete(NULL);
    }
};
#endif




class TCPMStream: public MStream {

public:
    bool isNetwork() override { return true; };
    bool discardsReadAheadOnWrite() override { return false; }
    TCPMStream(std::string path): MStream(path) {
        //url = path;
    };

    // Bounds the connect this stream is about to make. It has to be set
    // BEFORE open(), because the session is created and connected inside it.
    void setConnectTimeout(uint32_t ms) override { connect_timeout_ms_ = ms; }
    ~TCPMStream() {
        close();
    };

    // MStream methods
    uint32_t size() override {
        return 0;
    }
    uint32_t available() override {
        return 0;
    }
    uint32_t position() override {
        return _position;
    }
    size_t error() override {
        return _error;
    }
    bool eos() override {
        return !open_ || eof_ || _error != 0;
    }

    virtual bool seek(uint32_t pos) override {
        (void)pos;
        return false;
    }

    void close() override {
        if (_session) {
            std::string k = _session->getKey();
            _session->releaseIO();
            _session->disconnect();
            _session->unhold();
            _session.reset();
            SessionBroker::dispose(k);
        }
        open_ = false;
        eof_ = false;
    }

    bool open(std::ios_base::openmode m) override {
        // `open_`, not `isOpen()`. Once the remote has hung up isOpen() answers
        // false for good, and guarding on it here would make every later read()
        // create and dial a new socket -- an endless redial on a connection the
        // peer has finished with. open_ is true from the first successful open
        // until an explicit close(), which is exactly when lazy-opening is
        // wanted. Same reasoning as TELNETMStream::read().
        if (open_) {
            return true;
        }

        // An empty host is allowed: tcp://:port listens (TCPMSession::connect()).
        auto p = PeoplesUrlParser::parseURL(url);
        if (!p) {
            Debug_printv("TCPMStream: failed to parse URL [%s]", url.c_str());
            _error = EINVAL;
            return false;
        }

        uint16_t tcp_port = p->getPort();
        if (tcp_port == 0) {
            Debug_printv("TCPMStream: missing/invalid port in URL [%s]", url.c_str());
            _error = EINVAL;
            return false;
        }

        // One dedicated socket per open: a serial suffix keeps concurrent opens
        // to the same host:port separate in SessionBroker so closing one
        // channel never tears down another.
        static std::atomic<uint32_t> serial{0};
        std::string unique_key = "tcp://" + p->host + ":" + std::to_string(tcp_port) +
                                 "#" + std::to_string(++serial);

        auto sess = std::make_shared<TCPMSession>(p->host, tcp_port, unique_key);
        sess->connect_timeout_ms = connect_timeout_ms_;

        if (!sess->connect()) {
            Debug_printv("TCPMStream: failed to connect to %s:%d", p->host.c_str(), tcp_port);
            _error = ECONNREFUSED;
            return false;
        }

        sess->socket()->setPlainWriteTimeout(TCP_DEFAULT_WRITE_TIMEOUT_MS);
        SessionBroker::add(sess->getKey(), sess);
        sess->hold();
        sess->acquireIO();

        _session = std::move(sess);
        mode = m;
        _position = 0;
        _error = 0;
        open_ = true;
        eof_ = false;

        return true;
    }

    // MStream methods
    uint32_t read(uint8_t* buf, uint32_t size) override {
        if (!open_ && !open(std::ios_base::in)) {
            return 0;
        }
        if (size == 0) {
            return 0;
        }
        if (eof_ || _error != 0 || !_session) {
            return 0;
        }

        int got = _session->socket()->read(buf, size);
        if (got > 0) {
            _session->updateActivity();
            _position += (uint32_t)got;
            return (uint32_t)got;
        }
        if (got == (int)_MEAT_NO_DATA_AVAIL) {
            return _MEAT_NO_DATA_AVAIL;
        }

        // recv(2) returning exactly 0 is an orderly shutdown by the remote --
        // genuine EOF, not an error. The local descriptor stays valid after a
        // remote FIN, so isOpen() below cannot tell on its own: this is the
        // only place the hangup is observable.
        if (got == 0) {
            eof_ = true;
            return 0;
        }

        // Negative return: real socket error (RST, ETIMEDOUT, etc.).
        int e = errno;
        _error = (e > 0 && e <= 255) ? (uint8_t)e : (uint8_t)EIO;
        eof_ = true;
        return 0;
    }

    uint32_t write(const uint8_t *buf, uint32_t size) override {
        if (size == 0) {
            return 0;
        }
        if (!open_ && !open(std::ios_base::out)) {
            if (_error == 0) _error = ENOTCONN;
            return 0;
        }
        if (!isOpen()) {
            if (_error == 0) _error = EPIPE;
            return 0;
        }

        uint32_t total = 0;
        while (total < size) {
            errno = 0;
            size_t sent = _session->socket()->write(buf + total, size - total);
            if (sent == (size_t)-1 || sent == 0) {
                int e = errno;
                if (e == EINTR) {
                    continue;
                }
                Debug_printv("TCPMStream: write failed after %lu/%lu bytes (errno %d)",
                             (unsigned long)total, (unsigned long)size, e);
                _session->disconnect();
                eof_ = true;
                _error = (e > 0 && e <= 255) ? (uint8_t)e : (uint8_t)EPIPE;
                return total;
            }
            total += (uint32_t)sent;
            _session->updateActivity();
        }
        _position += total;
        return total;
    }

    bool isOpen() override {
        return open_ && !eof_ && _error == 0 && _session &&
               _session->isConnected() && _session->socket()->isOpen();
    }

    std::string sessionKey() const {
        return _session ? _session->getKey() : "";
    }

protected:
    std::shared_ptr<TCPMSession> _session;

    // True from the first successful open() until close(); see open().
    bool open_ = false;
    // The remote performed an orderly shutdown or the connection dropped.
    // Never cleared except by open()/close() -- a closed TCP connection never
    // produces another byte.
    bool eof_ = false;
    // Bound for the connect open() makes. 0 = unbounded, which is what every
    // consumer that never calls setConnectTimeout() keeps getting.
    uint32_t connect_timeout_ms_ = 0;
};


/********************************************************
 * File implementations
 ********************************************************/


class TCPMFile: public MFile 
{

public:
    TCPMFile() {
        type = MFILE_OTHER;
        Debug_printv("C++, if you try to call this, be damned!");
    };
    TCPMFile(std::string path): MFile(path) { 
        type = MFILE_OTHER;
        Debug_printv("constructing tcp file from url [%s]", url.c_str());
    };
    TCPMFile(std::string path, std::string filename): MFile(path) {
        type = MFILE_OTHER;
    };
    ~TCPMFile() override {
    }

    bool isDirectory() override { return false; }
    bool exists() override { return true; }
    bool rewindDirectory() override { return false; }
    MFile* getNextFileInDir() override { return nullptr; }
    bool remove() override { return false; }
    bool rename(std::string) override { return false; }
    time_t getLastWrite() override { return 0; }
    time_t getCreationTime() override { return 0; }
    uint64_t getAvailableSpace() override { return 0; }
    bool mkDir() override { return false; }

    // Returns an OPENED stream with a bounded default connect timeout,
    // matching MFile::getSourceStream()'s contract for iecDrive::open().
    // Callers that configure a custom timeout before opening (modem S7,
    // TELNETMFile) call createStream() directly.
    std::shared_ptr<MStream> getSourceStream(std::ios_base::openmode mode=std::ios_base::in) override {
        auto stream = createStream(mode);
        if (!stream)
            return nullptr;
        stream->setConnectTimeout(TCP_DEFAULT_CONNECT_TIMEOUT_MS);
        if (!stream->open(mode))
            return nullptr;
        return stream;
    } 

    std::shared_ptr<MStream> getDecodedStream(std::shared_ptr<MStream> src) override {
        return src;
    }

    std::shared_ptr<MStream> createStream(std::ios_base::openmode mode) override
    {
        (void)mode;
        return std::make_shared<TCPMStream>(url);
    }
};



/********************************************************
 * FS
 ********************************************************/

class TCPMFileSystem: public MFileSystem 
{
public:
    TCPMFileSystem(): MFileSystem("tcp") {
        isRootFS = true;
    };

    bool handles(std::string name) {
        if ( mstr::startsWith(name, (char *)"tcp:", false) )
            return true;

        return false;
    }

    MFile* getFile(std::string path) override {
        return new TCPMFile(path);
    }
};



#endif /* MEATFILESYSTEM_SCHEME_TCP */
