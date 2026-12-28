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
// lib/tcpip/fnTcpClientSecure.h (GPL v3), without the line reads its mail
// protocol uses.

#ifndef _FN_TCPCLIENTSECURE_H_
#define _FN_TCPCLIENTSECURE_H_

#include <cstdint>
#include <string>

// Whether connect() checks the server's certificate chain and name.
enum class TLS_VERIFY
{
    PEER,
    NONE,
};

class fnTcpClientSecure
{
public:
    fnTcpClientSecure() {}
    ~fnTcpClientSecure() { stop(); }
    fnTcpClientSecure(const fnTcpClientSecure &) = delete;
    fnTcpClientSecure &operator=(const fnTcpClientSecure &) = delete;

    // Takes effect at the next connect().
    void setVerify(TLS_VERIFY verify) { _verify = verify; }

    // Connect to host:port and do the TLS handshake. Returns true on success.
    bool connect(const std::string &host, uint16_t port, uint32_t timeout_ms);

    // True from a finished handshake until the session closes or fails. What
    // was received before that can still be read.
    bool connected() const { return _tls != nullptr; }

    // Bytes received and decrypted so far; never waits for more.
    size_t available();

    // Copy up to size received bytes into buf; never waits for more.
    size_t read(uint8_t *buf, size_t size);

    // Returns how many bytes were sent.
    size_t write(const uint8_t *buf, size_t size);

    void stop();

private:
    std::string _rxBuffer;
    TLS_VERIFY _verify = TLS_VERIFY::PEER;
    /* esp_tls_t*, kept as void* so esp_tls.h stays out of this header. */
    void *_tls = nullptr;
    int _sockfd = -1;
};

#endif // _FN_TCPCLIENTSECURE_H_
