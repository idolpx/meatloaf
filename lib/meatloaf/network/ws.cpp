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

#if !defined(DISABLE_WS) && !defined(MIN_CONFIG) // MEATLOAF-GATE

#include "ws.h"

#include "../../../include/debug.h"
#include "meat_session.h"
#include "string_utils.h"

#include <esp_random.h>
#include <esp_timer.h>
#include <freertos/task.h>

#include <atomic>
#include <cerrno>

static int64_t nowMs() { return esp_timer_get_time() / 1000; }

// RFC 6455 5.3: a client mask must be unpredictable, close frames included.
static void wsRandomMask(uint8_t mask[4])
{
    uint32_t r = esp_random();
    memcpy(mask, &r, 4);
}

// ws[s]://host[:port][/path[?query]] into its parts. False for anything else.
static bool wsSplitUrl(const std::string &url, bool &tls, std::string &host, uint16_t &port, std::string &path)
{
    size_t sep = url.find("://");
    if (sep == std::string::npos) return false;
    std::string scheme = url.substr(0, sep);
    mstr::toLower(scheme);
    if (scheme != "ws" && scheme != "wss") return false;
    tls = scheme == "wss";
    std::string rest = url.substr(sep + 3);
    size_t slash = rest.find('/');
    std::string auth = rest.substr(0, slash);
    path = slash == std::string::npos ? "/" : rest.substr(slash);
    size_t colon = auth.rfind(':');
    port = tls ? 443 : 80;
    if (colon != std::string::npos && auth.find(']') == std::string::npos)
    {
        char *end = nullptr;
        long p = strtol(auth.c_str() + colon + 1, &end, 10);
        if (!end || *end != '\0' || p <= 0 || p > 65535) return false;
        port = (uint16_t)p;
        auth = auth.substr(0, colon);
    }
    host = auth;
    return !host.empty();
}

WSMSession::WSMSession(const std::string &url) : TCPMSession("", 0)
{
    static std::atomic<uint32_t> serial{0};
    std::string h, p;
    uint16_t port_no = 0;
    valid_ = wsSplitUrl(url, tls_, h, port_no, p);
    host = h;
    port = port_no;
    path_ = p;
    // One connection per open: the serial keeps two opens of one URL apart in the broker.
    key = std::string(tls_ ? "wss" : "ws") + "://" + host + ":" + std::to_string(port) + path_ + "#" +
          std::to_string(++serial);
    keep_alive_interval = 0; // pings from the server are answered whenever the stream reads
    if (connect_timeout_ms == 0) connect_timeout_ms = WS_HANDSHAKE_MS;
    mutex_ = xSemaphoreCreateRecursiveMutex();
}

WSMSession::~WSMSession()
{
    if (mutex_ && xSemaphoreTakeRecursive(mutex_, portMAX_DELAY) == pdTRUE)
    {
        drop();
        xSemaphoreGiveRecursive(mutex_);
    }
    if (mutex_) vSemaphoreDelete(mutex_);
    mutex_ = nullptr;
}

bool WSMSession::lock(uint32_t wait_ms)
{
    TickType_t t = wait_ms == portMAX_DELAY ? portMAX_DELAY : pdMS_TO_TICKS(wait_ms);
    return mutex_ && xSemaphoreTakeRecursive(mutex_, t) == pdTRUE;
}

void WSMSession::unlock()
{
    if (mutex_) xSemaphoreGiveRecursive(mutex_);
}

void WSMSession::drop()
{
    TCPMSession::disconnect();
    rx_.clear();
    asm_.reset();
}

bool WSMSession::writeAll(const std::string &bytes)
{
    return socket()->write(bytes.data(), bytes.size()) == bytes.size();
}

