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

#include <unity.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include "cast_hap_crypto.h"
#include "cast_bplist.h"
#include "cast_opack.h"
#include "cast_companion_proto.h"
#include "cast_airplay2_proto.h"
#include "cast_mrp_proto.h"
#include "cast_command.h"

static std::string unhex(const char *h)
{
    std::string o;
    for (size_t i = 0; h[i] && h[i + 1]; i += 2) {
        unsigned v; sscanf(h + i, "%2x", &v); o += (char)v;
    }
    return o;
}
static std::string hex(const std::string &s)
{
    static const char *d = "0123456789abcdef";
    std::string o;
    for (unsigned char c : s) { o += d[c >> 4]; o += d[c & 15]; }
    return o;
}

void setUp() {}
void tearDown() {}

static BValue hidc()
{
    BValue c = BValue::dictionary();
    c.dict.emplace_back("_hBtS", BValue::integer(2));
    c.dict.emplace_back("_hidC", BValue::integer(13));
    BValue d = BValue::dictionary();
    d.dict.emplace_back("_i", BValue::str("_hidC"));
    d.dict.emplace_back("_t", BValue::integer(2));
    d.dict.emplace_back("_c", c);
    d.dict.emplace_back("_x", BValue::integer(4660));
    return d;
}
static const char *PYATV = "e4425f69455f68696443425f740a425f63e2455f684274530aa115425f78313412";

void test_opack_encode_vectors()
{
    TEST_ASSERT_EQUAL_STRING("e4425f69455f68696443425f740a425f63e2455f684274530a455f68696443" "15425f78313412",
                             hex(opackEncode(hidc())).c_str());
    std::string a33(33, 'a');
    TEST_ASSERT_EQUAL_STRING("6121", hex(opackEncode(BValue::str(a33))).substr(0, 4).c_str());
    TEST_ASSERT_EQUAL_STRING("9121", hex(opackEncode(BValue::data(a33))).substr(0, 4).c_str());
}

void test_opack_decode_references()
{
    BValue v;
    TEST_ASSERT_TRUE(opackDecode(unhex(PYATV), v));
    const BValue *c = v.get("_c");
    TEST_ASSERT_NOT_NULL(c);
    TEST_ASSERT_EQUAL_INT64(13, c->get("_hidC")->i);
    TEST_ASSERT_EQUAL_INT64(4660, v.get("_x")->i);

    TEST_ASSERT_TRUE(opackDecode(unhex("d443616263a0312c01a1"), v));
    TEST_ASSERT_EQUAL(4, (int)v.arr.size());
    TEST_ASSERT_EQUAL_STRING("abc", v.arr[0].s.c_str());
    TEST_ASSERT_EQUAL_STRING("abc", v.arr[1].s.c_str());
    TEST_ASSERT_EQUAL_INT64(300, v.arr[2].i);
    TEST_ASSERT_EQUAL_INT64(300, v.arr[3].i);
}

void test_opack_rejects_bad_input()
{
    BValue v;
    const char *vecs[] = {"e4425f69455f68696443425f740a425f63e2455f684274530a455f6869644315425f78313412",
                          PYATV};
    for (const char *h : vecs) {
        std::string s = unhex(h);
        for (size_t n = 0; n < s.size(); n++)
            TEST_ASSERT_FALSE_MESSAGE(opackDecode(s.substr(0, n), v), "prefix accepted");
        TEST_ASSERT_TRUE(opackDecode(s, v));
        TEST_ASSERT_FALSE(opackDecode(s + std::string(1, '\x08'), v)); // trailing
    }
    TEST_ASSERT_FALSE(opackDecode(unhex("d1a0"), v));          // reference past the list
    TEST_ASSERT_FALSE(opackDecode(unhex("d1c1ff"), v));
    std::string deep16, deep17;
    for (int i = 0; i < 15; i++) deep16 += '\xd1';
    deep17 = deep16 + '\xd1';
    TEST_ASSERT_TRUE(opackDecode(deep16 + '\xd0', v));
    TEST_ASSERT_FALSE(opackDecode(deep17 + '\xd0', v));
    TEST_ASSERT_FALSE(opackDecode(unhex("64ffffffff"), v));    // 4 GB string
    TEST_ASSERT_FALSE(opackDecode(unhex("94ffffffffffffffff"), v));
    TEST_ASSERT_FALSE(opackDecode(unhex("3a"), v));            // unknown tag
    TEST_ASSERT_FALSE(opackDecode("", v));
    TEST_ASSERT_FALSE(opackDecode(unhex("e1080a"), v));        // non-string key
    // 5000 values in an endless array
    std::string many = "\xdf";
    many += std::string(5000, '\x09');
    many += '\x03';
    TEST_ASSERT_FALSE(opackDecode(many, v));
    // reference amplification: one 40 KB string referenced many times
    std::string amp = "\xdf";
    amp += "\x62\x40\x9c" + std::string(40000, 'x');
    amp += std::string(3000, '\xa0');
    amp += '\x03';
    TEST_ASSERT_FALSE(opackDecode(amp, v));
}

void test_opack_endless_containers()
{
    BValue a = BValue::array(), d = BValue::dictionary();
    for (int i = 0; i < 16; i++) {
        a.arr.push_back(BValue::integer(i * 100));
        d.dict.emplace_back("k" + std::to_string(i), BValue::str("v" + std::to_string(i)));
    }
    std::string ea = opackEncode(a), ed = opackEncode(d);
    TEST_ASSERT_EQUAL_HEX8(0xdf, (uint8_t)ea[0]);
    TEST_ASSERT_EQUAL_HEX8(0x03, (uint8_t)ea.back());
    TEST_ASSERT_EQUAL_HEX8(0xef, (uint8_t)ed[0]);
    BValue o;
    TEST_ASSERT_TRUE(opackDecode(ea, o));
    TEST_ASSERT_EQUAL(16, (int)o.arr.size());
    TEST_ASSERT_EQUAL_INT64(1500, o.arr[15].i);
    TEST_ASSERT_TRUE(opackDecode(ed, o));
    TEST_ASSERT_EQUAL(16, (int)o.dict.size());
    TEST_ASSERT_EQUAL_STRING("v15", o.get("k15")->s.c_str());
}

static void keys(uint8_t k[32]) { for (int i = 0; i < 32; i++) k[i] = (uint8_t)(i * 7 + 1); }

void test_companion_codec_split_and_merged()
{
    uint8_t k[32]; keys(k);
    CompanionCodec tx, rx1, rx2;
    tx.enableEncryption(k); rx1.enableEncryptionPeer(k); rx2.enableEncryptionPeer(k);
    std::string f1 = tx.seal(CompanionFrame::Opack, "hello"), f2 = tx.seal(CompanionFrame::PVNext, std::string(300, 'z'));
    std::string all = f1 + f2;
    uint8_t t; std::string p;
    int got = 0;
    for (char c : all) {
        TEST_ASSERT_TRUE(rx1.feed((const uint8_t *)&c, 1));
        while (rx1.next(t, p) == CompanionCodec::Next::Frame) {
            if (got == 0) { TEST_ASSERT_EQUAL(8, t); TEST_ASSERT_EQUAL_STRING("hello", p.c_str()); }
            else { TEST_ASSERT_EQUAL(6, t); TEST_ASSERT_EQUAL_STRING(std::string(300, 'z').c_str(), p.c_str()); }
            got++;
        }
    }
    TEST_ASSERT_EQUAL(2, got);
    TEST_ASSERT_TRUE(rx2.feed((const uint8_t *)all.data(), all.size()));
    TEST_ASSERT_TRUE(rx2.next(t, p) == CompanionCodec::Next::Frame);
    TEST_ASSERT_EQUAL_STRING("hello", p.c_str());
    TEST_ASSERT_TRUE(rx2.next(t, p) == CompanionCodec::Next::Frame);
    TEST_ASSERT_EQUAL(300, (int)p.size());
    TEST_ASSERT_TRUE(rx2.next(t, p) == CompanionCodec::Next::None);
    // header is plaintext, length includes the tag
    TEST_ASSERT_EQUAL_HEX8(8, (uint8_t)f1[0]);
    TEST_ASSERT_EQUAL(5 + 16, (int)f1.size() - 4);
}

