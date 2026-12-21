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

#include "ws_proto.h"

#include <cctype>
#include <cstdlib>
#include <cstring>

// The protocol layer has no device dependencies; the gate only keeps it out of builds that drop ws://.
#if !defined(DISABLE_WS) && !defined(MIN_CONFIG) // MEATLOAF-GATE

static uint32_t rol(uint32_t v, int n) { return (v << n) | (v >> (32 - n)); }

std::string wsSha1(const std::string &data)
{
    uint32_t h[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
    std::string m = data;
    uint64_t bits = (uint64_t)data.size() * 8;
    m += (char)0x80;
    while (m.size() % 64 != 56)
        m += (char)0;
    for (int i = 7; i >= 0; i--)
        m += (char)((bits >> (i * 8)) & 0xFF);
    for (size_t off = 0; off < m.size(); off += 64)
    {
        uint32_t w[80];
        for (int i = 0; i < 16; i++)
            w[i] = ((uint32_t)(uint8_t)m[off + i * 4] << 24) | ((uint32_t)(uint8_t)m[off + i * 4 + 1] << 16) |
                   ((uint32_t)(uint8_t)m[off + i * 4 + 2] << 8) | (uint32_t)(uint8_t)m[off + i * 4 + 3];
        for (int i = 16; i < 80; i++)
            w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 80; i++)
        {
            uint32_t f, k;
            if (i < 20) { f = (b & c) | (~b & d); k = 0x5A827999; }
            else if (i < 40) { f = b ^ c ^ d; k = 0x6ED9EBA1; }
            else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDC; }
            else { f = b ^ c ^ d; k = 0xCA62C1D6; }
            uint32_t t = rol(a, 5) + f + e + k + w[i];
            e = d; d = c; c = rol(b, 30); b = a; a = t;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
    }
    std::string out;
    for (int i = 0; i < 5; i++)
        for (int s = 24; s >= 0; s -= 8)
            out += (char)((h[i] >> s) & 0xFF);
    return out;
}

std::string wsBase64(const std::string &raw)
{
    static const char *T = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    size_t i = 0;
    for (; i + 2 < raw.size(); i += 3)
    {
        uint32_t v = ((uint8_t)raw[i] << 16) | ((uint8_t)raw[i + 1] << 8) | (uint8_t)raw[i + 2];
        out += T[(v >> 18) & 63]; out += T[(v >> 12) & 63]; out += T[(v >> 6) & 63]; out += T[v & 63];
    }
    if (i + 1 == raw.size())
    {
        uint32_t v = (uint8_t)raw[i] << 16;
        out += T[(v >> 18) & 63]; out += T[(v >> 12) & 63]; out += "==";
    }
    else if (i + 2 == raw.size())
    {
        uint32_t v = ((uint8_t)raw[i] << 16) | ((uint8_t)raw[i + 1] << 8);
        out += T[(v >> 18) & 63]; out += T[(v >> 12) & 63]; out += T[(v >> 6) & 63]; out += '=';
    }
    return out;
}