int WSMSession::readSome(char *buf, size_t size)
{
    errno = 0;
    int n = socket()->read(buf, size);
    int e = errno;
    // MeatSocket reports every recv() failure as "no data"; a reset or a dead
    // peer is not one (the Fire TV driver has the same check).
    if (n == (int)_MEAT_NO_DATA_AVAIL &&
        (e == ECONNRESET || e == ENOTCONN || e == ETIMEDOUT || e == EPIPE || e == ECONNABORTED))
        return 0;
    return n;
}

bool WSMSession::connect()
{
    if (!valid_) return false;
    if (!lock(WS_HANDSHAKE_MS)) return false;
    if (MSession::connected)
    {
        unlock();
        return true;
    }
    const int64_t deadline = nowMs() + WS_HANDSHAKE_MS;
    bool ok = false;
    if (TCPMSession::connect())
    {
        uint8_t raw[16];
        for (int i = 0; i < 16; i += 4)
        {
            uint32_t r = esp_random();
            memcpy(raw + i, &r, 4);
        }
        std::string key_b64 = wsBase64(std::string((const char *)raw, 16));
        std::string expect = wsAcceptKey(key_b64);
        rx_.clear();
        asm_.reset();
        if (writeAll(wsHandshakeRequest(host, port, tls_, path_, key_b64, protocol_, headers_)))
        {
            std::string err;
            for (;;)
            {
                size_t used = 0;
                WSHandshake h = wsParseHandshakeResponse(rx_, expect, protocol_, used, err);
                if (h == WSHandshake::Ok)
                {
                    rx_.erase(0, used); // a frame sent with the 101 belongs to the reader
                    ok = true;
                    break;
                }
                if (h == WSHandshake::Error || rx_.size() > 8192)
                {
                    Debug_printv("ws %s: %s", host.c_str(), err.empty() ? "handshake too long" : err.c_str());
                    break;
                }
                char buf[512];
                int n = readSome(buf, sizeof(buf));
                if (n > 0) rx_.append(buf, (size_t)n);
                else if (n == (int)_MEAT_NO_DATA_AVAIL)
                {
                    if (nowMs() >= deadline)
                    {
                        Debug_printv("ws %s: no handshake reply", host.c_str());
                        break;
                    }
                    vTaskDelay(pdMS_TO_TICKS(10));
                }
                else break; // closed by the server
            }
        }
    }
    if (!ok) drop();
    else
    {
        updateActivity();
        last_rx_ms_ = nowMs();
        ping_sent_ms_ = 0;
    }
    unlock();
    return ok;
}

bool WSMSession::sendFrame(uint8_t opcode, const std::string &payload)
{
    if (!lock(WS_HANDSHAKE_MS)) return false;
    bool ok = false;
    if (MSession::connected && socket()->isOpen())
    {
        uint8_t mask[4];
        wsRandomMask(mask);
        ok = writeAll(wsEncodeFrame(opcode, payload, mask));
        if (!ok) drop();
        else updateActivity();
    }
    unlock();
    return ok;
}