void test_companion_codec_nonce_layout()
{
    // pyatv: 12-byte little-endian counter, counter in bytes 0-7
    uint8_t k[32]; keys(k);
    CompanionCodec tx;
    tx.enableEncryption(k);
    std::string f = tx.seal(CompanionFrame::Opack, "x");
    uint8_t wk[32], nonce[12] = {0}, tag[16], ct[1];
    hapHkdfSha512(k, 32, "", "ClientEncrypt-main", wk, 32);
    uint8_t h[4] = {8, 0, 0, 17};
    hapSeal(wk, nonce, h, 4, (const uint8_t *)"x", 1, ct, tag);
    TEST_ASSERT_EQUAL_MEMORY(ct, f.data() + 4, 1);
    TEST_ASSERT_EQUAL_MEMORY(tag, f.data() + 5, 16);
    // second frame uses counter 1 at byte 0
    f = tx.seal(CompanionFrame::Opack, "x");
    nonce[0] = 1;
    hapSeal(wk, nonce, h, 4, (const uint8_t *)"x", 1, ct, tag);
    TEST_ASSERT_EQUAL_MEMORY(tag, f.data() + 5, 16);
}

void test_companion_codec_unencrypted_and_empty()
{
    CompanionCodec c;
    std::string f = c.seal(CompanionFrame::PVStart, "abc");
    TEST_ASSERT_EQUAL_STRING("050000" "03" "616263", hex(f).c_str());
    uint8_t k[32]; keys(k);
    c.enableEncryption(k);
    TEST_ASSERT_EQUAL_STRING("08000000", hex(c.seal(CompanionFrame::Opack, "")).c_str());
}

void test_companion_codec_bad_tag_stays_failed()
{
    uint8_t k[32]; keys(k);
    CompanionCodec tx, rx;
    tx.enableEncryption(k); rx.enableEncryptionPeer(k);
    std::string f = tx.seal(CompanionFrame::Opack, "payload");
    f.back() ^= 1;
    uint8_t t; std::string p;
    TEST_ASSERT_TRUE(rx.feed((const uint8_t *)f.data(), f.size()));
    TEST_ASSERT_TRUE(rx.next(t, p) == CompanionCodec::Next::Failed);
    std::string g = tx.seal(CompanionFrame::Opack, "again");
    rx.feed((const uint8_t *)g.data(), g.size());
    TEST_ASSERT_TRUE(rx.next(t, p) == CompanionCodec::Next::Failed);
    TEST_ASSERT_FALSE(rx.feed((const uint8_t *)g.data(), 1));
    // a payload too short to hold a tag
    CompanionCodec r2; r2.enableEncryptionPeer(k);
    uint8_t shortf[] = {8, 0, 0, 3, 1, 2, 3};
    r2.feed(shortf, sizeof shortf);
    TEST_ASSERT_TRUE(r2.next(t, p) == CompanionCodec::Next::Failed);
}

void test_companion_codec_buffer_cap()
{
    CompanionCodec c;
    std::string chunk(1000, 'a');
    // header claims a frame that never completes; keep feeding
    uint8_t hdr[4] = {8, 0, 0xFF, 0xFF};
    TEST_ASSERT_TRUE(c.feed(hdr, 4));
    bool failed = false;
    for (int i = 0; i < 100 && !failed; i++) failed = !c.feed((const uint8_t *)chunk.data(), chunk.size());
    TEST_ASSERT_TRUE(failed);
    uint8_t t; std::string p;
    TEST_ASSERT_TRUE(c.next(t, p) == CompanionCodec::Next::Failed);
    // a declared length over the cap fails at once
    CompanionCodec d;
    uint8_t big[4] = {8, 0x10, 0, 0};
    d.feed(big, 4);
    TEST_ASSERT_TRUE(d.next(t, p) == CompanionCodec::Next::Failed);
}

void test_companion_reply_matching()
{
    BValue content, c;
    std::string err;
    BValue r = BValue::dictionary();
    r.dict.emplace_back("_t", BValue::integer(3));
    r.dict.emplace_back("_x", BValue::integer(7));
    c = BValue::dictionary();
    c.dict.emplace_back("ok", BValue::boolean(true));
    r.dict.emplace_back("_c", c);
    std::string p = opackEncode(r);
    TEST_ASSERT_TRUE(companionReply(p, 7, content, err));
    TEST_ASSERT_TRUE(content.get("ok")->b);
    TEST_ASSERT_EQUAL_STRING("", err.c_str());
    TEST_ASSERT_FALSE(companionReply(p, 8, content, err));

    BValue ev = BValue::dictionary();
    ev.dict.emplace_back("_t", BValue::integer(1));
    ev.dict.emplace_back("_x", BValue::integer(7));
    TEST_ASSERT_FALSE(companionReply(opackEncode(ev), 7, content, err));
    TEST_ASSERT_FALSE(companionReply("garbage", 7, content, err));

    BValue bad = BValue::dictionary();
    bad.dict.emplace_back("_t", BValue::integer(3));
    bad.dict.emplace_back("_x", BValue::integer(9));
    bad.dict.emplace_back("_em", BValue::str("Open URL failed"));
    TEST_ASSERT_TRUE(companionReply(opackEncode(bad), 9, content, err));
    TEST_ASSERT_EQUAL_STRING("Open URL failed", err.c_str());
}

void test_companion_messages()
{
    TEST_ASSERT_EQUAL_STRING("e4425f69455f68696443425f740a425f63e2455f684274530a455f68696443" "15425f78313412",
                             hex(companionRequest("_hidC", companionWake(), 4660)).c_str());
    BValue v;
    std::string tlv("\x06\x01\x01", 3), got;
    TEST_ASSERT_TRUE(opackDecode(companionPairVerify(tlv, true), v));
    TEST_ASSERT_EQUAL_INT64(4, v.get("_auTy")->i);
    TEST_ASSERT_TRUE(companionPairingData(companionPairVerify(tlv, false), got));
    TEST_ASSERT_EQUAL_STRING(tlv.c_str(), got.c_str());
    TEST_ASSERT_NULL(opackDecode(companionPairVerify(tlv, false), v) ? v.get("_auTy") : (const BValue *)1);
    TEST_ASSERT_FALSE(companionPairingData(opackEncode(BValue::integer(1)), got));

    BValue si = companionSystemInfo("cid", "AA:BB:CC:DD:EE:FF");
    TEST_ASSERT_EQUAL_STRING("aabbccddeeff", si.get("_i")->s.c_str());
    TEST_ASSERT_EQUAL_STRING("AA:BB:CC:DD:EE:FF", si.get("_pubID")->s.c_str());
    TEST_ASSERT_EQUAL(BValue::Data, si.get("_idsID")->type);
    TEST_ASSERT_EQUAL_INT64(512, si.get("_cf")->i);
    TEST_ASSERT_EQUAL_STRING("170.18", si.get("_sv")->s.c_str());
    TEST_ASSERT_TRUE(opackDecode(opackEncode(si), v));
    BValue ss = companionSessionStart(77);
    TEST_ASSERT_EQUAL_INT64(77, ss.get("_sid")->i);
    TEST_ASSERT_EQUAL_STRING("com.apple.tvremoteservices", ss.get("_srvT")->s.c_str());
    TEST_ASSERT_EQUAL_STRING("http://x/y", companionLaunch("http://x/y").get("_urlS")->s.c_str());
}

void test_companion_has_app()
{
    BValue apps = BValue::dictionary();
    apps.dict.emplace_back("com.google.ios.youtube", BValue::str("YouTube"));
    TEST_ASSERT_TRUE(companionHasApp(apps, "com.google.ios.youtube"));
    TEST_ASSERT_FALSE(companionHasApp(apps, "com.netflix"));
    TEST_ASSERT_FALSE(companionHasApp(BValue(), "com.netflix"));
}

// --- MRP ---

static const char *TV_AIRPLAY = "com.apple.TVAirPlay";
static const char *TV_YOUTUBE = "com.google.ios.youtube";

static std::string fixture(const char *name)
{
    std::string f = __FILE__;
    f = f.substr(0, f.find_last_of('/')) + "/fixtures/mrp_" + name + ".bin";
    FILE *fp = fopen(f.c_str(), "rb");
    TEST_ASSERT_NOT_NULL_MESSAGE(fp, f.c_str());
    std::string o;
    int c;
    while ((c = fgetc(fp)) != EOF) o += (char)c;
    fclose(fp);
    return o;
}

