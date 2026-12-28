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
