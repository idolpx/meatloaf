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

// Native tests for the RFC 6455 WebSocket client layers (ws_proto, ws_stream).

#include <unity.h>
#include <string>
#include <vector>
#include "network/ws/ws_proto.h"
#include "network/ws/ws_stream.h"
#include "string_utils.h"
#include <algorithm>
#include <deque>
#include <memory>

void setUp() {}
void tearDown() {}

static std::string handshakeReply(const std::string &accept, const std::string &extra = "")
{
    return "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
           "Sec-WebSocket-Accept: " + accept + "\r\n" + extra + "\r\n";
}

static void test_sha1_vectors()
{
    TEST_ASSERT_EQUAL_STRING("2jmj7l5rSw0yVb/vlWAYkK/YBwk=", wsBase64(wsSha1("")).c_str());
    TEST_ASSERT_EQUAL_STRING("qZk+NkcGgWq6PiVxeFDCbJzQ2J0=", wsBase64(wsSha1("abc")).c_str());
    TEST_ASSERT_EQUAL(20, (int)wsSha1("abc").size());
}
static void test_base64_padding()
{
    TEST_ASSERT_EQUAL_STRING("Zg==", wsBase64("f").c_str());
    TEST_ASSERT_EQUAL_STRING("Zm8=", wsBase64("fo").c_str());
    TEST_ASSERT_EQUAL_STRING("Zm9v", wsBase64("foo").c_str());
}
static void test_accept_key_rfc6455()
{
    TEST_ASSERT_EQUAL_STRING("s3pPLMBiTxaQ9kYGzzhZRbK+xOo=", wsAcceptKey("dGhlIHNhbXBsZSBub25jZQ==").c_str());
}
static void test_handshake_request()
{
    std::string r = wsHandshakeRequest("192.168.1.5", 1443, true, "/websocket/api", "KEY==",
                                       "v1.api.smartspeaker.audio", {{"X-Sonos-Api-Key", "k"}});
    TEST_ASSERT_EQUAL(0, (int)r.find("GET /websocket/api HTTP/1.1\r\n"));
    TEST_ASSERT_TRUE(r.find("Host: 192.168.1.5:1443\r\n") != std::string::npos);
    TEST_ASSERT_TRUE(r.find("Upgrade: websocket\r\n") != std::string::npos);
    TEST_ASSERT_TRUE(r.find("Connection: Upgrade\r\n") != std::string::npos);
    TEST_ASSERT_TRUE(r.find("Sec-WebSocket-Key: KEY==\r\n") != std::string::npos);
    TEST_ASSERT_TRUE(r.find("Sec-WebSocket-Version: 13\r\n") != std::string::npos);
    TEST_ASSERT_TRUE(r.find("Sec-WebSocket-Protocol: v1.api.smartspeaker.audio\r\n") != std::string::npos);
    TEST_ASSERT_TRUE(r.find("X-Sonos-Api-Key: k\r\n") != std::string::npos);
    TEST_ASSERT_EQUAL(r.size() - 4, r.rfind("\r\n\r\n"));
    std::string p = wsHandshakeRequest("example.com", 80, false, "/", "K", "", {});
    TEST_ASSERT_TRUE(p.find("Host: example.com\r\n") != std::string::npos);
    TEST_ASSERT_TRUE(p.find("Sec-WebSocket-Protocol") == std::string::npos);
    std::string s = wsHandshakeRequest("example.com", 443, true, "/", "K", "", {});
    TEST_ASSERT_TRUE(s.find("Host: example.com\r\n") != std::string::npos);
}
static void test_handshake_ok()
{
    std::string acc = wsAcceptKey("KEY=="), err, buf = handshakeReply(acc);
    size_t used = 0;
    TEST_ASSERT_TRUE(wsParseHandshakeResponse(buf, acc, "", used, err) == WSHandshake::Ok);
    TEST_ASSERT_EQUAL(buf.size(), used);
}
static void test_handshake_need_more()
{
    std::string acc = wsAcceptKey("KEY=="), err, buf = handshakeReply(acc);
    size_t used = 0;
    TEST_ASSERT_TRUE(wsParseHandshakeResponse(buf.substr(0, buf.size() - 2), acc, "", used, err) == WSHandshake::NeedMore);
}
static void test_handshake_refused_404()
{
    std::string err;
    size_t used = 0;
    TEST_ASSERT_TRUE(wsParseHandshakeResponse("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n", "x", "", used, err) == WSHandshake::Error);
    TEST_ASSERT_EQUAL_STRING("websocket refused: http 404", err.c_str());
}
static void test_handshake_bad_accept()
{
    std::string err;
    size_t used = 0;
    TEST_ASSERT_TRUE(wsParseHandshakeResponse(handshakeReply("wrong="), wsAcceptKey("KEY=="), "", used, err) == WSHandshake::Error);
    TEST_ASSERT_EQUAL_STRING("websocket bad accept", err.c_str());
}
static void test_handshake_protocol_refused()
{
    std::string acc = wsAcceptKey("KEY=="), err;
    size_t used = 0;
    TEST_ASSERT_TRUE(wsParseHandshakeResponse(handshakeReply(acc), acc, "v1.x", used, err) == WSHandshake::Error);
    TEST_ASSERT_EQUAL_STRING("websocket protocol refused", err.c_str());
    TEST_ASSERT_TRUE(wsParseHandshakeResponse(handshakeReply(acc, "Sec-WebSocket-Protocol: v1.x\r\n"), acc, "v1.x", used, err) == WSHandshake::Ok);
}
static void test_handshake_headers_case_insensitive()
{
    std::string acc = wsAcceptKey("KEY=="), err;
    std::string buf = "HTTP/1.1 101 Switching Protocols\r\nupgrade: WebSocket\r\nconnection: keep-alive, Upgrade\r\n"
                      "sec-websocket-accept: " + acc + "\r\n\r\n";
    size_t used = 0;
    TEST_ASSERT_TRUE(wsParseHandshakeResponse(buf, acc, "", used, err) == WSHandshake::Ok);
}
static void test_handshake_leaves_trailing_frame()
{
    std::string acc = wsAcceptKey("KEY=="), err, reply = handshakeReply(acc);
    size_t used = 0;
    TEST_ASSERT_TRUE(wsParseHandshakeResponse(reply + "\x81\x02hi", acc, "", used, err) == WSHandshake::Ok);
    TEST_ASSERT_EQUAL(reply.size(), used);
}
static void test_encode_masked_small()
{
    const uint8_t mask[4] = {1, 2, 3, 4};
    std::string f = wsEncodeFrame(WS_TEXT, "Hi", mask);
    const uint8_t want[] = {0x81, 0x82, 1, 2, 3, 4, 'H' ^ 1, 'i' ^ 2};
    TEST_ASSERT_EQUAL(sizeof(want), f.size());
    TEST_ASSERT_EQUAL_MEMORY(want, f.data(), sizeof(want));
}
static void test_encode_lengths()
{
    const uint8_t mask[4] = {0, 0, 0, 0};
    std::string f = wsEncodeFrame(WS_BINARY, std::string(126, 'a'), mask);
    TEST_ASSERT_EQUAL_HEX8(0x82, (uint8_t)f[0]);
    TEST_ASSERT_EQUAL_HEX8(0xFE, (uint8_t)f[1]);
    TEST_ASSERT_EQUAL_HEX8(0x00, (uint8_t)f[2]);
    TEST_ASSERT_EQUAL_HEX8(0x7E, (uint8_t)f[3]);
    TEST_ASSERT_EQUAL(4 + 4 + 126, (int)f.size());
    std::string g = wsEncodeFrame(WS_BINARY, std::string(65536, 'a'), mask);
    TEST_ASSERT_EQUAL_HEX8(0xFF, (uint8_t)g[1]);
    const uint8_t len[8] = {0, 0, 0, 0, 0, 1, 0, 0};
    TEST_ASSERT_EQUAL_MEMORY(len, g.data() + 2, 8);
    std::string h = wsEncodeFrame(WS_TEXT, "x", mask, false);
    TEST_ASSERT_EQUAL_HEX8(0x01, (uint8_t)h[0]);
}
static void test_take_frame_split()
{
    std::string whole = std::string("\x81\x05hello"), buf, err;
    WSFrame f;
    for (size_t i = 0; i + 1 < whole.size(); i++)
    {
        buf += whole[i];
        TEST_ASSERT_TRUE(wsTakeFrame(buf, f, err) == WSTake::NeedMore);
    }
    buf += whole.back();
    TEST_ASSERT_TRUE(wsTakeFrame(buf, f, err) == WSTake::Frame);
    TEST_ASSERT_EQUAL(WS_TEXT, f.opcode);
    TEST_ASSERT_TRUE(f.fin);
    TEST_ASSERT_EQUAL_STRING("hello", f.payload.c_str());
    TEST_ASSERT_EQUAL(0, (int)buf.size());
}
static void test_take_frame_16_and_64_bit()
{
    std::string err;
    WSFrame f;
    std::string a = std::string("\x82\x7E\x01\x00", 4) + std::string(256, 'z') + std::string("\x89\x00", 2);
    TEST_ASSERT_TRUE(wsTakeFrame(a, f, err) == WSTake::Frame);
    TEST_ASSERT_EQUAL(256, (int)f.payload.size());
    TEST_ASSERT_EQUAL(2, (int)a.size()); // the ping is left for the next call
    TEST_ASSERT_TRUE(wsTakeFrame(a, f, err) == WSTake::Frame);
    TEST_ASSERT_EQUAL(WS_PING, f.opcode);
    std::string b = std::string("\x82\x7F\x00\x00\x00\x00\x00\x00\x01\x00", 10) + std::string(256, 'y');
    TEST_ASSERT_TRUE(wsTakeFrame(b, f, err) == WSTake::Frame);
    TEST_ASSERT_EQUAL(256, (int)f.payload.size());
}
static void test_take_frame_rejects_masked()
{
    std::string err, b = std::string("\x81\x81\x00\x00\x00\x00x", 7);
    WSFrame f;
    TEST_ASSERT_TRUE(wsTakeFrame(b, f, err) == WSTake::Error);
}
static void test_take_frame_rejects_rsv()
{
    std::string err, b = std::string("\xC1\x01x", 3);
    WSFrame f;
    TEST_ASSERT_TRUE(wsTakeFrame(b, f, err) == WSTake::Error);
    std::string c = std::string("\x83\x01x", 3); // opcode 3 is reserved
    TEST_ASSERT_TRUE(wsTakeFrame(c, f, err) == WSTake::Error);
}
static void test_take_frame_rejects_big_control()
{
    std::string err, b = std::string("\x89\x7E\x00\x7E", 4) + std::string(126, 'p');
    WSFrame f;
    TEST_ASSERT_TRUE(wsTakeFrame(b, f, err) == WSTake::Error);
    std::string c = std::string("\x09\x00", 2); // fragmented ping
    TEST_ASSERT_TRUE(wsTakeFrame(c, f, err) == WSTake::Error);
}
static void test_take_frame_rejects_oversize()
{
    uint32_t n = WS_MESSAGE_MAX + 1;
    std::string err, b = std::string("\x82\x7F\x00\x00\x00\x00", 6);
    b += (char)((n >> 24) & 0xFF); b += (char)((n >> 16) & 0xFF); b += (char)((n >> 8) & 0xFF); b += (char)(n & 0xFF);
    WSFrame f;
    TEST_ASSERT_TRUE(wsTakeFrame(b, f, err) == WSTake::Error);
}
static WSFrame frame(uint8_t op, bool fin, const std::string &p)
{
    WSFrame f;
    f.opcode = op;
    f.fin = fin;
    f.payload = p;
    return f;
}
static void test_assemble_fragments()
{
    WSMessageAssembler a;
    std::string msg, err;
    bool bin = true;
    TEST_ASSERT_TRUE(a.add(frame(WS_TEXT, false, "ab"), msg, bin, err) == WSMessageAssembler::None);
    TEST_ASSERT_TRUE(a.add(frame(WS_CONT, false, "cd"), msg, bin, err) == WSMessageAssembler::None);
    TEST_ASSERT_TRUE(a.add(frame(WS_CONT, true, "e"), msg, bin, err) == WSMessageAssembler::Message);
    TEST_ASSERT_EQUAL_STRING("abcde", msg.c_str());
    TEST_ASSERT_FALSE(bin);
    TEST_ASSERT_TRUE(a.add(frame(WS_BINARY, true, "z"), msg, bin, err) == WSMessageAssembler::Message);
    TEST_ASSERT_TRUE(bin);
}
static void test_assemble_errors()
{
    WSMessageAssembler a;
    std::string msg, err;
    bool bin;
    TEST_ASSERT_TRUE(a.add(frame(WS_CONT, true, "x"), msg, bin, err) == WSMessageAssembler::Error);
    WSMessageAssembler b;
    TEST_ASSERT_TRUE(b.add(frame(WS_TEXT, false, "x"), msg, bin, err) == WSMessageAssembler::None);
    TEST_ASSERT_TRUE(b.add(frame(WS_TEXT, true, "y"), msg, bin, err) == WSMessageAssembler::Error);
    WSMessageAssembler c;
    TEST_ASSERT_TRUE(c.add(frame(WS_TEXT, false, std::string(WS_MESSAGE_MAX, 'a')), msg, bin, err) == WSMessageAssembler::None);
    TEST_ASSERT_TRUE(c.add(frame(WS_CONT, true, "b"), msg, bin, err) == WSMessageAssembler::Error);
}
static void test_close_payload()
{
    std::string p = wsClosePayload(1000, "bye");
    TEST_ASSERT_EQUAL(5, (int)p.size());
    TEST_ASSERT_EQUAL_MEMORY("\x03\xE8" "bye", p.data(), 5);
    TEST_ASSERT_EQUAL(1000, wsCloseCode(p));
    TEST_ASSERT_EQUAL(-1, wsCloseCode(""));
}