// A "sync" frame around data that already has its length prefixes.
static std::string frameOf(const std::string &data)
{
    BValue p = BValue::dictionary(), d = BValue::dictionary();
    d.dict.emplace_back("data", BValue::data(data));
    p.dict.emplace_back("params", d);
    std::string body = bplistEncode(p);
    uint32_t n = 32 + body.size();
    std::string h(32, '\0');
    for (int i = 0; i < 4; i++) h[i] = (char)(n >> (24 - 8 * i));
    memcpy(&h[4], "sync", 4);
    memcpy(&h[16], "comm", 4);
    h[27] = 9;
    return h + body;
}
static std::vector<std::string> messages(const std::string &data)
{
    std::string buf = frameOf(data);
    std::vector<std::string> m;
    bool sync; uint64_t seq;
    TEST_ASSERT_TRUE(mrpNextFrame(buf, m, sync, seq) == MrpNext::Frame);
    return m;
}
static void feedFixture(MrpModel &m, const char *name, int64_t now_ms)
{
    std::vector<std::string> v = messages(fixture(name));
    TEST_ASSERT_TRUE(v.size() > 0);
    for (auto &s : v) m.message(s, now_ms);
}

// Protobuf by hand
static std::string pvar(uint64_t v)
{
    std::string o;
    for (; v > 127; v >>= 7) o += (char)(v | 128);
    return o + (char)v;
}
static std::string pint(int f, uint64_t v) { return pvar(f << 3) + pvar(v); }
static std::string pstr(int f, const std::string &s) { return pvar(f << 3 | 2) + pvar(s.size()) + s; }
static std::string pdbl(int f, double d) { return pvar(f << 3 | 1) + std::string((const char *)&d, 8); }
static std::string pflt(int f, float d) { return pvar(f << 3 | 5) + std::string((const char *)&d, 4); }
static std::string path(const char *app, const std::string &player)
{
    return pstr(2, pstr(2, app)) + pstr(3, pstr(1, player));
}
static std::string setClient(const char *app) { return pint(1, 46) + pstr(50, pstr(1, pstr(2, app))); }
static std::string setPlayer(const char *app, const std::string &pl) { return pint(1, 47) + pstr(51, pstr(1, path(app, pl))); }
static std::string setState(const char *app, const std::string &pl, int state, const std::string &queue)
{
    return pint(1, 4) + pstr(9, (queue.empty() ? "" : pstr(3, queue)) + pint(6, state) + pstr(9, path(app, pl)));
}
static std::string item(const char *id, const std::string &meta) { return pstr(1, id) + pstr(2, meta); }

void test_mrp_connect_to_a_playing_tv()
{
    MrpModel m;
    feedFixture(m, "connect_playing", 1000);
    MrpPlaying p = m.playing(1000);
    TEST_ASSERT_EQUAL_STRING(TV_AIRPLAY, p.app.c_str());
    TEST_ASSERT_TRUE(p.state == CastState::Playing);
    TEST_ASSERT_EQUAL_FLOAT(600, p.duration);
    TEST_ASSERT_FLOAT_WITHIN(0.1, 10.5, p.position);
    TEST_ASSERT_TRUE(p.hasItem());
    TEST_ASSERT_FLOAT_WITHIN(0.1, 15.5, m.playing(6000).position);
    TEST_ASSERT_EQUAL_FLOAT(600, m.playing(3600 * 1000).position); // not past the end
}

void test_mrp_youtube_seen_behind_airplay()
{
    MrpModel m;
    feedFixture(m, "connect_playing", 1000);
    MrpPlaying p = m.app(TV_YOUTUBE, 1000);
    TEST_ASSERT_EQUAL_STRING(TV_YOUTUBE, p.app.c_str());
    TEST_ASSERT_TRUE(p.state == CastState::Paused);
    TEST_ASSERT_FALSE(p.hasItem());
    TEST_ASSERT_TRUE(m.app("com.netflix", 1000).state == CastState::Idle);
}

void test_mrp_pause_play_seek()
{
    // local times as they were on the TV's clock, plus a little delay
    MrpModel m;
    feedFixture(m, "connect_playing", 1000);
    feedFixture(m, "paused", 4650);
    MrpPlaying p = m.playing(4650);
    TEST_ASSERT_TRUE(p.state == CastState::Paused);
    TEST_ASSERT_FLOAT_WITHIN(0.1, 13.6, p.position);
    TEST_ASSERT_FLOAT_WITHIN(0.1, 13.6, m.playing(14650).position);
    feedFixture(m, "playing", 6850);
    p = m.playing(6850);
    TEST_ASSERT_TRUE(p.state == CastState::Playing);
    TEST_ASSERT_FLOAT_WITHIN(0.1, 14.2, p.position);
    TEST_ASSERT_FLOAT_WITHIN(0.1, 16.2, m.playing(8850).position);
    feedFixture(m, "seek120", 8860);
    TEST_ASSERT_FLOAT_WITHIN(0.1, 120.5, m.playing(8860).position);
}

void test_mrp_pause_before_its_item_update()
{
    MrpModel m;
    feedFixture(m, "connect_playing", 1000);
    m.message(messages(fixture("paused"))[0], 4130); // the state alone
    TEST_ASSERT_TRUE(m.playing(4130).state == CastState::Paused);
    TEST_ASSERT_FLOAT_WITHIN(0.1, 13.6, m.playing(4130).position);
    TEST_ASSERT_FLOAT_WITHIN(0.1, 13.6, m.playing(14130).position);
    m.message(messages(fixture("playing"))[0], 6330);
    TEST_ASSERT_TRUE(m.playing(6330).state == CastState::Playing);
    TEST_ASSERT_FLOAT_WITHIN(0.1, 13.6, m.playing(6330).position);
    TEST_ASSERT_FLOAT_WITHIN(0.1, 14.6, m.playing(7330).position);

    MrpModel f; // the same resume after a whole pause
    feedFixture(f, "connect_playing", 1000);
    feedFixture(f, "paused", 4650);
    f.message(messages(fixture("playing"))[0], 6330);
    TEST_ASSERT_FLOAT_WITHIN(0.1, 13.6, f.playing(6330).position);
}

void test_mrp_paused_time_is_not_counted()
{
    // TV time is local time + 1000 s. Field 11: right, absent, distant, older than the item.
    for (double t : {0.0, -1.0, 63113904000.0, 5.0}) {
        auto state = [&](int st, int64_t now) {
            double when = t == 0 ? 1000 + now / 1000.0 : t;
            return pint(1, 4) + pstr(9, pint(6, st) + pstr(9, path("a", "p")) + (t == -1 ? "" : pdbl(11, when)));
        };
        MrpModel m;
        std::string it = item("i", pdbl(14, 600) + pdbl(35, 20) + pflt(39, 1) + pdbl(74, 1000));
        m.message(setState("a", "p", 1, pstr(2, it)), 0);
        for (int st : {2, 4}) {
            int64_t t0 = st == 2 ? 10000 : 80000;
            double at = st == 2 ? 30 : 40;
            m.message(state(st, t0), t0);
            TEST_ASSERT_EQUAL_FLOAT(at, m.app("a", t0).position);
            TEST_ASSERT_EQUAL_FLOAT(at, m.app("a", t0 + 60000).position);
            m.message(state(1, t0 + 60000), t0 + 60000);
            TEST_ASSERT_EQUAL_FLOAT(at, m.app("a", t0 + 60000).position);
            TEST_ASSERT_EQUAL_FLOAT(at + 10, m.app("a", t0 + 70000).position);
        }
    }
    MrpModel u; // unknown stays unknown
    u.message(setState("a", "p", 1, pstr(2, item("i", pdbl(74, 1000) + pflt(39, 1)))), 0);
    u.message(setState("a", "p", 2, ""), 5000);
    TEST_ASSERT_EQUAL_FLOAT(-1, u.app("a", 5000).position);
    u.message(setState("a", "p", 1, ""), 6000);
    TEST_ASSERT_EQUAL_FLOAT(-1, u.app("a", 9000).position);
}

