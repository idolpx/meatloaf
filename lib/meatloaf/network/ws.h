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

// ws:// and wss:// - a WebSocket client (RFC 6455) on MeatSocket.
// https://developer.mozilla.org/en-US/docs/Web/API/WebSockets_API
//
// OPEN 2,8,2,"wss://host/path": each line the C64 prints is sent as one text message, each message
// received is read back as one line ending in CR (ws_stream.h). One connection per open. Protocol
// code is in ws_proto.h; the native suite test/native/test_ws covers it and the line logic.

#ifndef MEATLOAF_SCHEME_WS
#define MEATLOAF_SCHEME_WS

#if !defined(DISABLE_WS) && !defined(MIN_CONFIG) // MEATLOAF-GATE

#include "meatloaf.h"
#include "tcp.h"
#include "ws/ws_proto.h"
#include "ws/ws_stream.h"

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include <string>
#include <utility>
#include <vector>

#define WS_HANDSHAKE_MS 5000 // connect + upgrade
#define WS_CLOSE_MS 500      // the close frame on the way out
#define WS_PING_IDLE_MS 30000 // silence before we ask the server whether it is still there
#define WS_PONG_WAIT_MS 10000 // ...and how long it has to answer

/********************************************************
 * Session: one WebSocket connection
 ********************************************************/

class WSMSession : public TCPMSession, public WSTransport
{
public:
    explicit WSMSession(const std::string &url);
    ~WSMSession() override;

    static std::string getScheme() { return "ws"; }
    bool useTLS() const override { return tls_; }

    // Before connect(): the subprotocol to ask for and any extra request headers.
    void setProtocol(const std::string &p) { protocol_ = p; }
    void addHeader(const std::string &name, const std::string &value) { headers_.emplace_back(name, value); }
    bool valid() const { return valid_; }

    bool connect() override;     // TCP/TLS connect, then the upgrade, within WS_HANDSHAKE_MS
    void disconnect() override;
    bool keep_alive() override { return MSession::connected; }

    // WSTransport
    bool sendText(const std::string &utf8) override { return sendFrame(WS_TEXT, utf8); }
    bool sendBinary(const std::string &data) { return sendFrame(WS_BINARY, data); }
    Rx receive(std::string &msg, bool &binary, uint32_t timeout_ms) override;
    bool connected() override { return MSession::connected && socket()->isOpen(); }
    void close() override;       // close frame, disconnect, release the broker hold
    void holdForStream();        // hold() remembered, so close() releases it exactly once

private:
    bool lock(uint32_t wait_ms);
    void unlock();
    bool sendFrame(uint8_t opcode, const std::string &payload);
    bool writeAll(const std::string &bytes);
    int readSome(char *buf, size_t size); // >0 bytes, _MEAT_NO_DATA_AVAIL, or <=0 = gone
    void drop();

    SemaphoreHandle_t mutex_ = nullptr;
    bool valid_ = false;
    bool tls_ = false;
    bool held_ = false;
    std::string path_ = "/";
    std::string protocol_;
    std::vector<std::pair<std::string, std::string>> headers_;
    std::string rx_;
    WSMessageAssembler asm_;
    int64_t last_rx_ms_ = 0;   // when bytes last arrived
    int64_t ping_sent_ms_ = 0; // our PING still unanswered (0 = none)
};

/********************************************************
 * File and filesystem
 ********************************************************/

class WSMFile : public MFile
{
public:
    explicit WSMFile(std::string path) : MFile(path) {}

    bool isDirectory() override { return false; }
    bool exists() override { return true; }
    bool rewindDirectory() override { return false; }
    MFile *getNextFileInDir() override { return nullptr; }
    std::shared_ptr<MStream> getSourceStream(std::ios_base::openmode mode = std::ios_base::in) override;
    std::shared_ptr<MStream> getDecodedStream(std::shared_ptr<MStream> src) override { return src; }
};

class WSMFileSystem : public MFileSystem
{
public:
    WSMFileSystem() : MFileSystem("ws") {}
    bool handles(std::string name) override;
    MFile *getFile(std::string path) override { return new WSMFile(path); }
};

#endif // DISABLE_WS
#endif // MEATLOAF_SCHEME_WS
