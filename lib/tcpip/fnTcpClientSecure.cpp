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

// A TLS client socket over esp-tls. Ported from FujiNet's
// lib/tcpip/fnTcpClientSecure.cpp (GPL v3).

#include "fnTcpClientSecure.h"

#include <algorithm>
#include <cstring>
#include <fcntl.h>
#include <netinet/tcp.h>

#include <esp_crt_bundle.h>
#include <esp_tls.h>

#include "compat_inet.h"
#include "fnSystem.h"

#include "../../include/debug.h"

// Most bytes one available() takes from the session; the rest stays there
// until the next one (see FNTCP_RX_CHUNK_SIZE in fnTcpClient.cpp).
#define FNTLS_RX_CHUNK_SIZE 512

// How long write() waits for a peer that takes nothing.
#define FNTLS_WRITE_TIMEOUT_MS 2000

bool fnTcpClientSecure::connect(const std::string &host, uint16_t port, uint32_t timeout_ms)
{
    stop();
    _rxBuffer.clear();

    esp_tls_cfg_t cfg = {};
    cfg.timeout_ms = timeout_ms;
    if (_verify == TLS_VERIFY::PEER)
    {
        cfg.crt_bundle_attach = esp_crt_bundle_attach;
    }
    else
    {
        // With no CA source esp-tls checks nothing (CONFIG_ESP_TLS_SKIP_SERVER_CERT_VERIFY).
        // The name still goes out as SNI, where an IP address is not valid.
        in_addr_t ip4;
        uint8_t ip6[16];
        cfg.skip_common_name = inet_pton(AF_INET, host.c_str(), &ip4) == 1 || inet_pton(AF_INET6, host.c_str(), ip6) == 1;
    }

    esp_tls_t *tls = esp_tls_init();
    if (tls == nullptr)
    {
        Debug_printf("fnTcpClientSecure: esp_tls_init() failed (out of memory)\r\n");
        return false;
    }

    int res = esp_tls_conn_new_sync(host.c_str(), host.size(), port, &cfg, tls);
    if (res != 1 || esp_tls_get_conn_sockfd(tls, &_sockfd) != ESP_OK)
    {
        Debug_printf("fnTcpClientSecure: connect to %s:%u failed (%d)\r\n", host.c_str(), port, res);
        esp_tls_conn_destroy(tls); // closes the socket
        _sockfd = -1;
        return false;
    }
    _tls = tls;

    // The handshake had to block. From here on nothing may, not even a record
    // that has only partly arrived.
    int flags = fcntl(_sockfd, F_GETFL, 0);
    if (flags < 0 || fcntl(_sockfd, F_SETFL, flags | O_NONBLOCK) < 0)
    {
        Debug_printf("fnTcpClientSecure: cannot make the socket non-blocking\r\n");
        stop();
        return false;
    }

    int nodelay = 1; // Send small writes at once.
    setsockopt(_sockfd, IPPROTO_TCP, TCP_NODELAY, (char *)&nodelay, sizeof(nodelay));
    return true;
}

size_t fnTcpClientSecure::available()
{
    if (_rxBuffer.empty() && _tls != nullptr)
    {
        char buf[FNTLS_RX_CHUNK_SIZE];
        ssize_t res = esp_tls_conn_read((esp_tls_t *)_tls, buf, sizeof(buf));
        if (res > 0)
        {
            _rxBuffer.assign(buf, res);
        }
        else if (res != ESP_TLS_ERR_SSL_WANT_READ && res != ESP_TLS_ERR_SSL_WANT_WRITE) // 0 is a clean close
        {
            Debug_printf("fnTcpClientSecure: session ended (%d)\r\n", (int)res);
            stop();
        }
    }
    return _rxBuffer.size();
}

size_t fnTcpClientSecure::read(uint8_t *buf, size_t size)
{
    size_t count = std::min(size, available());
    memcpy(buf, _rxBuffer.data(), count);
    _rxBuffer.erase(0, count);
    return count;
}

size_t fnTcpClientSecure::write(const uint8_t *buf, size_t size)
{
    size_t sent = 0;
    uint64_t start = fnSystem.millis();

    while (_tls != nullptr && sent < size)
    {
        ssize_t res = esp_tls_conn_write((esp_tls_t *)_tls, buf + sent, size - sent);
        if (res > 0)
        {
            sent += res;
            start = fnSystem.millis();
        }
        else if (res == ESP_TLS_ERR_SSL_WANT_READ || res == ESP_TLS_ERR_SSL_WANT_WRITE)
        {
            if (fnSystem.millis() - start >= FNTLS_WRITE_TIMEOUT_MS)
                break;
            fnSystem.delay(10);
        }
        else
        {
            Debug_printf("fnTcpClientSecure: write failed (%d)\r\n", (int)res);
            stop();
        }
    }
    return sent;
}

void fnTcpClientSecure::stop()
{
    if (_tls != nullptr)
        esp_tls_conn_destroy((esp_tls_t *)_tls); // closes the socket
    _tls = nullptr;
    _sockfd = -1;
}