void test_mrp_command_result()
{
    MrpModel m;
    feedFixture(m, "result_pause", 0);
    MrpModel::Result r;
    TEST_ASSERT_FALSE(m.takeResult("nope", r));
    TEST_ASSERT_FALSE(r.got);
    TEST_ASSERT_TRUE(m.takeResult("FCEEB82A-2DF6-4B37-B710-E25DCC7AB9A1", r));
    TEST_ASSERT_TRUE(r.got);
    TEST_ASSERT_EQUAL(0, r.error);
    TEST_ASSERT_FALSE(m.takeResult("FCEEB82A-2DF6-4B37-B710-E25DCC7AB9A1", r));
    m.message(pint(1, 2) + pstr(2, "a") + pstr(7, pint(1, 8)), 0);
    m.message(pint(1, 2) + pstr(2, "b") + pstr(7, pint(1, 0) + pint(2, 107)), 0);
    m.message(pint(1, 2) + pstr(2, "c") + pstr(7, pint(1, 1ull << 32)), 0);
    TEST_ASSERT_TRUE(m.takeResult("a", r));
    TEST_ASSERT_EQUAL(8, r.error);
    TEST_ASSERT_TRUE(m.takeResult("b", r));
    TEST_ASSERT_EQUAL(107, r.error);
    TEST_ASSERT_TRUE(m.takeResult("c", r));
    TEST_ASSERT_NOT_EQUAL(0, r.error);
}

void test_mrp_removed_client_is_idle()
{
    MrpModel m;
    feedFixture(m, "connect_playing", 1000);
    m.message(pint(1, 53) + pstr(57, pstr(1, pstr(2, TV_AIRPLAY))), 2000);
    MrpPlaying p = m.playing(2000);
    TEST_ASSERT_TRUE(p.state == CastState::Idle);
    TEST_ASSERT_EQUAL_STRING("", p.app.c_str());
    TEST_ASSERT_FALSE(p.hasItem());
    TEST_ASSERT_TRUE(m.app(TV_AIRPLAY, 2000).state == CastState::Idle);
    TEST_ASSERT_TRUE(m.app(TV_YOUTUBE, 2000).state == CastState::Paused);
}

void test_mrp_live_stream_has_no_duration()
{
    MrpModel m;
    m.message(setClient("live"), 0);
    std::string meta = pstr(1, "News") + pdbl(35, 5) + pflt(39, 1) + pdbl(74, 1000);
    m.message(setState("live", "p", 1, pint(1, 0) + pstr(2, item("i", meta))), 0);
    MrpPlaying p = m.playing(2000);
    TEST_ASSERT_EQUAL_FLOAT(-1, p.duration); // not told
    TEST_ASSERT_EQUAL_FLOAT(7, p.position);
    TEST_ASSERT_TRUE(p.hasItem());
    m.message(setState("live", "p", 1, pstr(2, item("i", meta + pdbl(14, 0)))), 0);
    TEST_ASSERT_EQUAL_FLOAT(0, m.playing(2000).duration);
    TEST_ASSERT_EQUAL_FLOAT(7, m.playing(2000).position);
    m.message(setState("live", "p", 1, pstr(2, item("i", meta + pdbl(14, INFINITY)))), 0);
    TEST_ASSERT_TRUE(std::isinf(m.playing(2000).duration));
    TEST_ASSERT_EQUAL_FLOAT(7, m.playing(2000).position);
    // nonsense numbers are unknown
    m.message(setState("live", "p", 1, pstr(2, item("i", pdbl(14, NAN) + pdbl(35, INFINITY) + pdbl(74, 1000)))), 0);
    TEST_ASSERT_EQUAL_FLOAT(-1, m.playing(2000).duration);
    TEST_ASSERT_EQUAL_FLOAT(-1, m.playing(2000).position);
    m.message(setState("live", "p", 1, pstr(2, item("i", pdbl(14, -3) + pdbl(35, -3) + pflt(39, NAN)))), 0);
    TEST_ASSERT_EQUAL_FLOAT(-1, m.playing(2000).duration);
    TEST_ASSERT_EQUAL_FLOAT(-1, m.playing(2000).position);
    // so are those too big for an int32_t
    m.message(setState("live", "p", 1, pstr(2, item("i", pdbl(14, 2e9) + pdbl(35, 2e9)))), 0);
    TEST_ASSERT_EQUAL_FLOAT(-1, m.playing(2000).duration);
    TEST_ASSERT_EQUAL_FLOAT(-1, m.playing(2000).position);
    m.message(setState("live", "p", 1, pstr(2, item("i", pdbl(35, 5) + pflt(39, 1e30f) + pdbl(74, 1000)))), 0);
    TEST_ASSERT_EQUAL_FLOAT(5, m.playing(2000).position);
}

void test_mrp_states_players_and_items()
{
    MrpModel m;
    TEST_ASSERT_TRUE(m.playing(0).state == CastState::Idle);
    TEST_ASSERT_EQUAL_STRING("", m.playing(0).app.c_str());
    const CastState want[] = {CastState::Idle, CastState::Playing, CastState::Paused,
                              CastState::Idle, CastState::Paused, CastState::Playing, CastState::Idle};
    for (int i = 0; i < 7; i++) {
        m.message(setState("a", "p1", i, ""), 0);
        TEST_ASSERT_TRUE(m.app("a", 0).state == want[i]);
    }
    // none announced: the most recent, then the default player, then the announced one
    m.message(setState("a", "p1", 1, ""), 0);
    m.message(setState("a", "p2", 2, ""), 0);
    TEST_ASSERT_TRUE(m.app("a", 0).state == CastState::Paused);
    m.message(setState("a", "MediaRemote-DefaultPlayer", 3, ""), 0);
    m.message(setState("a", "p2", 2, ""), 0);
    TEST_ASSERT_TRUE(m.app("a", 0).state == CastState::Idle);
    m.message(setPlayer("a", "p1"), 0);
    TEST_ASSERT_TRUE(m.app("a", 0).state == CastState::Playing);
    m.message(setPlayer("a", "p2"), 0);
    TEST_ASSERT_TRUE(m.app("a", 0).state == CastState::Paused);
    m.message(pint(1, 54) + pstr(58, pstr(1, path("a", "p2"))), 0);
    TEST_ASSERT_TRUE(m.app("a", 0).state == CastState::Idle);

    // location picks the item; an update merges by identifier
    std::string q = pint(1, 1) + pstr(2, item("x", pstr(1, "X"))) + pstr(2, item("y", pstr(1, "Y") + pdbl(14, 50)));
    m.message(setState("b", "p", 2, q), 0);
    TEST_ASSERT_EQUAL_STRING("Y", m.app("b", 0).title.c_str());
    auto update = [&](const char *id, const std::string &meta) {
        m.message(pint(1, 56) + pstr(60, pstr(1, item(id, meta)) + pstr(2, path("b", "p"))), 0);
    };
    update("x", pstr(1, "no"));
    update("y", pdbl(35, 4));
    MrpPlaying p = m.app("b", 0);
    TEST_ASSERT_EQUAL_STRING("Y", p.title.c_str());
    TEST_ASSERT_EQUAL_FLOAT(50, p.duration);
    TEST_ASSERT_EQUAL_FLOAT(4, p.position);
    m.message(setState("b", "p", 2, pint(1, 9) + pstr(2, item("x", pstr(1, "X")))), 0);
    TEST_ASSERT_FALSE(m.app("b", 0).hasItem());

    // a long title is cut between characters: 255 bytes, then a 2-byte one
    m.message(setState("b", "p", 2, pstr(2, item("x", pstr(1, std::string(255, 'a') + "\xC3\xA9z")))), 0);
    TEST_ASSERT_EQUAL(255, (int)m.app("b", 0).title.size());

    // 16 players: the one longest without news goes
    MrpModel n;
    for (int i = 0; i < 16; i++) n.message(setState(("c" + std::to_string(i)).c_str(), "p", 1, ""), 0);
    n.message(setState("c0", "p", 1, ""), 0);
    n.message(setState("new", "p", 1, ""), 0);
    TEST_ASSERT_TRUE(n.app("c0", 0).state == CastState::Playing);
    TEST_ASSERT_TRUE(n.app("c1", 0).state == CastState::Idle);
    TEST_ASSERT_TRUE(n.app("c2", 0).state == CastState::Playing);
    TEST_ASSERT_TRUE(n.app("new", 0).state == CastState::Playing);
    n.message(pint(1, 54) + pstr(58, pstr(1, path("unknown", "p"))), 0); // costs nobody their place
    TEST_ASSERT_TRUE(n.app("c2", 0).state == CastState::Playing);
}

