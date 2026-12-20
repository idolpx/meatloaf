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
#include <cstdio>
#include <cstring>
#include <string>
#include "cast_hap_crypto.h"
#include "cast_bplist.h"
#include "cast_opack.h"
#include "cast_companion_proto.h"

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
    return UNITY_END();
}