std::string wsAcceptKey(const std::string &key_b64)
{
    return wsBase64(wsSha1(key_b64 + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"));
}

std::string wsHandshakeRequest(const std::string &host, uint16_t port, bool tls, const std::string &path,
                               const std::string &key_b64, const std::string &protocol,
                               const std::vector<std::pair<std::string, std::string>> &headers)
{
    std::string r = "GET " + (path.empty() ? std::string("/") : path) + " HTTP/1.1\r\n";
    r += "Host: " + host;
    if (port != (tls ? 443 : 80))
        r += ":" + std::to_string(port);
    r += "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: " + key_b64 +
         "\r\nSec-WebSocket-Version: 13\r\n";
    if (!protocol.empty())
        r += "Sec-WebSocket-Protocol: " + protocol + "\r\n";
    for (auto &h : headers)
        r += h.first + ": " + h.second + "\r\n";
    return r + "\r\n";
}

static std::string lower(std::string s)
{
    for (auto &c : s)
        c = (char)tolower((unsigned char)c);
    return s;
}

static std::string trim(const std::string &s)
{
    size_t b = s.find_first_not_of(" \t"), e = s.find_last_not_of(" \t");
    return b == std::string::npos ? "" : s.substr(b, e - b + 1);
}

// The value of header `name` (lowercase) in a header block, or "" when absent.
static std::string headerValue(const std::string &head, const std::string &name)
{
    size_t pos = head.find("\r\n");
    while (pos != std::string::npos && pos < head.size())
    {
        size_t start = pos + 2, end = head.find("\r\n", start);
        if (end == std::string::npos || end == start) break;
        std::string line = head.substr(start, end - start);
        size_t colon = line.find(':');
        if (colon != std::string::npos && lower(trim(line.substr(0, colon))) == name)
            return trim(line.substr(colon + 1));
        pos = end;
    }
    return "";
}

static bool hasToken(const std::string &value, const std::string &token)
{
    std::string v = lower(value);
    size_t p = 0;
    while (p <= v.size())
    {
        size_t c = v.find(',', p);
        if (trim(v.substr(p, c == std::string::npos ? std::string::npos : c - p)) == token) return true;
        if (c == std::string::npos) break;
        p = c + 1;
    }
    return false;
}

WSHandshake wsParseHandshakeResponse(const std::string &buf, const std::string &expected_accept,
                                     const std::string &protocol, size_t &consumed, std::string &err)
{
    size_t end = buf.find("\r\n\r\n");
    if (end == std::string::npos) return WSHandshake::NeedMore;
    consumed = end + 4;
    std::string head = buf.substr(0, end + 2);
    // Status line: HTTP/1.x <code> ...
    int code = 0;
    size_t sp = head.find(' ');
    if (sp != std::string::npos) code = atoi(head.c_str() + sp + 1);
    if (code != 101)
    {
        err = "websocket refused: http " + std::to_string(code);
        return WSHandshake::Error;
    }
    if (!hasToken(headerValue(head, "upgrade"), "websocket") || !hasToken(headerValue(head, "connection"), "upgrade"))
    {
        err = "websocket refused: no upgrade";
        return WSHandshake::Error;
    }
    if (headerValue(head, "sec-websocket-accept") != expected_accept)
    {
        err = "websocket bad accept";
        return WSHandshake::Error;
    }
    if (!protocol.empty() && headerValue(head, "sec-websocket-protocol") != protocol)
    {
        err = "websocket protocol refused";
        return WSHandshake::Error;
    }
    return WSHandshake::Ok;
}

std::string wsEncodeFrame(uint8_t opcode, const std::string &payload, const uint8_t mask[4], bool fin)
{
    std::string f;
    f += (char)((fin ? 0x80 : 0x00) | (opcode & 0x0F));
    uint64_t n = payload.size();
    if (n < 126)
        f += (char)(0x80 | n);
    else if (n <= 0xFFFF)
    {
        f += (char)(0x80 | 126);
        f += (char)((n >> 8) & 0xFF);
        f += (char)(n & 0xFF);
    }
    else
    {
        f += (char)(0x80 | 127);
        for (int i = 7; i >= 0; i--)
            f += (char)((n >> (i * 8)) & 0xFF);
    }
    f.append((const char *)mask, 4);
    for (size_t i = 0; i < payload.size(); i++)
        f += (char)(payload[i] ^ mask[i % 4]);
    return f;
}

WSTake wsTakeFrame(std::string &buf, WSFrame &f, std::string &err)
{
    if (buf.size() < 2) return WSTake::NeedMore;
    uint8_t b0 = (uint8_t)buf[0], b1 = (uint8_t)buf[1];
    uint8_t op = b0 & 0x0F;
    bool fin = (b0 & 0x80) != 0;
    if (b0 & 0x70) { err = "websocket reserved bits"; return WSTake::Error; }
    if (b1 & 0x80) { err = "websocket masked server frame"; return WSTake::Error; }
    if (!(op <= WS_BINARY || (op >= WS_CLOSE && op <= WS_PONG))) { err = "websocket bad opcode"; return WSTake::Error; }
    uint64_t n = b1 & 0x7F;
    size_t hdr = 2;
    if (n == 126)
    {
        if (buf.size() < 4) return WSTake::NeedMore;
        n = ((uint8_t)buf[2] << 8) | (uint8_t)buf[3];
        hdr = 4;
    }
    else if (n == 127)
    {
        if (buf.size() < 10) return WSTake::NeedMore;
        n = 0;
        for (int i = 2; i < 10; i++)
            n = (n << 8) | (uint8_t)buf[i];
        if (n >> 63) { err = "websocket bad length"; return WSTake::Error; }
        hdr = 10;
    }
    if (op >= WS_CLOSE && (n > 125 || !fin)) { err = "websocket bad control frame"; return WSTake::Error; }
    if (n > WS_MESSAGE_MAX) { err = "websocket message too long"; return WSTake::Error; }
    if (buf.size() < hdr + n) return WSTake::NeedMore;
    f.opcode = op;
    f.fin = fin;
    f.payload = buf.substr(hdr, (size_t)n);
    buf.erase(0, hdr + (size_t)n);
    return WSTake::Frame;
}

WSMessageAssembler::Result WSMessageAssembler::add(const WSFrame &f, std::string &msg, bool &binary, std::string &err)
{
    if (f.opcode == WS_CONT)
    {
        if (!open_) { err = "websocket stray continuation"; reset(); return Error; }
    }
    else
    {
        if (open_) { err = "websocket interleaved message"; reset(); return Error; }
        open_ = true;
        binary_ = f.opcode == WS_BINARY;
        buf_.clear();
    }
    if (buf_.size() + f.payload.size() > WS_MESSAGE_MAX) { err = "websocket message too long"; reset(); return Error; }
    buf_ += f.payload;
    if (!f.fin) return None;
    msg.swap(buf_);
    binary = binary_;
    reset();
    return Message;
}

void WSMessageAssembler::reset()
{
    open_ = false;
    binary_ = false;
    buf_.clear();
}

std::string wsClosePayload(uint16_t code, const std::string &reason)
{
    std::string p;
    p += (char)((code >> 8) & 0xFF);
    p += (char)(code & 0xFF);
    return p + reason.substr(0, 123);
}

int wsCloseCode(const std::string &payload)
{
    if (payload.size() < 2) return -1;
    return ((uint8_t)payload[0] << 8) | (uint8_t)payload[1];
}

#endif // DISABLE_WS