void test_mrp_clock_ignores_distant_dates()
{
    MrpModel m;
    m.message(setState("a", "p", 1, pstr(2, item("i", pdbl(14, 600) + pdbl(35, 1) + pflt(39, 1) + pdbl(74, 1000)))), 0);
    for (double t : {-63114076800.0, 63113904000.0, 1e300, (double)INFINITY, (double)NAN})
        m.message(pint(1, 105) + pstr(87, pdbl(1, t)), 0);
    TEST_ASSERT_EQUAL_FLOAT(3, m.app("a", 2000).position);
}

void test_mrp_builders_wire_bytes()
{
    // pyatv's own encoding, without its errorCode 0
    TEST_ASSERT_EQUAL_STRING(
        "080f12024944aa05024944a201640a0343494412084d6561746c6f61661a066950686f6e65220531384738322a12636f6d2e"
        "6170706c652e545652656d6f746532063334342e32383801406c480150016211636f6d2e6170706c652e54564d7573696368"
        "0170017801880102a80101b00101",
        hex(mrpDeviceInfo("CID", "ID")).c_str());
    TEST_ASSERT_EQUAL_STRING("081012024944aa05024944aa010a08011000180020002800", hex(mrpUpdatesConfig("ID")).c_str());
    TEST_ASSERT_EQUAL_STRING("0826d202020802", hex(mrpConnected()).c_str());
    TEST_ASSERT_EQUAL_STRING("080112024944aa05024944320d082d1209490000000000005e40",
                             hex(mrpCommand(MrpCommand::SeekTo, "ID", 120)).c_str());
    TEST_ASSERT_EQUAL_STRING("080112024944aa0502494432020802", hex(mrpCommand(MrpCommand::Pause, "ID")).c_str());
}

void test_mrp_frames_split_and_merged()
{
    std::string msg = mrpCommand(MrpCommand::Pause, std::string(200, 'i')); // 2-byte length
    std::string f = mrpFrame(msg, 0x100000002ull);
    TEST_ASSERT_EQUAL((int)f.size(), (uint8_t)f[2] * 256 + (uint8_t)f[3]);
    TEST_ASSERT_EQUAL_STRING("73796e630000000000000000" "636f6d6d" "0000000100000002" "00000000", hex(f.substr(4, 28)).c_str());
    std::string rep = mrpFrameReply(7);
    TEST_ASSERT_EQUAL_STRING("00000020" "72706c790000000000000000" "00000000" "0000000000000007" "00000000", hex(rep).c_str());

    std::string all = f + rep + frameOf(fixture("connect_playing")), buf;
    std::vector<std::string> m;
    bool sync = false; uint64_t seq = 0;
    int got = 0;
    for (char c : all) {
        buf += c;
        while (mrpNextFrame(buf, m, sync, seq) == MrpNext::Frame) {
            if (got == 0) {
                TEST_ASSERT_TRUE(sync);
                TEST_ASSERT_TRUE(seq == 0x100000002ull);
                TEST_ASSERT_EQUAL(1, (int)m.size());
                TEST_ASSERT_EQUAL_STRING(hex(msg).c_str(), hex(m[0]).c_str());
            } else if (got == 1) {
                TEST_ASSERT_FALSE(sync);
                TEST_ASSERT_TRUE(seq == 7);
                TEST_ASSERT_EQUAL(0, (int)m.size());
            } else
                TEST_ASSERT_EQUAL(10, (int)m.size());
            got++;
        }
    }
    TEST_ASSERT_EQUAL(3, got);
    TEST_ASSERT_EQUAL(0, (int)buf.size());
    buf = all;
    for (int i = 0; i < 3; i++) TEST_ASSERT_TRUE(mrpNextFrame(buf, m, sync, seq) == MrpNext::Frame);
    TEST_ASSERT_TRUE(mrpNextFrame(buf, m, sync, seq) == MrpNext::None);
    // a lone message without a length
    m = messages(msg);
    TEST_ASSERT_EQUAL(1, (int)m.size());
    TEST_ASSERT_TRUE(m[0] == msg);
}

void test_mrp_frame_too_big_fails()
{
    std::vector<std::string> m;
    bool sync; uint64_t seq;
    for (const char *h : {"00010001", "0000001f", "00000000", "ffffffff"}) {
        std::string buf = unhex(h);
        TEST_ASSERT_TRUE(mrpNextFrame(buf, m, sync, seq) == MrpNext::Failed);
        TEST_ASSERT_TRUE(mrpNextFrame(buf, m, sync, seq) == MrpNext::Failed);
    }
    std::string buf = unhex("00010000");
    TEST_ASSERT_TRUE(mrpNextFrame(buf, m, sync, seq) == MrpNext::None);
    buf = unhex("00010000") + std::string(65532, '\0');
    TEST_ASSERT_TRUE(mrpNextFrame(buf, m, sync, seq) == MrpNext::Frame);
    TEST_ASSERT_EQUAL(0, (int)m.size());
}

void test_mrp_survives_damage()
{
    const std::string good = fixture("connect_playing");
    auto run = [](std::string frame) {
        std::vector<std::string> v;
        bool sync; uint64_t seq;
        MrpModel m;
        if (mrpNextFrame(frame, v, sync, seq) == MrpNext::Frame)
            for (auto &s : v) m.message(s, 1000);
        MrpPlaying p = m.playing(2000), y = m.app(TV_YOUTUBE, 2000);
        TEST_ASSERT_FALSE(std::isnan(p.position) || std::isinf(p.position) || std::isnan(p.duration));
        TEST_ASSERT_FALSE(std::isnan(y.position) || std::isinf(y.position) || std::isnan(y.duration));
    };
    for (size_t n = 0; n < good.size(); n++) run(frameOf(good.substr(0, n)));
    for (size_t i = 0; i < good.size(); i++)
        for (uint8_t x : {0x01, 0x80, 0xff}) {
            std::string bad = good;
            bad[i] ^= x;
            run(frameOf(bad));
        }
    const std::string frame = frameOf(good);
    for (size_t i = 0; i < frame.size(); i++) {
        std::string bad = frame;
        bad[i] ^= 0xff;
        run(bad);
    }
    // Each message alone, so its end is the end of the buffer
    MrpModel m;
    for (auto &s : messages(good))
        for (size_t n = 0; n < s.size(); n++) m.message(s.substr(0, n), 1000);
    m.message(pint(1, 105) + std::string(11, '\xff'), 0);                        // endless varint
    m.message(pint(1, 105) + pvar(87 << 3 | 2) + pvar(0xffffffffffffffffull), 0); // length past 2^32
}

void test_setup_remote_bodies()
{
    BValue v;
    TEST_ASSERT_TRUE(bplistDecode(airplay2SetupRemoteBody("AA:BB:CC:DD:EE:FF", "SESS"), v));
    TEST_ASSERT_TRUE(v.get("isRemoteControlOnly")->b);
    TEST_ASSERT_EQUAL_STRING("None", v.get("timingProtocol")->s.c_str());
    TEST_ASSERT_NULL(v.get("timingPort"));
    TEST_ASSERT_EQUAL_STRING("SESS", v.get("sessionUUID")->s.c_str());
    TEST_ASSERT_EQUAL_STRING("AA:BB:CC:DD:EE:FF", v.get("deviceID")->s.c_str());
    TEST_ASSERT_EQUAL_STRING("AA:BB:CC:DD:EE:FF", v.get("macAddress")->s.c_str());
    TEST_ASSERT_EQUAL_STRING("Meatloaf", v.get("name")->s.c_str());

    TEST_ASSERT_TRUE(bplistDecode(airplay2SetupDataStreamBody("CHAN", "CLI", 0x7000000000000001), v));
    TEST_ASSERT_EQUAL(1, (int)v.get("streams")->arr.size());
    const BValue &s = v.get("streams")->arr[0];
    TEST_ASSERT_EQUAL_INT64(130, s.get("type")->i);
    TEST_ASSERT_EQUAL_INT64(2, s.get("controlType")->i);
    TEST_ASSERT_TRUE(s.get("wantsDedicatedSocket")->b);
    TEST_ASSERT_EQUAL_INT64(0x7000000000000001, s.get("seed")->i);
    TEST_ASSERT_EQUAL_STRING("CHAN", s.get("channelID")->s.c_str());
    TEST_ASSERT_EQUAL_STRING("CLI", s.get("clientUUID")->s.c_str());
    TEST_ASSERT_EQUAL_STRING("1910A70F-DBC0-4242-AF95-115DB30604E1", s.get("clientTypeUUID")->s.c_str());
}