// ---- WSMStream ----

struct FakeTransport : WSTransport
{
    struct Item { Rx rx; std::string msg; bool binary; };
    std::deque<Item> q;
    std::vector<std::string> sent;
    int receives = 0;
    bool up = true;
    bool closed = false;
    bool sendText(const std::string &utf8) override { sent.push_back(utf8); return up; }
    Rx receive(std::string &msg, bool &binary, uint32_t) override
    {
        receives++;
        if (q.empty()) return Rx::Timeout;
        Item it = q.front();
        q.pop_front();
        msg = it.msg;
        binary = it.binary;
        if (it.rx == Rx::Closed) up = false;
        return it.rx;
    }
    bool connected() override { return up; }
    void close() override { closed = true; up = false; }
};

static std::shared_ptr<WSMStream> openStream(std::shared_ptr<FakeTransport> &t)
{
    t = std::make_shared<FakeTransport>();
    auto s = std::make_shared<WSMStream>("wss://example.com/", t);
    TEST_ASSERT_TRUE(s->open(std::ios_base::in | std::ios_base::out));
    return s;
}

static void test_channel_line_text()
{
    TEST_ASSERT_EQUAL_STRING((mstr::toPETSCII2("hello") + "\r").c_str(), wsChannelLine("hello", false).c_str());
}
static void test_channel_line_drops_inner_cr()
{
    std::string l = wsChannelLine("{\r\n \"a\": 1\r\n}", false);
    TEST_ASSERT_EQUAL('\r', l.back());
    TEST_ASSERT_TRUE(l.substr(0, l.size() - 1).find('\r') == std::string::npos);
    TEST_ASSERT_EQUAL(2, (int)std::count(l.begin(), l.end(), '\n'));
}
static void test_channel_line_binary_raw()
{
    std::string l = wsChannelLine(std::string("\x00\xFF\x0D", 3), true);
    TEST_ASSERT_EQUAL(4, (int)l.size());
    TEST_ASSERT_EQUAL_MEMORY("\x00\xFF\x0D\x0D", l.data(), 4);
}
static void test_stream_message_then_zero()
{
    std::shared_ptr<FakeTransport> t;
    auto s = openStream(t);
    t->q.push_back({WSTransport::Rx::Message, "hi", false});
    uint8_t buf[64];
    uint32_t n = s->read(buf, sizeof(buf));
    TEST_ASSERT_EQUAL(3, (int)n);
    TEST_ASSERT_EQUAL('\r', buf[2]);
    TEST_ASSERT_EQUAL(0, (int)s->read(buf, sizeof(buf)));
    t->q.push_back({WSTransport::Rx::Timeout, "", false});
    TEST_ASSERT_EQUAL(1, (int)s->read(buf, sizeof(buf)));
    TEST_ASSERT_EQUAL(0, (int)s->read(buf, sizeof(buf)));
}
static void test_stream_timeout_gives_empty_line()
{
    std::shared_ptr<FakeTransport> t;
    auto s = openStream(t);
    uint8_t buf[8];
    TEST_ASSERT_EQUAL(1, (int)s->read(buf, sizeof(buf)));
    TEST_ASSERT_EQUAL('\r', buf[0]);
    TEST_ASSERT_FALSE(s->eos());
}
static void test_stream_long_message_partial_reads()
{
    std::shared_ptr<FakeTransport> t;
    auto s = openStream(t);
    t->q.push_back({WSTransport::Rx::Message, std::string(300, 'a'), false});
    uint8_t buf[64];
    int got[6], total = 0;
    for (int i = 0; i < 5; i++) { got[i] = (int)s->read(buf, sizeof(buf)); total += got[i]; }
    TEST_ASSERT_EQUAL(64, got[0]); TEST_ASSERT_EQUAL(64, got[3]); TEST_ASSERT_EQUAL(45, got[4]);
    TEST_ASSERT_EQUAL(301, total);
    TEST_ASSERT_EQUAL(0, (int)s->read(buf, sizeof(buf)));
}
// iecChannelHandlerFile::readBufferData() fills 512 bytes and stops on FULL
// without calling read() again. A line that ends exactly at the requested size
// therefore never sees its 0 inside that fill; the next fill must start the
// next line, or its first read() returns 0, the fill is empty and EOS latches.
static void test_stream_line_ending_exactly_at_size()
{
    std::shared_ptr<FakeTransport> t;
    auto s = openStream(t);
    t->q.push_back({WSTransport::Rx::Message, std::string(511, 'a'), false});
    uint8_t buf[512];
    TEST_ASSERT_EQUAL(512, (int)s->read(buf, sizeof(buf)));
    TEST_ASSERT_EQUAL(0x0D, buf[511]);
    TEST_ASSERT_EQUAL(1, (int)s->read(buf, sizeof(buf))); // the next line (empty: nothing received)
    TEST_ASSERT_EQUAL(0x0D, buf[0]);
    TEST_ASSERT_EQUAL(0, (int)s->read(buf, sizeof(buf)));
    TEST_ASSERT_FALSE(s->eos());
}
static void test_stream_server_close_ends_channel()
{
    std::shared_ptr<FakeTransport> t;
    auto s = openStream(t);
    t->q.push_back({WSTransport::Rx::Closed, "", false});
    uint8_t buf[8];
    TEST_ASSERT_EQUAL(0, (int)s->read(buf, sizeof(buf)));
    TEST_ASSERT_TRUE(s->eos());
    int r = t->receives;
    TEST_ASSERT_EQUAL(0, (int)s->read(buf, sizeof(buf)));
    TEST_ASSERT_EQUAL(r, t->receives);
    TEST_ASSERT_EQUAL(0, (int)s->available());
}
static void test_stream_write_lines()
{
    std::shared_ptr<FakeTransport> t;
    auto s = openStream(t);
    std::string a = mstr::toPETSCII2("abc") + "\r" + mstr::toPETSCII2("de");
    std::string b = mstr::toPETSCII2("f") + "\r";
    TEST_ASSERT_EQUAL(a.size(), s->write((const uint8_t *)a.data(), a.size()));
    s->write((const uint8_t *)b.data(), b.size());
    TEST_ASSERT_EQUAL(2, (int)t->sent.size());
    TEST_ASSERT_EQUAL_STRING("abc", t->sent[0].c_str());
    TEST_ASSERT_EQUAL_STRING("def", t->sent[1].c_str());
}
static void test_stream_write_overlong_dropped()
{
    std::shared_ptr<FakeTransport> t;
    auto s = openStream(t);
    std::string a = std::string(1500, 'A') + "\r" + mstr::toPETSCII2("ok") + "\r";
    s->write((const uint8_t *)a.data(), a.size());
    TEST_ASSERT_EQUAL(1, (int)t->sent.size());
    TEST_ASSERT_EQUAL_STRING("ok", t->sent[0].c_str());
}
static void test_stream_keeps_read_ahead()
{
    std::shared_ptr<FakeTransport> t;
    auto s = openStream(t);
    TEST_ASSERT_FALSE(s->discardsReadAheadOnWrite());
    s->close();
    TEST_ASSERT_TRUE(t->closed);
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_sha1_vectors); RUN_TEST(test_base64_padding); RUN_TEST(test_accept_key_rfc6455);
    RUN_TEST(test_handshake_request); RUN_TEST(test_handshake_ok); RUN_TEST(test_handshake_need_more);
    RUN_TEST(test_handshake_refused_404); RUN_TEST(test_handshake_bad_accept); RUN_TEST(test_handshake_protocol_refused);
    RUN_TEST(test_handshake_headers_case_insensitive); RUN_TEST(test_handshake_leaves_trailing_frame);
    RUN_TEST(test_encode_masked_small); RUN_TEST(test_encode_lengths);
    RUN_TEST(test_take_frame_split); RUN_TEST(test_take_frame_16_and_64_bit); RUN_TEST(test_take_frame_rejects_masked);
    RUN_TEST(test_take_frame_rejects_rsv); RUN_TEST(test_take_frame_rejects_big_control); RUN_TEST(test_take_frame_rejects_oversize);
    RUN_TEST(test_assemble_fragments); RUN_TEST(test_assemble_errors); RUN_TEST(test_close_payload);
    RUN_TEST(test_channel_line_text); RUN_TEST(test_channel_line_drops_inner_cr); RUN_TEST(test_channel_line_binary_raw);
    RUN_TEST(test_stream_message_then_zero); RUN_TEST(test_stream_timeout_gives_empty_line); RUN_TEST(test_stream_long_message_partial_reads); RUN_TEST(test_stream_line_ending_exactly_at_size);
    RUN_TEST(test_stream_server_close_ends_channel); RUN_TEST(test_stream_write_lines); RUN_TEST(test_stream_write_overlong_dropped);
    RUN_TEST(test_stream_keeps_read_ahead);
    return UNITY_END();
}
