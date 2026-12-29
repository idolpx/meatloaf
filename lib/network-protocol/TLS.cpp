// TLS client socket adapter; reads, writes and status come from
// NetworkProtocolTCP. Ported from FujiNet's lib/network-protocol/TLS.cpp (GPL v3).

#include "TLS.h"

#include "../../include/debug.h"
#include "status_error_codes.h"

#define TLS_CONNECT_TIMEOUT_MS 10000

fujiError_t NetworkProtocolTLS::open(PeoplesUrlParser *urlParser, fileAccessMode_t access, netProtoTranslation_t translation)
{
    // TCP's open would listen or connect a plain socket.
    NetworkProtocol::open(urlParser, access, translation);

    // Client only, and no default port: TLS services share no common one.
    if (urlParser->host.empty() || urlParser->getPort() == 0)
    {
        error = NDEV_STATUS::INVALID_DEVICESPEC;
        return FUJI_ERROR::UNSPECIFIED;
    }

    if (urlParser->queryParam("verify") == "0")
        _client.setVerify(TLS_VERIFY::NONE);

    Debug_printf("NetworkProtocolTLS::open(%s:%s)\r\n", urlParser->host.c_str(), urlParser->port.c_str());

    if (!_client.connect(urlParser->host, urlParser->getPort(), TLS_CONNECT_TIMEOUT_MS))
    {
        error = NDEV_STATUS::CONNECTION_REFUSED;
        return FUJI_ERROR::UNSPECIFIED;
    }

    return FUJI_ERROR::NONE;
}

fujiError_t NetworkProtocolTLS::close()
{
    NetworkProtocolTCP::close();
    _client.stop();
    return FUJI_ERROR::NONE;
}

bool NetworkProtocolTLS::client_connected()
{
    // Like fnTcpClient::connected(), look at the socket now, so a close shows without a READ.
    _client.available();
    return _client.connected();
}

size_t NetworkProtocolTLS::client_available()
{
    return _client.available();
}

int NetworkProtocolTLS::client_read(uint8_t *buf, size_t size)
{
    return _client.read(buf, size);
}

size_t NetworkProtocolTLS::client_write(const uint8_t *buf, size_t size)
{
    return _client.write(buf, size);
}
