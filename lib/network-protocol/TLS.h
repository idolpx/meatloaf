// Network Protocol implementation for TLS client sockets (tls://). Ported from
// FujiNet's lib/network-protocol/TLS.h (GPL v3).

#ifndef NETWORKPROTOCOL_TLS
#define NETWORKPROTOCOL_TLS

#include "TCP.h"

#include "fnTcpClientSecure.h"

// TCP's reads, writes and status over a TLS client; it never listens.
class NetworkProtocolTLS : public NetworkProtocolTCP
{
public:
    using NetworkProtocolTCP::NetworkProtocolTCP;

    /**
     * @brief Connect to host:port; ?verify=0 skips the certificate check.
     * @return error flag. FUJI_ERROR::NONE if successful, FUJI_ERROR::UNSPECIFIED if error.
     */
    fujiError_t open(PeoplesUrlParser *urlParser, fileAccessMode_t access, netProtoTranslation_t translation) override;

    fujiError_t close() override;

protected:
    fnTcpClientSecure _client;

    bool client_connected() override;
    size_t client_available() override;
    int client_read(uint8_t *buf, size_t size) override;
    size_t client_write(const uint8_t *buf, size_t size) override;
};

#endif /* NETWORKPROTOCOL_TLS */