static MrpPlaying mk(const char *app, const char *title, CastState st, double pos, double dur)
{
    MrpPlaying p; p.app = app; p.title = title; p.state = st; p.position = pos; p.duration = dur;
    return p;
}
static const char *YT = "com.google.ios.youtube";

void test_watch_waits_for_a_profile()
{
    YouTubeWatch w;
    w.begin(MrpPlaying(), 0);
    MrpPlaying idle = mk(YT, "", CastState::Idle, -1, -1);
    CastStatus s = w.status(&idle, 60000);
    TEST_ASSERT_EQUAL((int)CastState::Buffering, (int)s.state);
    TEST_ASSERT_EQUAL_STRING("pick a profile on the tv", s.source.c_str());
    TEST_ASSERT_EQUAL_INT32(-1, s.position);
    TEST_ASSERT_EQUAL_INT32(-1, s.duration);
    TEST_ASSERT_TRUE(w.active());
    s = w.status(&idle, 300000);
    TEST_ASSERT_EQUAL((int)CastState::Idle, (int)s.state);
    TEST_ASSERT_FALSE(w.active());
}

void test_watch_reports_the_video()
{
    YouTubeWatch w;
    w.begin(MrpPlaying(), 0);
    MrpPlaying p = mk(YT, "Rick", CastState::Playing, 12.9, 212.5);
    CastStatus s = w.status(&p, 1000);
    TEST_ASSERT_EQUAL((int)CastState::Playing, (int)s.state);
    TEST_ASSERT_EQUAL_STRING("Rick", s.source.c_str());
    TEST_ASSERT_EQUAL_INT32(12, s.position);
    TEST_ASSERT_EQUAL_INT32(212, s.duration);
    p.state = CastState::Paused;
    TEST_ASSERT_EQUAL((int)CastState::Paused, (int)w.status(&p, 2000).state);
    MrpPlaying stopped = mk(YT, "", CastState::Idle, -1, -1);
    s = w.status(&stopped, 3000);
    TEST_ASSERT_EQUAL((int)CastState::Idle, (int)s.state);
    TEST_ASSERT_TRUE(s.source.empty());
    TEST_ASSERT_TRUE(w.active());
    // long after the video was seen, no 300 s limit
    TEST_ASSERT_EQUAL((int)CastState::Idle, (int)w.status(&stopped, 900000).state);
    TEST_ASSERT_TRUE(w.active());
}

void test_watch_waits_while_the_app_loads()
{
    YouTubeWatch w;
    w.begin(MrpPlaying(), 0);
    MrpPlaying p = mk(YT, "", CastState::Paused, 0, 634); // an app that was closed says this first
    CastStatus s = w.status(&p, 1000);
    TEST_ASSERT_EQUAL((int)CastState::Buffering, (int)s.state);
    TEST_ASSERT_EQUAL_STRING("pick a profile on the tv", s.source.c_str());
    p.state = CastState::Playing; // the title comes a second later
    TEST_ASSERT_EQUAL((int)CastState::Playing, (int)w.status(&p, 2000).state);
    p.state = CastState::Paused;
    TEST_ASSERT_EQUAL((int)CastState::Paused, (int)w.status(&p, 3000).state);
}

void test_mrp_youtube_playing()
{
    MrpModel m;
    std::vector<std::string> v = messages(fixture("youtube_playing"));
    TEST_ASSERT_EQUAL(2, v.size());
    m.message(v[0], 1000); // no title yet
    MrpPlaying p = m.app(YT, 1000);
    TEST_ASSERT_EQUAL((int)CastState::Playing, (int)p.state);
    TEST_ASSERT_TRUE(p.title.empty());
    TEST_ASSERT_FLOAT_WITHIN(0.01, 634.59, p.duration);
    m.message(v[1], 2049); // the new queue alone, without a state
    p = m.app(YT, 2049);
    TEST_ASSERT_EQUAL((int)CastState::Playing, (int)p.state);
    TEST_ASSERT_EQUAL_STRING("Big Buck Bunny 60fps 4K - Official Blender Foundation Short Film", p.title.c_str());
    TEST_ASSERT_FLOAT_WITHIN(0.01, 634.59, p.duration);
    TEST_ASSERT_FLOAT_WITHIN(0.1, 10.8, m.app(YT, 12049).position);
}

void test_watch_rate_zero_is_buffering()
{
    MrpModel m;
    auto update = [&](const std::string &meta) {
        m.message(pint(1, 56) + pstr(60, pstr(1, item("i", meta)) + pstr(2, path(YT, "p"))), 1000);
    };
    m.message(setState(YT, "p", 1, pstr(2, item("i", pstr(1, "Rick") + pdbl(14, 212) + pdbl(35, 12) +
                                                       pflt(39, 0) + pdbl(74, 1000)))), 1000);
    YouTubeWatch w;
    w.begin(MrpPlaying(), 0);
    MrpPlaying p = m.app(YT, 5000);
    TEST_ASSERT_EQUAL((int)CastState::Playing, (int)p.state); // the model keeps playing
    CastStatus s = w.status(&p, 5000);
    TEST_ASSERT_EQUAL((int)CastState::Buffering, (int)s.state);
    TEST_ASSERT_EQUAL_STRING("Rick", s.source.c_str());
    TEST_ASSERT_EQUAL_INT32(12, s.position);
    TEST_ASSERT_EQUAL_INT32(212, s.duration);
    TEST_ASSERT_TRUE(w.seen());
    std::string err;
    TEST_ASSERT_EQUAL_INT32(42, mrpSeekTarget(p, YT, 30, true, err));

    update(pdbl(35, 12)); // an update without a rate keeps it
    p = m.app(YT, 6000);
    TEST_ASSERT_EQUAL((int)CastState::Buffering, (int)w.status(&p, 6000).state);
    update(pflt(39, 1));
    p = m.app(YT, 7000);
    TEST_ASSERT_EQUAL((int)CastState::Playing, (int)w.status(&p, 7000).state);

    m.message(setState(YT, "p", 2, ""), 8000); // paused with rate 0 stays paused
    update(pflt(39, 0));
    p = m.app(YT, 8000);
    TEST_ASSERT_TRUE(p.rate_zero);
    TEST_ASSERT_EQUAL((int)CastState::Paused, (int)w.status(&p, 8000).state);
}

void test_watch_unreported_rate_is_playing()
{
    MrpModel m;
    YouTubeWatch w;
    w.begin(MrpPlaying(), 0);
    const std::string meta = pstr(1, "Rick") + pdbl(14, 212) + pdbl(35, 12) + pdbl(74, 1000);
    m.message(setState(YT, "p", 1, pstr(2, item("i", meta + pflt(39, 0)))), 1000);
    m.message(setState(YT, "p", 1, pstr(2, item("j", meta))), 2000); // a new queue without a rate
    MrpPlaying p = m.app(YT, 2000);
    TEST_ASSERT_FALSE(p.rate_zero);
    TEST_ASSERT_EQUAL((int)CastState::Playing, (int)w.status(&p, 2000).state);
    m.message(setState(YT, "p", 1, pstr(2, item("k", meta + pflt(39, NAN)))), 3000);
    p = m.app(YT, 3000);
    TEST_ASSERT_FALSE(p.rate_zero);
    TEST_ASSERT_EQUAL((int)CastState::Playing, (int)w.status(&p, 3000).state);

    MrpModel tv; // the captured YouTube playback
    feedFixture(tv, "youtube_playing", 1000);
    p = tv.app(YT, 1000);
    TEST_ASSERT_FALSE(p.rate_zero);
    TEST_ASSERT_EQUAL((int)CastState::Playing, (int)w.status(&p, 4000).state);
}

