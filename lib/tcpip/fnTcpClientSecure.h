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