WSTransport::Rx WSMSession::receive(std::string &msg, bool &binary, uint32_t timeout_ms)
{
    const int64_t deadline = nowMs() + timeout_ms;
    if (!lock(timeout_ms)) return Rx::Timeout;
    Rx r = Rx::Timeout;
    for (;;)
    {
        WSFrame f;
        std::string err;
        WSTake t = wsTakeFrame(rx_, f, err);
        if (t == WSTake::Error)
        {
            Debug_printv("ws %s: %s", host.c_str(), err.c_str());
            uint8_t mask[4];
            wsRandomMask(mask);
            writeAll(wsEncodeFrame(WS_CLOSE, wsClosePayload(1002, ""), mask));
            drop();
            r = Rx::Closed;
            break;
        }
        if (t == WSTake::Frame)
        {
            updateActivity();
            if (f.opcode == WS_PING)
            {
                uint8_t mask[4];
                wsRandomMask(mask);
                writeAll(wsEncodeFrame(WS_PONG, f.payload, mask));
                continue;
            }
            if (f.opcode == WS_PONG) continue;
            if (f.opcode == WS_CLOSE)
            {
                int code = wsCloseCode(f.payload);
                uint8_t mask[4];
                wsRandomMask(mask);
                writeAll(wsEncodeFrame(WS_CLOSE, code < 0 ? "" : wsClosePayload((uint16_t)code, ""), mask));
                drop();
                r = Rx::Closed;
                break;
            }
            WSMessageAssembler::Result a = asm_.add(f, msg, binary, err);
            if (a == WSMessageAssembler::Message)
            {
                r = Rx::Message;
                break;
            }
            if (a == WSMessageAssembler::Error)
            {
                Debug_printv("ws %s: %s", host.c_str(), err.c_str());
                drop();
                r = Rx::Closed;
                break;
            }
            continue;
        }
        if (!MSession::connected || !socket()->isOpen())
        {
            drop();
            r = Rx::Closed;
            break;
        }
        char buf[512];
        int n = readSome(buf, sizeof(buf));
        if (n > 0)
        {
            rx_.append(buf, (size_t)n);
            last_rx_ms_ = nowMs();
            ping_sent_ms_ = 0;
            continue;
        }
        if (n == (int)_MEAT_NO_DATA_AVAIL)
        {
            // A link that died without a reset (WiFi gone, server crashed) only
            // shows as silence: ask, and give up when the answer does not come.
            const int64_t now = nowMs();
            if (ping_sent_ms_ == 0 && now - last_rx_ms_ >= WS_PING_IDLE_MS)
            {
                uint8_t mask[4];
                wsRandomMask(mask);
                socket()->setTLSWriteTimeout(WS_CLOSE_MS);
                writeAll(wsEncodeFrame(WS_PING, "", mask));
                socket()->setTLSWriteTimeout(WS_HANDSHAKE_MS); // not the bound for ordinary messages
                ping_sent_ms_ = now ? now : 1;
            }
            else if (ping_sent_ms_ != 0 && now - ping_sent_ms_ >= WS_PONG_WAIT_MS)
            {
                Debug_printv("ws %s: no answer to ping, closing", host.c_str());
                drop();
                r = Rx::Closed;
                break;
            }
            if (now >= deadline) break; // Timeout
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        drop(); // 0 = closed by the server
        r = Rx::Closed;
        break;
    }
    unlock();
    return r;
}

void WSMSession::disconnect()
{
    // The broker calls this under its own lock: do not wait long.
    if (!lock(WS_CLOSE_MS)) return;
    if (MSession::connected && socket()->isOpen())
    {
        socket()->setTLSWriteTimeout(WS_CLOSE_MS);
        uint8_t mask[4];
        wsRandomMask(mask);
        writeAll(wsEncodeFrame(WS_CLOSE, wsClosePayload(1000, ""), mask));
    }
    drop();
    unlock();
}

void WSMSession::holdForStream()
{
    if (!held_)
    {
        held_ = true;
        hold();
    }
}

void WSMSession::close()
{
    disconnect();
    if (held_)
    {
        held_ = false;
        unhold();
    }
}

bool WSMFileSystem::handles(std::string name)
{
    // MFSOwner offers one path component at a time: the scheme arrives as "ws:"/"wss:".
    return mstr::equals(name, (char *)"ws:", false) || mstr::equals(name, (char *)"wss:", false);
}

std::shared_ptr<MStream> WSMFile::getSourceStream(std::ios_base::openmode mode)
{
    auto session = std::make_shared<WSMSession>(url);
    if (!session->valid() || !session->connect())
    {
        Debug_printv("ws: cannot open %s", url.c_str());
        return nullptr;
    }
    SessionBroker::add(session->getKey(), session);
    session->holdForStream();
    auto stream = std::make_shared<WSMStream>(url, session);
    if (!stream->open(mode)) return nullptr;
    return stream;
}

#endif // DISABLE_WS