void test_watch_live_has_no_times()
{
    YouTubeWatch w;
    w.begin(MrpPlaying(), 0);
    MrpPlaying p = mk(YT, "Live", CastState::Playing, 30, INFINITY);
    CastStatus s = w.status(&p, 1000);
    TEST_ASSERT_EQUAL_INT32(30, s.position);
    TEST_ASSERT_EQUAL_INT32(-1, s.duration);
    p.duration = 0;
    TEST_ASSERT_EQUAL_INT32(-1, w.status(&p, 2000).duration);
    p.position = -1;
    TEST_ASSERT_EQUAL_INT32(-1, w.status(&p, 3000).position);
}

void test_watch_ignores_the_old_video()
{
    MrpPlaying before = mk(YT, "Old", CastState::Playing, 100, 500);
    YouTubeWatch w;
    w.begin(before, 0);
    MrpPlaying same = mk(YT, "Old", CastState::Playing, 101, 500);
    CastStatus s = w.status(&same, 1000);
    TEST_ASSERT_EQUAL((int)CastState::Buffering, (int)s.state);
    MrpPlaying nw = mk(YT, "New", CastState::Playing, 0, 300);
    s = w.status(&nw, 1500);
    TEST_ASSERT_EQUAL_STRING("New", s.source.c_str());

    YouTubeWatch w2;
    w2.begin(before, 0);
    MrpPlaying again = mk(YT, "Old", CastState::Playing, 2, 500);
    TEST_ASSERT_EQUAL((int)CastState::Playing, (int)w2.status(&again, 1000).state);

    YouTubeWatch w3;
    w3.begin(before, 0);
    TEST_ASSERT_EQUAL((int)CastState::Buffering, (int)w3.status(&same, 4999).state);
    s = w3.status(&same, 5000);
    TEST_ASSERT_EQUAL((int)CastState::Playing, (int)s.state);
    TEST_ASSERT_EQUAL_STRING("Old", s.source.c_str());
}

void test_watch_without_mrp()
{
    YouTubeWatch w;
    w.begin(MrpPlaying(), 0);
    CastStatus s = w.status(nullptr, 1000);
    TEST_ASSERT_EQUAL((int)CastState::Buffering, (int)s.state);
    TEST_ASSERT_EQUAL_STRING("no status from the tv", s.source.c_str());
    TEST_ASSERT_TRUE(w.active());
    w.end();
    TEST_ASSERT_FALSE(w.active());
}

// A lost connection says nothing about the video, so it never reads as idle.
void test_watch_lost_connection_is_not_idle()
{
    YouTubeWatch w;
    w.begin(MrpPlaying(), 0);
    TEST_ASSERT_FALSE(w.seen());
    CastStatus s = w.status(nullptr, 300000);
    TEST_ASSERT_EQUAL((int)CastState::Buffering, (int)s.state);
    TEST_ASSERT_EQUAL_STRING("no status from the tv", s.source.c_str());
    TEST_ASSERT_TRUE(w.active());
    TEST_ASSERT_FALSE(w.seen());

    MrpPlaying p = mk(YT, "Rick", CastState::Playing, 12, 212);
    w.status(&p, 301000);
    TEST_ASSERT_TRUE(w.seen());
    s = w.status(nullptr, 302000);
    TEST_ASSERT_EQUAL((int)CastState::Buffering, (int)s.state);
    TEST_ASSERT_EQUAL_STRING("no status from the tv", s.source.c_str());
    TEST_ASSERT_EQUAL_INT32(-1, s.position);
    TEST_ASSERT_EQUAL_INT32(-1, s.duration);
    TEST_ASSERT_TRUE(w.seen());
    s = w.status(&p, 303000);
    TEST_ASSERT_EQUAL((int)CastState::Playing, (int)s.state);
    TEST_ASSERT_EQUAL_STRING("Rick", s.source.c_str());

    w.begin(MrpPlaying(), 304000);
    TEST_ASSERT_FALSE(w.seen());
}

void test_watch_title_is_one_line()
{
    YouTubeWatch w;
    w.begin(MrpPlaying(), 0);
    std::string t = "a\"b\r";
    for (int i = 0; i < 25; i++) t += "\xF0\x9F\x8E\xB5";
    MrpPlaying p = mk(YT, t.c_str(), CastState::Playing, 1, 10);
    std::string line = castFormatStatus(w.status(&p, 1000));
    TEST_ASSERT_TRUE(line.size() <= 88);
    TEST_ASSERT_EQUAL(line.size() - 1, line.find('\r'));
}

void test_seek_target()
{
    std::string err;
    MrpPlaying p = mk(YT, "V", CastState::Playing, 20, 600);
    TEST_ASSERT_EQUAL_INT32(300, mrpSeekTarget(p, YT, 300, false, err));
    TEST_ASSERT_EQUAL_INT32(0, mrpSeekTarget(p, YT, -50, true, err));
    TEST_ASSERT_EQUAL_INT32(30, mrpSeekTarget(p, YT, 10, true, err));
    TEST_ASSERT_EQUAL_INT32(600, mrpSeekTarget(p, YT, 9999, false, err));
    TEST_ASSERT_EQUAL_INT32(600, mrpSeekTarget(p, YT, INT32_MAX, true, err));
    TEST_ASSERT_EQUAL_INT32(0, mrpSeekTarget(p, YT, INT32_MIN, true, err));
    TEST_ASSERT_EQUAL_INT32(0, mrpSeekTarget(p, YT, INT32_MIN, false, err));
    TEST_ASSERT_EQUAL_INT32(600, mrpSeekTarget(p, YT, INT32_MAX, false, err));
    p.state = CastState::Paused;
    TEST_ASSERT_EQUAL_INT32(5, mrpSeekTarget(p, YT, 5, false, err));
    p.duration = -1;
    TEST_ASSERT_EQUAL_INT32(-1, mrpSeekTarget(p, YT, 5, false, err));
    TEST_ASSERT_EQUAL_STRING("cannot seek this stream", err.c_str());
    p.duration = 0;
    err.clear();
    TEST_ASSERT_EQUAL_INT32(-1, mrpSeekTarget(p, YT, 5, false, err));
    TEST_ASSERT_EQUAL_STRING("cannot seek this stream", err.c_str());
    p.duration = INFINITY;
    err.clear();
    TEST_ASSERT_EQUAL_INT32(-1, mrpSeekTarget(p, YT, 5, false, err));
    TEST_ASSERT_EQUAL_STRING("cannot seek this stream", err.c_str());
    p.duration = 600; p.position = -1;
    err.clear();
    TEST_ASSERT_EQUAL_INT32(-1, mrpSeekTarget(p, YT, 5, true, err));
    TEST_ASSERT_EQUAL_STRING("cannot seek this stream", err.c_str());
    TEST_ASSERT_EQUAL_INT32(5, mrpSeekTarget(p, YT, 5, false, err));
    // A live AirPlay stream has no title and no length: it is playing, not missing.
    MrpPlaying live = mk("com.apple.TVAirPlay", "", CastState::Playing, 13, -1);
    err.clear();
    TEST_ASSERT_EQUAL_INT32(-1, mrpSeekTarget(live, "com.apple.TVAirPlay", 5, true, err));
    TEST_ASSERT_EQUAL_STRING("cannot seek this stream", err.c_str());
    MrpPlaying idle = mk(YT, "", CastState::Idle, -1, -1);
    err.clear();
    TEST_ASSERT_EQUAL_INT32(-1, mrpSeekTarget(idle, YT, 5, false, err));
    TEST_ASSERT_EQUAL_STRING("nothing playing", err.c_str());
    MrpPlaying nf = mk("com.netflix.Netflix", "X", CastState::Playing, 1, 100);
    err.clear();
    TEST_ASSERT_EQUAL_INT32(-1, mrpSeekTarget(nf, YT, 5, false, err));
    TEST_ASSERT_EQUAL_STRING("nothing playing", err.c_str());
    // At the profile picker or still loading: paused, no title, no duration.
    MrpPlaying pick = mk(YT, "", CastState::Paused, -1, -1);
    err.clear();
    TEST_ASSERT_EQUAL_INT32(-1, mrpSeekTarget(pick, YT, 5, false, err));
    TEST_ASSERT_EQUAL_STRING("nothing playing", err.c_str());
}

