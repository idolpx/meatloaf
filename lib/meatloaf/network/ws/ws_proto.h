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

// RFC 6455 WebSocket client protocol: the upgrade handshake, frames and message assembly.
// Pure: no ESP-IDF, mbedtls or device headers, so test/native/test_ws builds it on the host.

#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#define WS_MESSAGE_MAX 16384

// SHA-1 (20 raw bytes) and standard base64, enough for Sec-WebSocket-Accept.
std::string wsSha1(const std::string &data);
std::string wsBase64(const std::string &raw);
// base64(SHA-1(key + RFC 6455 GUID)): what the server must answer in Sec-WebSocket-Accept.
std::string wsAcceptKey(const std::string &key_b64);

// The HTTP/1.1 upgrade request. Host carries the port unless it is the scheme's default.
std::string wsHandshakeRequest(const std::string &host, uint16_t port, bool tls, const std::string &path,
                               const std::string &key_b64, const std::string &protocol,
                               const std::vector<std::pair<std::string, std::string>> &headers);

enum class WSHandshake { NeedMore, Ok, Error };
// Checks the server's reply once its whole header block is in `buf`. `consumed` is the header
// length: anything after it is already WebSocket data and belongs to the reader.
WSHandshake wsParseHandshakeResponse(const std::string &buf, const std::string &expected_accept,
                                     const std::string &protocol, size_t &consumed, std::string &err);

enum WSOpcode : uint8_t { WS_CONT = 0, WS_TEXT = 1, WS_BINARY = 2, WS_CLOSE = 8, WS_PING = 9, WS_PONG = 10 };

// A client frame; RFC 6455 requires every client frame to be masked.
std::string wsEncodeFrame(uint8_t opcode, const std::string &payload, const uint8_t mask[4], bool fin = true);

struct WSFrame
{
    uint8_t opcode = 0;
    bool fin = true;
    std::string payload;
};
enum class WSTake { NeedMore, Frame, Error };
// One server frame from the front of `buf`, removed from it on Frame. A masked or malformed frame,
// or one longer than WS_MESSAGE_MAX, is a protocol error.
WSTake wsTakeFrame(std::string &buf, WSFrame &f, std::string &err);

// Joins data frames (TEXT/BINARY + continuations) into messages; control frames are the caller's.
class WSMessageAssembler
{
public:
    enum Result { None, Message, Error };
    Result add(const WSFrame &f, std::string &msg, bool &binary, std::string &err);
    void reset();

private:
    bool open_ = false;
    bool binary_ = false;
    std::string buf_;
};

std::string wsClosePayload(uint16_t code, const std::string &reason);
int wsCloseCode(const std::string &payload); // -1 when the payload carries no code