void test_watch_late_first_status()
{
    YouTubeWatch w;
    w.begin(MrpPlaying(), 0);
    MrpPlaying idle = mk(YT, "", CastState::Idle, -1, -1);
    TEST_ASSERT_EQUAL((int)CastState::Buffering, (int)w.status(&idle, 299999).state);
    TEST_ASSERT_TRUE(w.active());

    YouTubeWatch late;
    late.begin(MrpPlaying(), 0);
    MrpPlaying p = mk(YT, "Rick", CastState::Playing, 5, 200);
    CastStatus s = late.status(&p, 400000);
    TEST_ASSERT_EQUAL((int)CastState::Playing, (int)s.state);
    TEST_ASSERT_EQUAL_STRING("Rick", s.source.c_str());
    TEST_ASSERT_TRUE(late.active());

    // an old video that was paused is ignored too
    YouTubeWatch w2;
    MrpPlaying old = mk(YT, "Old", CastState::Paused, 100, 500);
    w2.begin(old, 0);
    TEST_ASSERT_EQUAL((int)CastState::Buffering, (int)w2.status(&old, 1000).state);
}

void test_seek_twice_adds_up()
{
    // TV time is local time + 1000 s; the TV reports a seek about 1.3 s late, or never.
    MrpModel m;
    m.message(setClient("a"), 0);
    m.message(setState("a", "p", 1, pstr(2, item("i", pdbl(14, 600) + pdbl(35, 100) + pflt(39, 1) + pdbl(74, 1000)))), 0);
    std::string err;
    int32_t t = mrpSeekTarget(m.playing(0), "a", 30, true, err);
    TEST_ASSERT_EQUAL_INT32(130, t);
    m.seeked(t, 0);
    TEST_ASSERT_FLOAT_WITHIN(0.01, 130, m.playing(0).position);
    TEST_ASSERT_FLOAT_WITHIN(0.01, 130.5, m.playing(500).position);
    t = mrpSeekTarget(m.playing(500), "a", 30, true, err);
    TEST_ASSERT_EQUAL_INT32(160, t);
    m.seeked(t, 500);
    TEST_ASSERT_FLOAT_WITHIN(0.01, 161, m.app("a", 1500).position);
    // nothing reported for 3 s: the model's own time again
    TEST_ASSERT_FLOAT_WITHIN(0.01, 162.9, m.app("a", 3400).position);
    TEST_ASSERT_FLOAT_WITHIN(0.01, 103.6, m.playing(3600).position);

    // the next reported position ends it at once
    m.seeked(300, 4000);
    TEST_ASSERT_FLOAT_WITHIN(0.01, 300, m.playing(4000).position);
    m.message(pint(1, 56) + pstr(60, pstr(1, item("i", pdbl(35, 250) + pdbl(74, 1004.1))) + pstr(2, path("a", "p"))), 4100);
    TEST_ASSERT_FLOAT_WITHIN(0.01, 250, m.playing(4100).position);

    // paused, the target does not run on
    m.message(setState("a", "p", 2, ""), 5000);
    m.seeked(40, 5000);
    TEST_ASSERT_FLOAT_WITHIN(0.01, 40, m.playing(6000).position);
    TEST_ASSERT_TRUE(m.playing(6000).state == CastState::Paused);
    // a seek for another app's player changes nothing there
    TEST_ASSERT_FLOAT_WITHIN(0.01, -1, m.app("b", 6000).position);
}

static std::string update(const char *app, double elapsed, double stamp)
{
    std::string meta = pdbl(35, elapsed) + (stamp < 0 ? "" : pdbl(74, stamp));
    return pint(1, 56) + pstr(60, pstr(1, item("i", meta)) + pstr(2, path(app, "p")));
}

void test_stale_position_keeps_the_seek()
{
    // TV time is local time + 1000 s
    MrpModel m;
    m.message(setClient("a"), 0);
    m.message(setState("a", "p", 1, pstr(2, item("i", pdbl(14, 600) + pdbl(35, 100) + pflt(39, 1) + pdbl(74, 1000)))), 0);
    m.seeked(130, 1000);
    m.message(update("a", 100.8, 1000.8), 1200); // stamped before the seek
    TEST_ASSERT_FLOAT_WITHIN(0.01, 130.2, m.playing(1200).position);
    m.message(update("a", 130.9, 1001.9), 1900); // the seek's own report
    TEST_ASSERT_FLOAT_WITHIN(0.01, 131, m.playing(2000).position);
    m.seeked(200, 3000);
    m.message(update("a", 133, -1), 3100); // no stamp: taken as new
    TEST_ASSERT_TRUE(m.playing(3100).position < 150);

    // capped at the duration while held
    m.seeked(599, 4000);
    TEST_ASSERT_FLOAT_WITHIN(0.01, 600, m.playing(6000).position);
    // a new queue drops it
    m.seeked(50, 7000);
    m.message(setState("a", "p", 1, pstr(2, item("j", pdbl(14, 300) + pdbl(35, 10) + pflt(39, 1) + pdbl(74, 1007)))), 7000);
    TEST_ASSERT_FLOAT_WITHIN(0.01, 10, m.playing(7000).position);
}

void test_seeked_without_item_or_position()
{
    MrpModel m;
    m.seeked(10, 0); // nothing known at all
    m.message(setClient("a"), 0);
    m.message(setState("a", "p", 1, ""), 0); // no item
    m.seeked(10, 0);
    TEST_ASSERT_FLOAT_WITHIN(0.01, -1, m.playing(0).position);
    m.message(setState("a", "p", 1, pstr(2, item("i", pdbl(14, 600) + pdbl(35, 100) + pflt(39, 1) + pdbl(74, 1000)))), 0);
    m.seeked(-5, 0);
    TEST_ASSERT_FLOAT_WITHIN(0.01, 100, m.playing(0).position);
    m.seeked(NAN, 0);
    TEST_ASSERT_FLOAT_WITHIN(0.01, 100, m.playing(0).position);
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_opack_encode_vectors);
    RUN_TEST(test_opack_decode_references);
    RUN_TEST(test_opack_rejects_bad_input);
    RUN_TEST(test_opack_endless_containers);
    RUN_TEST(test_companion_codec_split_and_merged);
    RUN_TEST(test_companion_codec_nonce_layout);
    RUN_TEST(test_companion_codec_unencrypted_and_empty);
    RUN_TEST(test_companion_codec_bad_tag_stays_failed);
    RUN_TEST(test_companion_codec_buffer_cap);
    RUN_TEST(test_companion_reply_matching);
    RUN_TEST(test_companion_messages);
    RUN_TEST(test_companion_has_app);
    RUN_TEST(test_mrp_connect_to_a_playing_tv);
    RUN_TEST(test_mrp_youtube_seen_behind_airplay);
    RUN_TEST(test_mrp_pause_play_seek);
    RUN_TEST(test_mrp_pause_before_its_item_update);
    RUN_TEST(test_mrp_paused_time_is_not_counted);
    RUN_TEST(test_mrp_command_result);
    RUN_TEST(test_mrp_removed_client_is_idle);
    RUN_TEST(test_mrp_live_stream_has_no_duration);
    RUN_TEST(test_mrp_states_players_and_items);
    RUN_TEST(test_mrp_clock_ignores_distant_dates);
    RUN_TEST(test_mrp_builders_wire_bytes);
    RUN_TEST(test_mrp_frames_split_and_merged);
    RUN_TEST(test_mrp_frame_too_big_fails);
    RUN_TEST(test_mrp_survives_damage);
    RUN_TEST(test_setup_remote_bodies);
    RUN_TEST(test_watch_waits_for_a_profile);
    RUN_TEST(test_watch_reports_the_video);
    RUN_TEST(test_watch_live_has_no_times);
    RUN_TEST(test_watch_waits_while_the_app_loads);
    RUN_TEST(test_mrp_youtube_playing);
    RUN_TEST(test_watch_rate_zero_is_buffering);
    RUN_TEST(test_watch_unreported_rate_is_playing);
    RUN_TEST(test_watch_ignores_the_old_video);
    RUN_TEST(test_watch_without_mrp);
    RUN_TEST(test_watch_lost_connection_is_not_idle);
    RUN_TEST(test_watch_title_is_one_line);
    RUN_TEST(test_seek_target);
    RUN_TEST(test_watch_late_first_status);
    RUN_TEST(test_seek_twice_adds_up);
    RUN_TEST(test_stale_position_keeps_the_seek);
    RUN_TEST(test_seeked_without_item_or_position);
    return UNITY_END();
}
