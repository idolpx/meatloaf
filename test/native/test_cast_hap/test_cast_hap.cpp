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

#include <cerrno>
#include <unity.h>
#include <cstdio>
#include <cstring>
#include <string>
#include "cast_hap_crypto.h"
#include "cast_hap_srp.h"
#include "cast_hap.h"
#include "cast_bplist.h"
#include "cast_airplay2_proto.h"
#include "cast_airplay2_store.h"
#include <fstream>
#include <sys/stat.h>
#include <unistd.h>
#include <sstream>
#include "fixtures/srp_vector.h"
#include "fixtures/hap_transcript.h"

static std::string hex(const uint8_t *p, size_t n)
{
    static const char *d = "0123456789abcdef";
    std::string s;
    for (size_t i = 0; i < n; i++) { s += d[p[i] >> 4]; s += d[p[i] & 15]; }
    return s;
}
static size_t unhex(const char *h, uint8_t *out)
{
    size_t n = strlen(h) / 2;
    for (size_t i = 0; i < n; i++) {
        unsigned v; sscanf(h + 2 * i, "%2x", &v); out[i] = (uint8_t)v;
    }
    return n;
}

// A scratch folder for the pairing store file reads and writes.
static const std::string STORE_DIR = "test_cast_hap_scratch";
static const std::string STORE_PATH = STORE_DIR + "/airplay.json";
static const std::string STORE_TMP = STORE_PATH + ".tmp";
static const std::string STORE_BAK = STORE_PATH + ".bak";

void setUp() {}
void tearDown()
{
    remove(STORE_PATH.c_str());
    remove(STORE_TMP.c_str());
    remove(STORE_BAK.c_str());
    rmdir(STORE_DIR.c_str());
}

void test_sha512_abc()
{
    uint8_t o[64];
    hapSha512((const uint8_t *)"abc", 3, o);
    TEST_ASSERT_EQUAL_STRING("ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f", hex(o, 64).c_str());
}

void test_hmac_sha512_rfc4231_case2()
{
    uint8_t o[64];
    hapHmacSha512((const uint8_t *)"Jefe", 4, (const uint8_t *)"what do ya want for nothing?", 28, o);
    TEST_ASSERT_EQUAL_STRING("164b7a7bfcf819e2e395fbe73b56e0a387bd64222e831fd610270cd7ea2505549758bf75c05a994a6d034f65f8f0e6fdcaeab1a34d4a6b4b636e070a38bce737", hex(o, 64).c_str());
}

// Vector from Python cryptography:
//   HKDF(hashes.SHA512(), 32, b'Pair-Setup-Encrypt-Salt',
//        b'Pair-Setup-Encrypt-Info').derive(bytes([0x0b])*22).hex()
void test_hkdf_sha512_pinned()
{
    uint8_t ikm[22], o[32];
    memset(ikm, 0x0b, sizeof ikm);
    hapHkdfSha512(ikm, sizeof ikm, "Pair-Setup-Encrypt-Salt", "Pair-Setup-Encrypt-Info", o, 32);
    TEST_ASSERT_EQUAL_STRING("af57b1adbdc91b8db159d11d654af3e0573a7120d682b48506f9d04696ea522f", hex(o, 32).c_str());
}

void test_x25519_rfc7748_5_2_vector1()
{
    uint8_t sk[32], u[32], o[32];
    unhex("a546e36bf0527c9d3b16154b82465edd62144c0ac1fc5a18506a2244ba449ac4", sk);
    unhex("e6db6867583030db3594c1a424b15f7c726624ec26b3353b10a903a6d0ab1c4c", u);
    TEST_ASSERT_TRUE(hapX25519Shared(sk, u, o));
    TEST_ASSERT_EQUAL_STRING("c3da55379de9c6908e94ea4df28d084f32eccf03491c71f754b4075577a28552", hex(o, 32).c_str());
}

void test_x25519_rfc7748_6_1_alice_bob()
{
    uint8_t a[32], b[32], apk[32], bpk[32], s1[32], s2[32];
    unhex("77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a", a);
    unhex("5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff88e0eb", b);
    hapX25519Public(a, apk);
    hapX25519Public(b, bpk);
    TEST_ASSERT_EQUAL_STRING("8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a", hex(apk, 32).c_str());
    TEST_ASSERT_EQUAL_STRING("de9edb7d7b7dc1b4d35b61c2ece435373f8343c85b78674dadfc7e146f882b4f", hex(bpk, 32).c_str());
    TEST_ASSERT_TRUE(hapX25519Shared(a, bpk, s1));
    TEST_ASSERT_TRUE(hapX25519Shared(b, apk, s2));
    TEST_ASSERT_EQUAL_STRING("4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742", hex(s1, 32).c_str());
    TEST_ASSERT_EQUAL_MEMORY(s1, s2, 32);
}

void test_x25519_rejects_all_zero_result()
{
    uint8_t sk[32], zero[32] = {0}, o[32];
    memset(sk, 7, 32);
    TEST_ASSERT_FALSE(hapX25519Shared(sk, zero, o));
}

static void edCase(const char *seedHex, const uint8_t *msg, size_t n, const char *pkHex, const char *sigHex)
{
    uint8_t seed[32], pk[32], sig[64];
    unhex(seedHex, seed);
    hapEd25519Public(seed, pk);
    TEST_ASSERT_EQUAL_STRING(pkHex, hex(pk, 32).c_str());
    hapEd25519Sign(seed, msg, n, sig);
    TEST_ASSERT_EQUAL_STRING(sigHex, hex(sig, 64).c_str());
    TEST_ASSERT_TRUE(hapEd25519Verify(pk, msg, n, sig));
    sig[10] ^= 0x01;
    TEST_ASSERT_FALSE(hapEd25519Verify(pk, msg, n, sig));
}

void test_ed25519_rfc8032_test1()
{
    edCase("9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60", (const uint8_t *)"", 0,
           "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a",
           "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e065224901555fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b");
}

void test_ed25519_rfc8032_test2()
{
    const uint8_t m = 0x72;
    edCase("4ccd089b28ff96da9db6c346ec114e0f5b8a319f35aba624da8cf6ed4fb8a6fb", &m, 1,
           "3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c",
           "92a009a9f0d4cab8720e820b5f642540a2b27b5416503f8fb3762223ebdb69da085ac1e43e15996e458f3613d0f11d8c387b2eaeb4302aeeb00d291612bb0c00");
}

void test_chacha20poly1305_rfc8439_2_8_2()
{
    uint8_t key[32], nonce[12], aad[12], ct[114], tag[16], back[114];
    for (int i = 0; i < 32; i++) key[i] = 0x80 + i;
    unhex("070000004041424344454647", nonce);
    unhex("50515253c0c1c2c3c4c5c6c7", aad);
    const char *pt = "Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, sunscreen would be it.";
    TEST_ASSERT_EQUAL(114, strlen(pt));
    hapSeal(key, nonce, aad, 12, (const uint8_t *)pt, 114, ct, tag);
    TEST_ASSERT_EQUAL_STRING("d31a8d34648e60db7b86afbc53ef7ec2a4aded51296e08fea9e2b5a736ee62d63dbea45e8ca9671282fafb69da92728b1a71de0a9e060b2905d6a5b67ecd3b3692ddbd7f2d778b8c9803aee328091b58fab324e4fad675945585808b4831d7bc3ff4def08e4b7a9de576d26586cec64b6116", hex(ct, 114).c_str());
    TEST_ASSERT_EQUAL_STRING("1ae10b594f09e26a7e902ecbd0600691", hex(tag, 16).c_str());
    TEST_ASSERT_TRUE(hapOpen(key, nonce, aad, 12, ct, 114, tag, back));
    TEST_ASSERT_EQUAL_MEMORY(pt, back, 114);
    tag[0] ^= 1;
    TEST_ASSERT_FALSE(hapOpen(key, nonce, aad, 12, ct, 114, tag, back));
}

void test_nonce_layouts()
{
    uint8_t n[12];
    hapNonce("PV-Msg02", n);
    TEST_ASSERT_EQUAL_STRING("00000000" "50562d4d73673032", hex(n, 12).c_str());
    hapCounterNonce(1, n);
    TEST_ASSERT_EQUAL_STRING("00000000" "0100000000000000", hex(n, 12).c_str());
}

void test_random_override()
{
    hapSetRandom([](uint8_t *o, size_t n) { memset(o, 0xAB, n); });
    uint8_t r[4];
    hapRandom(r, 4);
    TEST_ASSERT_EQUAL_STRING("abababab", hex(r, 4).c_str());
    hapSetRandom(nullptr);
}


static HapSrpClient *srpFixtureStart(const char *pin)
{
    return hapSrpStart(SRP_SALT, SRP_B, sizeof(SRP_B), pin, SRP_A_PRIV);
}

void test_srp_matches_srptools_vector()
{
    HapSrpClient *c = srpFixtureStart(SRP_PIN);
    TEST_ASSERT_NOT_NULL(c);
    TEST_ASSERT_EQUAL(384, hapSrpA(c).size());
    TEST_ASSERT_EQUAL_MEMORY(SRP_A, hapSrpA(c).data(), 384);
    TEST_ASSERT_EQUAL_MEMORY(SRP_M1, hapSrpProof(c), 64);
    TEST_ASSERT_EQUAL_MEMORY(SRP_K, hapSrpKey(c), 64);
    TEST_ASSERT_TRUE(hapSrpVerifyServer(c, SRP_M2, 64));
    hapSrpFree(c);
}

// A leading zero byte in A, B or S (1 pairing in about 85): hashed without it, sent with it.
void test_srp_leading_zero_vectors()
{
    for (const SrpShortVector &v : SRP_SHORT)
        for (int strip = 0; strip < 2; strip++) // a TV may send B padded or not
        {
            const uint8_t *B = v.B;
            size_t n = sizeof(v.B);
            while (strip && *B == 0) { B++; n--; }
            HapSrpClient *c = hapSrpStart(SRP_SALT, B, n, SRP_PIN, v.a);
            TEST_ASSERT_NOT_NULL_MESSAGE(c, v.which);
            TEST_ASSERT_EQUAL_MESSAGE(384, hapSrpA(c).size(), v.which);
            TEST_ASSERT_EQUAL_MEMORY_MESSAGE(v.A, hapSrpA(c).data(), 384, v.which);
            TEST_ASSERT_EQUAL_MEMORY_MESSAGE(v.M1, hapSrpProof(c), 64, v.which);
            TEST_ASSERT_EQUAL_MEMORY_MESSAGE(v.K, hapSrpKey(c), 64, v.which);
            TEST_ASSERT_TRUE_MESSAGE(hapSrpVerifyServer(c, v.M2, 64), v.which);
            hapSrpFree(c);
        }
}

void test_srp_rejects_wrong_server_proof()
{
    HapSrpClient *c = srpFixtureStart(SRP_PIN);
    TEST_ASSERT_NOT_NULL(c);
    uint8_t m2[64];
    memcpy(m2, SRP_M2, 64);
    m2[10] ^= 1;
    TEST_ASSERT_FALSE(hapSrpVerifyServer(c, m2, 64));
    TEST_ASSERT_FALSE(hapSrpVerifyServer(c, SRP_M2, 63));
    hapSrpFree(c);
}

void test_srp_rejects_zero_B()
{
    // B = N and B = 0 are both 0 mod N.
    TEST_ASSERT_NULL(hapSrpStart(SRP_SALT, SRP_N, sizeof(SRP_N), SRP_PIN, SRP_A_PRIV));
    uint8_t zero[384] = {0};
    TEST_ASSERT_NULL(hapSrpStart(SRP_SALT, zero, sizeof(zero), SRP_PIN, SRP_A_PRIV));
}

void test_srp_pin_is_a_string()
{
    HapSrpClient *a = srpFixtureStart("0123");
    HapSrpClient *b = srpFixtureStart("123");
    TEST_ASSERT_NOT_NULL(a);
    TEST_ASSERT_NOT_NULL(b);
    TEST_ASSERT_TRUE(memcmp(hapSrpProof(a), hapSrpProof(b), 64) != 0);
    hapSrpFree(a);
    hapSrpFree(b);
}

// ---- TLV8, pairing messages, frame cipher (Task 3) -------------------------

static const std::string PS_PIN_STR = "2598";
static std::string S(const uint8_t *p, size_t n) { return std::string((const char *)p, n); }
#define SA(a) S(a, sizeof(a))

static const uint8_t *g_rnd;
static void rndFixed(uint8_t *out, size_t n) { memcpy(out, g_rnd, n); }

static HapIdentity meIdentity()
{
    HapIdentity me;
    me.id = SA(PS_ME_ID);
    memcpy(me.seed, PS_ME_SEED, 32);
    memcpy(me.pk, PS_ME_PK, 32);
    return me;
}

void test_tlv8_splits_and_joins_long_values()
{
    std::string big(384, 'x');
    for (size_t i = 0; i < big.size(); i++) big[i] = (char)i;
    std::string enc = tlv8Encode({{0x06, "\x01"}, {0x03, big}});
    // 03 FF <255>, 03 81 <129>, plus the 3-byte state item
    TEST_ASSERT_EQUAL(3 + 2 + 255 + 2 + 129, enc.size());
    TEST_ASSERT_EQUAL_UINT8(0x03, (uint8_t)enc[3]);
    TEST_ASSERT_EQUAL_UINT8(255, (uint8_t)enc[4]);
    TEST_ASSERT_EQUAL_UINT8(0x03, (uint8_t)enc[3 + 2 + 255]);
    TEST_ASSERT_EQUAL_UINT8(129, (uint8_t)enc[3 + 2 + 255 + 1]);
    std::map<uint8_t, std::string> out;
    TEST_ASSERT_TRUE(tlv8Decode(enc, out));
    TEST_ASSERT_TRUE(out[0x03] == big);
    TEST_ASSERT_EQUAL_STRING("\x01", out[0x06].c_str());
    std::string trunc = enc.substr(0, enc.size() - 1);
    TEST_ASSERT_FALSE(tlv8Decode(trunc, out));
}

void test_tlv8_joins_only_adjacent_fragments()
{
    std::map<uint8_t, std::string> out;
    const std::string two = tlv8Encode({{0x01, "first"}, {0x06, "\x02"}, {0x01, "second"}});
    TEST_ASSERT_TRUE(tlv8Decode(two, out));
    TEST_ASSERT_EQUAL_STRING("first", out[0x01].c_str());
    TEST_ASSERT_EQUAL_STRING("\x02", out[0x06].c_str());
}

void test_pair_setup_matches_transcript()
{
    g_rnd = PS_A;
    hapSetRandom(rndFixed);
    HapPairSetup ps(meIdentity(), PS_PIN_STR);
    TEST_ASSERT_TRUE(ps.m1() == SA(PS_M1));
    std::string m3, m5, err;
    TEST_ASSERT_TRUE(ps.m2(SA(PS_M2), m3, err));
    TEST_ASSERT_TRUE(m3 == SA(PS_M3));
    TEST_ASSERT_TRUE(ps.m4(SA(PS_M4), m5, err));
    TEST_ASSERT_TRUE(m5 == SA(PS_M5));
    HapPeer peer;
    TEST_ASSERT_TRUE(ps.m6(SA(PS_M6), peer, err));
    TEST_ASSERT_TRUE(peer.id == SA(PS_TV_ID));
    TEST_ASSERT_EQUAL_MEMORY(PS_TV_PK, peer.pk, 32);
    hapSetRandom(nullptr);
}

void test_pair_setup_wrong_pin_error()
{
    g_rnd = PS_A;
    hapSetRandom(rndFixed);
    HapPairSetup ps(meIdentity(), PS_PIN_STR);
    ps.m1();
    std::string m3, m5, err;
    TEST_ASSERT_TRUE(ps.m2(SA(PS_M2), m3, err));
    // the TV rejects the proof: state 4 + error 2 (authentication)
    TEST_ASSERT_FALSE(ps.m4(tlv8Encode({{0x06, "\x04"}, {0x07, "\x02"}}), m5, err));
    TEST_ASSERT_EQUAL_STRING("wrong pin", err.c_str());
    // other errors keep their number
    HapPairSetup p2(meIdentity(), PS_PIN_STR);
    p2.m1();
    TEST_ASSERT_FALSE(p2.m2(tlv8Encode({{0x06, "\x02"}, {0x07, "\x06"}}), m3, err));
    TEST_ASSERT_EQUAL_STRING("pairing failed 6", err.c_str());
    // a wrong-PIN client against the same TV: its server proof does not match
    HapPairSetup p3(meIdentity(), "0000");
    p3.m1();
    TEST_ASSERT_TRUE(p3.m2(SA(PS_M2), m3, err));
    TEST_ASSERT_FALSE(p3.m4(SA(PS_M4), m5, err));
    TEST_ASSERT_EQUAL_STRING("tv proof mismatch", err.c_str());
    // a missing proof TLV is the same
    HapPairSetup p4(meIdentity(), PS_PIN_STR);
    g_rnd = PS_A;
    p4.m1();
    TEST_ASSERT_TRUE(p4.m2(SA(PS_M2), m3, err));
    TEST_ASSERT_FALSE(p4.m4(tlv8Encode({{0x06, "\x04"}}), m5, err));
    TEST_ASSERT_EQUAL_STRING("tv proof mismatch", err.c_str());
    hapSetRandom(nullptr);
}

void test_pair_setup_rejects_bad_m6_signature()
{
    g_rnd = PS_A;
    hapSetRandom(rndFixed);
    HapPairSetup ps(meIdentity(), PS_PIN_STR);
    ps.m1();
    std::string m3, m5, err;
    TEST_ASSERT_TRUE(ps.m2(SA(PS_M2), m3, err));
    TEST_ASSERT_TRUE(ps.m4(SA(PS_M4), m5, err));
    HapPeer peer;
    TEST_ASSERT_FALSE(ps.m6(SA(PS_M6_BADSIG), peer, err));
    TEST_ASSERT_EQUAL_STRING("bad signature from the tv", err.c_str());
    hapSetRandom(nullptr);
}

void test_pair_verify_matches_transcript()
{
    g_rnd = PV_ME_EPH_SK;
    hapSetRandom(rndFixed);
    HapPeer tv;
    tv.id = SA(PS_TV_ID);
    memcpy(tv.pk, PS_TV_PK, 32);
    HapPairVerify pv(meIdentity(), tv);
    TEST_ASSERT_TRUE(pv.m1() == SA(PV_M1));
    std::string m3, err;
    TEST_ASSERT_TRUE(pv.m2(SA(PV_M2), m3, err));
    TEST_ASSERT_TRUE(m3 == SA(PV_M3));
    TEST_ASSERT_TRUE(pv.m4(SA(PV_M4), err));
    TEST_ASSERT_EQUAL_MEMORY(PV_SHARED, pv.shared(), 32);
    hapSetRandom(nullptr);
}

void test_pair_verify_rejects_unknown_tv_key()
{
    g_rnd = PV_ME_EPH_SK;
    hapSetRandom(rndFixed);
    HapPeer tv;
    tv.id = SA(PS_TV_ID);
    memcpy(tv.pk, PS_TV_PK, 32);
    tv.pk[3] ^= 1;  // a different long-term key than the TV signs with
    HapPairVerify pv(meIdentity(), tv);
    pv.m1();
    std::string m3, err;
    TEST_ASSERT_FALSE(pv.m2(SA(PV_M2), m3, err));
    TEST_ASSERT_EQUAL_STRING("bad signature from the tv", err.c_str());
    // and a TV that names a different identity
    g_rnd = PV_ME_EPH_SK;
    HapPeer other;
    other.id = "someone-else";
    memcpy(other.pk, PS_TV_PK, 32);
    HapPairVerify pv2(meIdentity(), other);
    pv2.m1();
    TEST_ASSERT_FALSE(pv2.m2(SA(PV_M2), m3, err));
    TEST_ASSERT_EQUAL_STRING("unknown tv", err.c_str());
    hapSetRandom(nullptr);
}

static HapCipher *ctl() { return new HapCipher(PV_SHARED, "Control-Salt", "Control-Write-Encryption-Key", "Control-Read-Encryption-Key"); }

// What we write, a TV reads with the keys swapped; the fixture holds both.
void test_cipher_round_trip_1024_boundary()
{
    HapCipher *w = ctl();
    TEST_ASSERT_TRUE(w->seal(SA(CIPHER_PLAIN)) == SA(CIPHER_SEALED));
    delete w;
    // frame counts: 1023 -> 1, 1024 -> 1, 1025 -> 2 (each frame is 2 + n + 16)
    size_t lens[3] = {1023, 1024, 1025}, frames[3] = {1, 1, 2};
    for (int i = 0; i < 3; i++) {
        HapCipher c(PV_SHARED, "Control-Salt", "Control-Write-Encryption-Key", "Control-Read-Encryption-Key");
        std::string sealed = c.seal(std::string(lens[i], 'a'));
        TEST_ASSERT_EQUAL(lens[i] + frames[i] * 18, sealed.size());
    }
    // what the TV wrote opens with our read key
    HapCipher r(PV_SHARED, "Control-Salt", "Control-Write-Encryption-Key", "Control-Read-Encryption-Key");
    std::string out;
    std::string tv = SA(CIPHER_TV_SEALED);
    TEST_ASSERT_TRUE(r.open((const uint8_t *)tv.data(), tv.size(), out));
    TEST_ASSERT_TRUE(out == SA(CIPHER_PLAIN));
}

void test_cipher_open_fed_byte_by_byte()
{
    HapCipher *r = ctl();
    std::string tv = SA(CIPHER_TV_SEALED), out;
    for (size_t i = 0; i < tv.size(); i++)
        TEST_ASSERT_TRUE(r->open((const uint8_t *)tv.data() + i, 1, out));
    TEST_ASSERT_TRUE(out == SA(CIPHER_PLAIN));
    delete r;
}

void test_cipher_open_two_and_a_half_frames()
{
    HapCipher *r = ctl();
    std::string tv = SA(CIPHER_TV_SEALED), out;   // 2500 bytes = 2 full frames + 452
    size_t cut = 2 * 1042 + 100;
    TEST_ASSERT_TRUE(r->open((const uint8_t *)tv.data(), cut, out));
    TEST_ASSERT_EQUAL(2048, out.size());
    TEST_ASSERT_TRUE(r->open((const uint8_t *)tv.data() + cut, tv.size() - cut, out));
    TEST_ASSERT_TRUE(out == SA(CIPHER_PLAIN));
    delete r;
}

void test_cipher_open_rejects_bad_tag()
{
    HapCipher *r = ctl();
    std::string tv = SA(CIPHER_TV_SEALED), out;
    tv[1040] ^= 1;  // inside the first frame's tag
    TEST_ASSERT_FALSE(r->open((const uint8_t *)tv.data(), tv.size(), out));
    TEST_ASSERT_EQUAL(0, out.size());
    // the cipher stays failed
    std::string good = SA(CIPHER_TV_SEALED);
    TEST_ASSERT_FALSE(r->open((const uint8_t *)good.data(), good.size(), out));
    delete r;
}

void test_pair_verify_error2_means_tv_no_longer_paired()
{
    g_rnd = PV_ME_EPH_SK;
    hapSetRandom(rndFixed);
    HapPeer tv;
    tv.id = SA(PS_TV_ID);
    memcpy(tv.pk, PS_TV_PK, 32);
    HapPairVerify pv(meIdentity(), tv);
    pv.m1();
    std::string m3, err;
    TEST_ASSERT_FALSE(pv.m2(tlv8Encode({{0x06, "\x02"}, {0x07, "\x02"}}), m3, err));
    TEST_ASSERT_EQUAL_STRING("tv no longer paired", err.c_str());
    hapSetRandom(nullptr);
}

void test_cipher_open_rejects_oversize_frame()
{
    HapCipher *r = ctl();
    uint8_t hdr[2] = {0x01, 0x04};  // 1025
    std::string out;
    TEST_ASSERT_FALSE(r->open(hdr, 2, out));
    std::string good = SA(CIPHER_TV_SEALED);
    TEST_ASSERT_FALSE(r->open((const uint8_t *)good.data(), good.size(), out));  // sticky
    delete r;
}

void test_steps_must_run_in_order()
{
    std::string m5, m3, err;
    HapPeer peer;
    HapPairSetup a(meIdentity(), PS_PIN_STR);
    TEST_ASSERT_FALSE(a.m4(SA(PS_M4), m5, err));
    TEST_ASSERT_EQUAL_STRING("pairing out of order", err.c_str());
    TEST_ASSERT_FALSE(a.m6(SA(PS_M6), peer, err));
    TEST_ASSERT_EQUAL_STRING("pairing out of order", err.c_str());
    g_rnd = PS_A;
    hapSetRandom(rndFixed);
    HapPairSetup b(meIdentity(), PS_PIN_STR);
    TEST_ASSERT_TRUE(b.m2(SA(PS_M2), m3, err));
    TEST_ASSERT_FALSE(b.m6(SA(PS_M6), peer, err));   // m4 not done
    TEST_ASSERT_EQUAL_STRING("pairing out of order", err.c_str());
    HapPeer tv;
    tv.id = SA(PS_TV_ID);
    memcpy(tv.pk, PS_TV_PK, 32);
    HapPairVerify pv(meIdentity(), tv);
    TEST_ASSERT_FALSE(pv.m4(SA(PV_M4), err));
    TEST_ASSERT_EQUAL_STRING("pairing out of order", err.c_str());
    hapSetRandom(nullptr);
}

void test_pair_verify_m4_error2_means_tv_no_longer_paired()
{
    g_rnd = PV_ME_EPH_SK;
    hapSetRandom(rndFixed);
    HapPeer tv;
    tv.id = SA(PS_TV_ID);
    memcpy(tv.pk, PS_TV_PK, 32);
    HapPairVerify pv(meIdentity(), tv);
    pv.m1();
    std::string m3, err;
    TEST_ASSERT_TRUE(pv.m2(SA(PV_M2), m3, err));
    TEST_ASSERT_FALSE(pv.m4(tlv8Encode({{0x06, "\x04"}, {0x07, "\x02"}}), err));
    TEST_ASSERT_EQUAL_STRING("tv no longer paired", err.c_str());
    hapSetRandom(nullptr);
}


// ---- binary plist ----
static std::string fixture(const char *name)
{
    std::string f = __FILE__;
    f = f.substr(0, f.find_last_of('/')) + "/fixtures/tvos/" + name;
    std::ifstream in(f, std::ios::binary);
    TEST_ASSERT_TRUE_MESSAGE(in.good(), f.c_str());
    std::stringstream ss; ss << in.rdbuf();
    return ss.str();
}

void test_bplist_round_trip_all_types()
{
    BValue inner = BValue::dictionary();
    inner.dict.emplace_back("k", BValue::integer(7));
    BValue d = BValue::dictionary();
    d.dict.emplace_back("null", BValue());
    d.dict.emplace_back("t", BValue::boolean(true));
    d.dict.emplace_back("f", BValue::boolean(false));
    d.dict.emplace_back("i0", BValue::integer(0));
    d.dict.emplace_back("i300", BValue::integer(300));
    d.dict.emplace_back("i70000", BValue::integer(70000));
    d.dict.emplace_back("big", BValue::integer(5000000000LL));
    d.dict.emplace_back("neg", BValue::integer(-42));
    d.dict.emplace_back("real", BValue::real(3.25));
    d.dict.emplace_back("ascii", BValue::str("hello"));
    d.dict.emplace_back("utf8", BValue::str("caf\xC3\xA9 \xE2\x82\xAC \xF0\x9F\x8D\x95"));
    d.dict.emplace_back("long", BValue::str(std::string(300, 'x')));
    d.dict.emplace_back("data", BValue::data(std::string("\x00\x01\xff", 3)));
    d.dict.emplace_back("nested", BValue::data(bplistEncode(inner)));
    BValue a = BValue::array();
    a.arr.push_back(BValue::integer(1)); a.arr.push_back(BValue::str("two")); a.arr.push_back(inner);
    d.dict.emplace_back("arr", a);
    std::string enc = bplistEncode(d);
    BValue o;
    TEST_ASSERT_TRUE(bplistDecode(enc, o));
    {
        std::string e2 = bplistEncode(o);
        TEST_ASSERT_EQUAL_UINT32(enc.size(), e2.size());
        TEST_ASSERT_EQUAL_MEMORY(enc.data(), e2.data(), enc.size());
    }
    TEST_ASSERT_EQUAL(-42, o.get("neg")->i);
    TEST_ASSERT_EQUAL(5000000000LL, o.get("big")->i);
    TEST_ASSERT_TRUE(o.get("real")->r == 3.25);
    TEST_ASSERT_TRUE(o.get("t")->b);
    TEST_ASSERT_EQUAL_STRING("caf\xC3\xA9 \xE2\x82\xAC \xF0\x9F\x8D\x95", o.get("utf8")->s.c_str());
    TEST_ASSERT_EQUAL(300, o.get("long")->s.size());
    TEST_ASSERT_EQUAL(3, o.get("data")->s.size());
    BValue n;
    TEST_ASSERT_TRUE(bplistDecode(o.get("nested")->s, n));
    TEST_ASSERT_EQUAL(7, n.get("k")->i);
    TEST_ASSERT_EQUAL(3, o.get("arr")->arr.size());
    TEST_ASSERT_NULL(o.get("missing"));
    TEST_ASSERT_NULL(o.get("i0")->get("x"));
}

void test_bplist_decodes_tv_setup_reply()
{
    BValue v;
    TEST_ASSERT_TRUE(bplistDecode(fixture("resp_setup_session.bin"), v));
    TEST_ASSERT_EQUAL(49172, v.get("eventPort")->i);
    TEST_ASSERT_TRUE(v.get("skipRecord")->b);
}

void test_bplist_decodes_stream_reply()
{
    BValue v;
    TEST_ASSERT_TRUE(bplistDecode(fixture("resp_setup_stream.bin"), v));
    const BValue *streams = v.get("streams");
    if (streams && streams->type == BValue::Array && !streams->arr.empty())
        TEST_ASSERT_EQUAL(1, streams->arr[0].get("streamID")->i);
    else
        TEST_ASSERT_EQUAL(1, v.get("streamID")->i);
}

void test_bplist_decodes_nested_playbackinfo()
{
    BValue v, in;
    TEST_ASSERT_TRUE(bplistDecode(fixture("event_playbackinfo_response.bin"), v));
    const BValue *data = v.get("params")->get("data");
    TEST_ASSERT_EQUAL(BValue::Data, data->type);
    TEST_ASSERT_TRUE(bplistDecode(data->s, in));
    TEST_ASSERT_EQUAL_STRING("response", in.get("kind")->s.c_str());
    const BValue *info = in.get("info");
    TEST_ASSERT_EQUAL_STRING("playing", info->get("playbackState")->s.c_str());
    TEST_ASSERT_EQUAL(599999, info->get("duration")->get("value")->i);
    TEST_ASSERT_EQUAL(1000, info->get("duration")->get("timescale")->i);
}

void test_bplist_reencodes_insert_queue_item()
{
    BValue v, w;
    TEST_ASSERT_TRUE(bplistDecode(fixture("req_insert_queue_item.bin"), v));
    std::string enc = bplistEncode(v);
    TEST_ASSERT_TRUE(bplistDecode(enc, w));
    {
        std::string e2 = bplistEncode(w);
        TEST_ASSERT_EQUAL_UINT32(enc.size(), e2.size());
        TEST_ASSERT_EQUAL_MEMORY(enc.data(), e2.data(), enc.size());
    }
    BValue a, b;
    TEST_ASSERT_TRUE(bplistDecode(v.get("params")->get("data")->s, a));
    TEST_ASSERT_TRUE(bplistDecode(w.get("params")->get("data")->s, b));
    std::string ea = bplistEncode(a), eb = bplistEncode(b);
    TEST_ASSERT_EQUAL_UINT32(ea.size(), eb.size());
    TEST_ASSERT_EQUAL_MEMORY(ea.data(), eb.data(), ea.size());
}

void test_bplist_decodes_all_fixtures()
{
    const char *names[] = {"event_current_item_changed", "event_playbackinfo_response", "event_state_loading",
        "event_state_paused", "event_state_playing", "req_insert_queue_item", "req_playbackinfo", "req_set_rate_0",
        "req_set_rate_1", "req_setup_session", "req_setup_stream", "resp_feedback", "resp_setup_session", "resp_setup_stream"};
    for (const char *n : names) {
        BValue v;
        TEST_ASSERT_TRUE_MESSAGE(bplistDecode(fixture((std::string(n) + ".bin").c_str()), v), n);
    }
}

void test_bplist_rejects_truncated()
{
    const char *names[] = {"req_setup_session", "event_playbackinfo_response", "req_insert_queue_item"};
    for (const char *n : names) {
        std::string f = fixture((std::string(n) + ".bin").c_str());
        for (size_t len = 0; len < f.size(); len++) {
            BValue v;
            TEST_ASSERT_FALSE(bplistDecode(f.substr(0, len), v));
        }
    }
}

void test_bplist_rejects_cycle_and_deep_nesting()
{
    // single array whose element ref points at itself
    std::string s = "bplist00";
    s += (char)0xA1; s += (char)0x00;       // obj0: array [ref 0]
    s += (char)0x08;                         // offset table at 10
    s.append(6, '\0'); s += (char)1; s += (char)1;
    s.append(7, '\0'); s += (char)1;         // numObjects 1
    s.append(8, '\0');                       // top 0
    s.append(7, '\0'); s += (char)10;        // table offset 10
    BValue v;
    TEST_ASSERT_FALSE(bplistDecode(s, v));
    BValue deep = BValue::integer(1);
    for (int i = 0; i < 40; i++) { BValue a = BValue::array(); a.arr.push_back(deep); deep = a; }
    TEST_ASSERT_FALSE(bplistDecode(bplistEncode(deep), v));
}


static std::string fromHex(const char *h)
{
    std::string s;
    for (size_t i = 0; h[i] && h[i + 1]; i += 2) { unsigned v; sscanf(h + i, "%2x", &v); s += (char)v; }
    return s;
}

// Golden: bytes from Python's plistlib (this encoder produces them identically):
//   import plistlib
//   d = {"i":300,"n":-5,"a":"hello","u":"caf\u00e9","r":1.5,"b":True,"d":b"\x00\x01\xff"}
//   plistlib.dumps(d, fmt=plistlib.FMT_BINARY, sort_keys=False).hex()
static const char *GOLDEN_HEX =
    "62706c6973743030d70102030405060708090a0b0c0d0e5169516e5161517551725162516411012c13fffffffffffffffb55"
    "68656c6c6f6400630061006600e9233ff800000000000009430001ff0817191b1d1f21232528313740494a00000000000001"
    "01000000000000000f0000000000000000000000000000004e";

void test_bplist_encoder_matches_plistlib_golden()
{
    BValue d = BValue::dictionary();
    d.dict.emplace_back("i", BValue::integer(300));
    d.dict.emplace_back("n", BValue::integer(-5));
    d.dict.emplace_back("a", BValue::str("hello"));
    d.dict.emplace_back("u", BValue::str("caf\xC3\xA9"));
    d.dict.emplace_back("r", BValue::real(1.5));
    d.dict.emplace_back("b", BValue::boolean(true));
    d.dict.emplace_back("d", BValue::data(std::string("\x00\x01\xff", 3)));
    std::string golden = fromHex(GOLDEN_HEX), ours = bplistEncode(d);
    TEST_ASSERT_EQUAL_UINT32(golden.size(), ours.size());
    TEST_ASSERT_EQUAL_MEMORY(golden.data(), ours.data(), golden.size());
    BValue g;
    TEST_ASSERT_TRUE(bplistDecode(golden, g));
    TEST_ASSERT_EQUAL(300, g.get("i")->i);
    TEST_ASSERT_EQUAL(-5, g.get("n")->i);
    TEST_ASSERT_EQUAL_STRING("caf\xC3\xA9", g.get("u")->s.c_str());
    TEST_ASSERT_TRUE(g.get("r")->r == 1.5);
    TEST_ASSERT_TRUE(g.get("b")->b);
    TEST_ASSERT_EQUAL_UINT32(3, g.get("d")->s.size());
}

// Valid trailer, corrupted body: flip each body byte three ways; decode must
// not crash and anything accepted must re-encode.
void test_bplist_survives_corrupted_body()
{
    const char *names[] = {"event_playbackinfo_response", "req_insert_queue_item", "resp_setup_stream"};
    const uint8_t masks[] = {0xFF, 0x01, 0x80};
    for (const char *n : names) {
        std::string f = fixture((std::string(n) + ".bin").c_str());
        for (size_t i = 0; i < f.size() - 32; i++)
            for (uint8_t m : masks) {
                std::string c = f; c[i] ^= m;
                BValue v;
                if (bplistDecode(c, v)) bplistEncode(v);
            }
        // body cut short, trailer intact (table offset now points past/into garbage)
        for (size_t cut = 1; cut < f.size() - 32; cut += 3) {
            std::string c = f.substr(0, f.size() - 32 - cut) + f.substr(f.size() - 32);
            BValue v;
            TEST_ASSERT_FALSE(bplistDecode(c, v));
        }
    }
}

static std::string budgetPlist(int nrefs, size_t N)
{
    auto be = [](std::string &o, uint64_t v, int n) { for (int k = n - 1; k >= 0; k--) o += (char)((v >> (8 * k)) & 0xFF); };
    std::string s = "bplist00";
    s += (char)(0xA0 | nrefs);
    for (int k = 0; k < nrefs; k++) s += (char)1;       // every ref -> object 1
    size_t o1 = s.size();
    s += (char)0x4F; s += (char)0x12; be(s, N, 4);
    s.append(N, 'x');
    size_t tab = s.size();
    be(s, 8, 4); be(s, o1, 4);
    s.append(6, '\0'); s += (char)4; s += (char)1;
    be(s, 2, 8); be(s, 0, 8); be(s, tab, 8);
    return s;
}

// 86400 s after 2001-01-01 is 33 40f5180000000000, as plistlib writes it.
void test_bplist_dates_bad_ascii_and_repeated_keys()
{
    BValue d = BValue::dictionary(), date = BValue::real(86400), v;
    date.type = BValue::Date;
    d.dict.emplace_back("d", date);
    d.dict.emplace_back("a", BValue::str("xyz"));
    std::string e = bplistEncode(d);
    TEST_ASSERT_TRUE(e.find(fromHex("3340f5180000000000")) != std::string::npos);
    e[e.find("xyz") + 1] = (char)0xE9;
    TEST_ASSERT_TRUE(bplistDecode(e, v));
    TEST_ASSERT_EQUAL(BValue::Date, v.get("d")->type);
    TEST_ASSERT_TRUE(v.get("d")->r == 86400);
    TEST_ASSERT_EQUAL_STRING("x\xEF\xBF\xBDz", v.get("a")->s.c_str());

    BValue twice = BValue::dictionary();
    twice.dict.emplace_back("k", BValue::integer(1));
    twice.dict.emplace_back("other", BValue::integer(5));
    twice.dict.emplace_back("k", BValue::integer(2)); // plistlib keeps the last too
    TEST_ASSERT_TRUE(bplistDecode(bplistEncode(twice), v));
    TEST_ASSERT_EQUAL_UINT(2, v.dict.size());
    TEST_ASSERT_EQUAL(2, v.get("k")->i);

    BValue many = BValue::dictionary();
    for (int i = 0; i < 1024; i++) many.dict.emplace_back("k" + std::to_string(i), BValue::integer(i));
    TEST_ASSERT_TRUE(bplistDecode(bplistEncode(many), v));
    many.dict.emplace_back("one more", BValue::integer(1));
    TEST_ASSERT_FALSE(bplistDecode(bplistEncode(many), v));
}

void test_bplist_payload_budget()
{
    BValue v;
    // two refs to one 600000-byte object: 1.2 MB copied -> refused
    TEST_ASSERT_FALSE(bplistDecode(budgetPlist(2, 600000), v));
    // a single ref (600 KB) is fine
    TEST_ASSERT_TRUE(bplistDecode(budgetPlist(1, 600000), v));
    TEST_ASSERT_EQUAL_UINT32(600000, v.arr[0].s.size());
}


// ---- tvOS playback messages ----
static const BValue &need(const BValue &d, const char *k)
{
    const BValue *v = d.get(k);
    TEST_ASSERT_NOT_NULL_MESSAGE(v, k);
    return *v;
}
static std::string eventRequest(const char *proto, int cseq, const std::string &body)
{
    return std::string("POST /command ") + proto + "\r\nContent-Length: " + std::to_string(body.size()) +
           "\r\nCSeq: " + std::to_string(cseq) + "\r\nServer: AirTunes/1\r\n\r\n" + body;
}

void test_setup_session_body_has_required_keys()
{
    BValue d;
    TEST_ASSERT_TRUE(bplistDecode(airplay2SetupSessionBody("47:F9:11:38:FB:03", "64E81C35-9908-4BFC-B2B0-C24EA7E8C296", 50535), d));
    BValue ref;
    TEST_ASSERT_TRUE(bplistDecode(fixture("req_setup_session.bin"), ref));
    for (auto &kv : ref.dict)
        TEST_ASSERT_NOT_NULL_MESSAGE(d.get(kv.first.c_str()), kv.first.c_str());
    TEST_ASSERT_EQUAL_STRING("NTP", need(d, "timingProtocol").s.c_str());
    TEST_ASSERT_EQUAL_INT(50535, (int)need(d, "timingPort").i);
    TEST_ASSERT_EQUAL_STRING("47:F9:11:38:FB:03", need(d, "deviceID").s.c_str());
    TEST_ASSERT_EQUAL_STRING("47:F9:11:38:FB:03", need(d, "macAddress").s.c_str());
    TEST_ASSERT_EQUAL_STRING("64E81C35-9908-4BFC-B2B0-C24EA7E8C296", need(d, "sessionUUID").s.c_str());
    TEST_ASSERT_EQUAL_STRING("Meatloaf", need(d, "name").s.c_str());
    TEST_ASSERT_TRUE(need(d, "model").s.size() > 0);
    TEST_ASSERT_TRUE(need(d, "isMultiSelectAirPlay").b);
    TEST_ASSERT_FALSE(need(d, "statsCollectionEnabled").b);
}

void test_setup_stream_body_matches_capture_shape()
{
    BValue d;
    TEST_ASSERT_TRUE(bplistDecode(airplay2SetupStreamBody("1DEB986B-D205-44D3-97EA-C80DE45A3991", "C81116EA-0316-44AA-8177-24B9D96CA64C"), d));
    const BValue &streams = need(d, "streams");
    TEST_ASSERT_EQUAL_INT(1, (int)streams.arr.size());
    const BValue &s = streams.arr[0];
    TEST_ASSERT_EQUAL_INT(130, (int)need(s, "type").i);
    TEST_ASSERT_EQUAL_INT(1, (int)need(s, "controlType").i);
    TEST_ASSERT_EQUAL_STRING("A6B27562-B43A-4F2D-B75F-82391E250194", need(s, "clientTypeUUID").s.c_str());
    TEST_ASSERT_EQUAL_STRING("1DEB986B-D205-44D3-97EA-C80DE45A3991", need(s, "channelID").s.c_str());
    TEST_ASSERT_EQUAL_STRING("C81116EA-0316-44AA-8177-24B9D96CA64C", need(s, "clientUUID").s.c_str());
}

void test_insert_item_keys()
{
    BValue item = airplay2InsertItem("http://x/a.m3u8", "08EA1945-7D54-461D-AF10-DB6648D71158");
    TEST_ASSERT_EQUAL_STRING("insertPlayQueueItem", need(item, "type").s.c_str());
    const BValue &it = need(item, "item");
    TEST_ASSERT_EQUAL_STRING("file", need(it, "mediaType").s.c_str());
    TEST_ASSERT_EQUAL_STRING("http://x/a.m3u8", need(it, "Content-Location").s.c_str());
    TEST_ASSERT_EQUAL_STRING("08EA1945-7D54-461D-AF10-DB6648D71158", need(it, "uuid").s.c_str());

    // Wrapped: {params:{data:<bplist>}}, same nesting as the capture.
    BValue outer;
    TEST_ASSERT_TRUE(bplistDecode(airplay2Command(item), outer));
    const BValue &data = need(need(outer, "params"), "data");
    TEST_ASSERT_EQUAL_INT(BValue::Data, data.type);
    BValue inner;
    TEST_ASSERT_TRUE(bplistDecode(data.s, inner));
    TEST_ASSERT_EQUAL_STRING("insertPlayQueueItem", need(inner, "type").s.c_str());

    BValue rate = airplay2SetRate(1);
    TEST_ASSERT_EQUAL_STRING("setRate", need(rate, "type").s.c_str());
    TEST_ASSERT_EQUAL_INT(BValue::Real, need(rate, "rate").type);
    BValue info = airplay2PlaybackInfoRequest(7);
    TEST_ASSERT_EQUAL_STRING("request", need(info, "kind").s.c_str());
    TEST_ASSERT_EQUAL_INT(7, (int)need(info, "messageID").i);
    BValue act = airplay2ActionAtItemEnd();
    TEST_ASSERT_EQUAL_STRING("setProperty", need(act, "type").s.c_str());
    TEST_ASSERT_EQUAL_STRING("actionAtItemEnd", need(act, "property").s.c_str());
    TEST_ASSERT_EQUAL_INT(1, (int)need(act, "value").i);
}

void test_request_framing()
{
    std::string r = airplay2Request("POST", "/command", "HTTP/1.1", 4, {{"X-Apple-StreamID", "9"}}, "abc", "application/x-apple-binary-plist");
    TEST_ASSERT_EQUAL_STRING("POST /command HTTP/1.1\r\nCSeq: 4\r\nX-Apple-StreamID: 9\r\nContent-Type: application/x-apple-binary-plist\r\nContent-Length: 3\r\n\r\nabc", r.c_str());
    std::string e = airplay2Request("RECORD", "rtsp://h/1", "RTSP/1.0", 5, {}, "", "");
    TEST_ASSERT_EQUAL_STRING("RECORD rtsp://h/1 RTSP/1.0\r\nCSeq: 5\r\nContent-Length: 0\r\n\r\n", e.c_str());
}

void test_event_state_fixtures()
{
    struct { const char *f, *name; CastState st; } c[] = {
        {"event_state_loading.bin", "loading", CastState::Buffering},
        {"event_state_playing.bin", "playing", CastState::Playing},
        {"event_state_paused.bin", "paused", CastState::Paused},
    };
    for (auto &x : c) {
        Airplay2Event ev = airplay2ParseEvent(fixture(x.f));
        TEST_ASSERT_EQUAL_INT_MESSAGE(Airplay2Event::State, ev.kind, x.f);
        TEST_ASSERT_EQUAL_STRING(x.name, ev.state.c_str());
        TEST_ASSERT_EQUAL_INT(x.st, ev.status.state);
    }
    // No params.data (updateInfo-style) is nothing.
    BValue d = BValue::dictionary();
    d.dict.push_back({"params", BValue::dictionary()});
    TEST_ASSERT_EQUAL_INT(Airplay2Event::None, airplay2ParseEvent(bplistEncode(d)).kind);
    TEST_ASSERT_EQUAL_INT(Airplay2Event::None, airplay2ParseEvent("garbage").kind);
    TEST_ASSERT_EQUAL_INT(Airplay2Event::None, airplay2ParseEvent("").kind);
}

void test_event_info_response_status()
{
    Airplay2Event ev = airplay2ParseEvent(fixture("event_playbackinfo_response.bin"));
    TEST_ASSERT_EQUAL_INT(Airplay2Event::InfoResponse, ev.kind);
    TEST_ASSERT_EQUAL_INT(1, (int)ev.message_id);
    TEST_ASSERT_EQUAL_INT(CastState::Playing, ev.status.state);
    TEST_ASSERT_EQUAL_INT(599, ev.status.duration);
    TEST_ASSERT_EQUAL_INT(0, ev.status.position);
}

static BValue cmTime(int64_t value, int64_t scale, int64_t flags)
{
    BValue t = BValue::dictionary();
    t.dict.push_back({"value", BValue::integer(value)});
    t.dict.push_back({"timescale", BValue::integer(scale)});
    t.dict.push_back({"flags", BValue::integer(flags)});
    return t;
}

static Airplay2Event infoReply(const BValue &id, const char *state, int64_t position_flags)
{
    BValue info = BValue::dictionary(), in = BValue::dictionary();
    if (state) info.dict.push_back({"playbackState", BValue::str(state)});
    info.dict.push_back({"duration", cmTime(90000, 1000, 1)});
    info.dict.push_back({"position", cmTime(5000, 1000, position_flags)});
    in.dict.push_back({"kind", BValue::str("response")});
    in.dict.push_back({"messageID", id});
    in.dict.push_back({"info", info});
    return airplay2ParseEvent(airplay2Command(in));
}

void test_event_info_response_corner_cases()
{
    struct { const char *state; CastState st; } c[] = {{"stopped", CastState::Idle}, {"paused", CastState::Paused},
        {"somethingNew", CastState::Buffering}, {nullptr, CastState::Buffering}};
    for (auto &x : c)
        TEST_ASSERT_EQUAL_INT(x.st, infoReply(BValue::integer(3), x.state, 1).status.state);
    Airplay2Event ev = infoReply(BValue::real(7), "playing", 0); // a Real id; position not valid
    TEST_ASSERT_EQUAL_INT(Airplay2Event::InfoResponse, ev.kind);
    TEST_ASSERT_EQUAL_INT(7, (int)ev.message_id);
    TEST_ASSERT_EQUAL_INT(90, ev.status.duration);
    TEST_ASSERT_EQUAL_INT(-1, ev.status.position);
    TEST_ASSERT_EQUAL_INT(5, infoReply(BValue::integer(8), "playing", 1).status.position);
    // No usable id is not a reply.
    TEST_ASSERT_EQUAL_INT(Airplay2Event::None, infoReply(BValue::str("7"), "playing", 1).kind);
}

void test_event_lowercase_headers()
{
    std::string body, reply, buf = "POST /command RTSP/1.0\r\ncseq:  4 \r\nx: y\r\ncontent-length: 3\r\n\r\nabcPOST";
    TEST_ASSERT_TRUE(airplay2NextEvent(buf, body, reply));
    TEST_ASSERT_EQUAL_STRING("abc", body.c_str());
    TEST_ASSERT_EQUAL_STRING("POST", buf.c_str());
    TEST_ASSERT_TRUE(reply.find("CSeq: 4\r\n") != std::string::npos);
}

void test_event_error()
{
    BValue err = BValue::dictionary();
    err.dict.push_back({"code", BValue::integer(-12938)});
    err.dict.push_back({"domain", BValue::str("CoreMediaErrorDomain")});
    BValue in = BValue::dictionary();
    in.dict.push_back({"type", BValue::str("error")});
    in.dict.push_back({"error", err});
    Airplay2Event ev = airplay2ParseEvent(airplay2Command(in));
    TEST_ASSERT_EQUAL_INT(Airplay2Event::Error, ev.kind);
    TEST_ASSERT_EQUAL_STRING("playback error -12938 (CoreMediaErrorDomain)", ev.error.c_str());
}

void test_event_split_across_reads_and_two_in_one()
{
    std::string a = fixture("event_state_loading.bin"), b = fixture("event_state_playing.bin");
    std::string r1 = eventRequest("RTSP/1.0", 11, a), r2 = eventRequest("HTTP/1.1", 12, b);
    std::string buf = r1.substr(0, r1.size() - 5), body, reply;
    TEST_ASSERT_FALSE(airplay2NextEvent(buf, body, reply));
    TEST_ASSERT_EQUAL_UINT(r1.size() - 5, buf.size()); // untouched
    buf = r1.substr(0, 10);
    TEST_ASSERT_FALSE(airplay2NextEvent(buf, body, reply));
    TEST_ASSERT_EQUAL_UINT(10, buf.size());
    buf = r1.substr(0, r1.size() - 5);
    buf += r1.substr(r1.size() - 5) + r2;
    TEST_ASSERT_TRUE(airplay2NextEvent(buf, body, reply));
    TEST_ASSERT_TRUE(body == a);
    TEST_ASSERT_EQUAL_STRING("RTSP/1.0 200 OK\r\nContent-Length: 0\r\nAudio-Latency: 0\r\nCSeq: 11\r\nServer: AirTunes/1\r\n\r\n", reply.c_str());
    TEST_ASSERT_EQUAL_UINT(r2.size(), buf.size());
    TEST_ASSERT_TRUE(airplay2NextEvent(buf, body, reply));
    TEST_ASSERT_TRUE(body == b);
    TEST_ASSERT_EQUAL_STRING("HTTP/1.1 200 OK\r\nContent-Length: 0\r\nAudio-Latency: 0\r\nCSeq: 12\r\nServer: AirTunes/1\r\n\r\n", reply.c_str());
    TEST_ASSERT_EQUAL_UINT(0, buf.size());
    TEST_ASSERT_FALSE(airplay2NextEvent(buf, body, reply));
    // No Content-Length body and no CSeq/Server: still answered.
    buf = "POST /command RTSP/1.0\r\n\r\n";
    TEST_ASSERT_TRUE(airplay2NextEvent(buf, body, reply));
    TEST_ASSERT_EQUAL_STRING("RTSP/1.0 200 OK\r\nContent-Length: 0\r\nAudio-Latency: 0\r\n\r\n", reply.c_str());
    // Malformed start line / length does not stall.
    buf = "POST /command\r\n\r\n";
    TEST_ASSERT_FALSE(airplay2NextEvent(buf, body, reply));
    TEST_ASSERT_EQUAL_UINT(0, buf.size());
    buf = "POST /command RTSP/1.0\r\nContent-Length: 99999999\r\n\r\n";
    TEST_ASSERT_FALSE(airplay2NextEvent(buf, body, reply));
    TEST_ASSERT_EQUAL_UINT(0, buf.size());
}

void test_hls_detection_case_and_query()
{
    TEST_ASSERT_TRUE(airplay2IsHls("http://h/a.M3U8?token=1"));
    TEST_ASSERT_TRUE(airplay2IsHls("http://h/a.m3u8#x"));
    TEST_ASSERT_TRUE(airplay2IsHls("http://h/a.m3u8"));
    TEST_ASSERT_FALSE(airplay2IsHls("http://h/a.mp4"));
    TEST_ASSERT_FALSE(airplay2IsHls("http://h/a.mp4?x=b.m3u8"));
}

void test_start_failure_text()
{
    TEST_ASSERT_EQUAL_STRING("apple tv did not start this link", airplay2StartFailure("http://h/a.m3u8").c_str());
    TEST_ASSERT_EQUAL_STRING("apple tv did not start this link (mp4 links may need hls on this apple tv)", airplay2StartFailure("http://h/a.mp4").c_str());
}


// ---- pairing store ----
static Airplay2Store sampleStore()
{
    Airplay2Store s;
    s.have_me = true;
    s.me.id = "11111111-2222-3333-4444-555555555555";
    for (int i = 0; i < 32; i++) s.me.seed[i] = (uint8_t)i;
    hapEd25519Public(s.me.seed, s.me.pk);
    HapPeer p; p.id = "TV-PAIR-ID";
    for (int i = 0; i < 32; i++) p.pk[i] = (uint8_t)(0xA0 + i);
    s.tvs["aabbccddeeff"] = p;
    return s;
}

static void test_store_round_trip()
{
    Airplay2Store a = sampleStore(), b;
    std::string j = airplay2StoreDump(a);
    TEST_ASSERT_TRUE(airplay2StoreParse(j, b));
    TEST_ASSERT_TRUE(b.have_me);
    TEST_ASSERT_EQUAL_STRING(a.me.id.c_str(), b.me.id.c_str());
    TEST_ASSERT_EQUAL_MEMORY(a.me.seed, b.me.seed, 32);
    TEST_ASSERT_EQUAL_MEMORY(a.me.pk, b.me.pk, 32);
    TEST_ASSERT_EQUAL(1, (int)b.tvs.size());
    TEST_ASSERT_EQUAL_STRING("TV-PAIR-ID", b.tvs["aabbccddeeff"].id.c_str());
    TEST_ASSERT_EQUAL_MEMORY(a.tvs["aabbccddeeff"].pk, b.tvs["aabbccddeeff"].pk, 32);
}

static void test_store_rejects_wrong_shapes()
{
    const char *bad[] = {"x", "42", "{\"me\":3}", "{\"me\":{\"seed\":\"00\"}}", "{\"tvs\":[]}", "[]", ""};
    for (const char *j : bad)
    {
        Airplay2Store s;
        TEST_ASSERT_FALSE_MESSAGE(airplay2StoreParse(j, s), j);
    }
}

static void test_store_keeps_unknown_tvs_entries_valid()
{
    Airplay2Store a = sampleStore();
    std::string j = airplay2StoreDump(a);
    // add a damaged TV beside the good one: the good one survives
    size_t at = j.find("\"tvs\":{");
    TEST_ASSERT_TRUE(at != std::string::npos);
    j.insert(at + 7, "\"bad1\":5,\"bad2\":{\"id\":\"x\",\"pk\":\"zz\"},");
    Airplay2Store b;
    TEST_ASSERT_TRUE(airplay2StoreParse(j, b));
    TEST_ASSERT_EQUAL(1, (int)b.tvs.size());
    TEST_ASSERT_EQUAL(1, (int)b.tvs.count("aabbccddeeff"));
    TEST_ASSERT_TRUE(b.have_me);
}


static void test_store_dump_survives_non_utf8_id()
{
    Airplay2Store a = sampleStore();
    a.tvs["aabbccddeeff"].id = std::string("TV\xFF-id");
    std::string j = airplay2StoreDump(a);
    Airplay2Store b;
    TEST_ASSERT_TRUE(airplay2StoreParse(j, b));
    TEST_ASSERT_EQUAL(1, (int)b.tvs.size());
    TEST_ASSERT_EQUAL_STRING("TV\xEF\xBF\xBD-id", b.tvs["aabbccddeeff"].id.c_str());
}

static void test_store_ensure_identity_is_uuid_v4()
{
    hapSetRandom([](uint8_t *o, size_t n) { for (size_t i = 0; i < n; i++) o[i] = (uint8_t)(0xB0 + i); });
    Airplay2Store s;
    airplay2StoreEnsureIdentity(s);
    hapSetRandom(nullptr);
    TEST_ASSERT_TRUE(s.have_me);
    const std::string &id = s.me.id;
    TEST_ASSERT_EQUAL(36, (int)id.size());
    TEST_ASSERT_EQUAL('-', id[8]); TEST_ASSERT_EQUAL('-', id[13]);
    TEST_ASSERT_EQUAL('-', id[18]); TEST_ASSERT_EQUAL('-', id[23]);
    TEST_ASSERT_EQUAL('4', id[14]);
    TEST_ASSERT_TRUE(strchr("89AB", id[19]) != nullptr);
    for (char c : id) TEST_ASSERT_FALSE(c >= 'a' && c <= 'z');
    uint8_t zero[32] = {0};
    TEST_ASSERT_TRUE(memcmp(s.me.pk, zero, 32) != 0);
    uint8_t pk[32]; hapEd25519Public(s.me.seed, pk);
    TEST_ASSERT_EQUAL_MEMORY(pk, s.me.pk, 32);
    TEST_ASSERT_EQUAL_MEMORY("\xB0\xB1", s.me.seed, 2);
}

// Only "no such file" lets a new identity be made: any other failed open (no memory, no
// descriptors, an I/O error) may hide a store that is fine and must not be replaced.
static void test_store_open_failure_is_missing_only_for_enoent()
{
    TEST_ASSERT_TRUE(airplay2StoreOpenFailed(ENOENT) == Airplay2Load::Missing);
    const int retry[] = {ENOMEM, ENFILE, EMFILE, EIO, EACCES, 0};
    for (int e : retry)
        TEST_ASSERT_TRUE_MESSAGE(airplay2StoreOpenFailed(e) == Airplay2Load::Retry, strerror(e));
}

static bool storeFileExists(const std::string &path)
{
    struct stat st;
    return stat(path.c_str(), &st) == 0;
}

static std::string storeFileRead(const std::string &path)
{
    std::ifstream in(path, std::ios::binary);
    TEST_ASSERT_TRUE_MESSAGE(in.good(), path.c_str());
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

static void storeFileWrite(const std::string &path, const std::string &text)
{
    std::ofstream out(path, std::ios::binary);
    out << text;
    out.close();
    TEST_ASSERT_TRUE_MESSAGE(out.good(), path.c_str());
}

static bool storeWrite(const Airplay2Store &s)
{
    return airplay2StoreWriteFile(STORE_PATH.c_str(), STORE_TMP.c_str(), STORE_BAK.c_str(), s);
}

static void test_store_read_file_tells_missing_from_damaged()
{
    TEST_ASSERT_EQUAL_INT(0, mkdir(STORE_DIR.c_str(), 0755));
    Airplay2Store s;
    TEST_ASSERT_TRUE(airplay2StoreReadFile(STORE_PATH.c_str(), s) == Airplay2Load::Missing);
    std::string good = airplay2StoreDump(sampleStore());
    storeFileWrite(STORE_PATH, good + std::string(8192 - good.size(), ' ')); // exactly 8 KB
    TEST_ASSERT_TRUE(airplay2StoreReadFile(STORE_PATH.c_str(), s) == Airplay2Load::Ok);
    TEST_ASSERT_TRUE(s.have_me);
    storeFileWrite(STORE_PATH, good.substr(0, good.size() / 2));
    TEST_ASSERT_TRUE(airplay2StoreReadFile(STORE_PATH.c_str(), s) == Airplay2Load::Damaged);
    TEST_ASSERT_FALSE(s.have_me);
    storeFileWrite(STORE_PATH, good + std::string(8193 - good.size(), ' ')); // its first 8 KB parse
    TEST_ASSERT_TRUE(airplay2StoreReadFile(STORE_PATH.c_str(), s) == Airplay2Load::Damaged);
    TEST_ASSERT_FALSE(s.have_me);
    TEST_ASSERT_TRUE(s.tvs.empty());
}

static void test_store_write_file_backs_up_nothing_when_missing_or_good()
{
    TEST_ASSERT_EQUAL_INT(0, mkdir(STORE_DIR.c_str(), 0755));
    Airplay2Store s = sampleStore();
    TEST_ASSERT_TRUE(storeWrite(s));
    TEST_ASSERT_EQUAL_STRING(airplay2StoreDump(s).c_str(), storeFileRead(STORE_PATH).c_str());
    TEST_ASSERT_FALSE(storeFileExists(STORE_TMP));
    TEST_ASSERT_FALSE(storeFileExists(STORE_BAK));
#ifndef _WIN32 // Windows rename() does not replace a file
    s.tvs.clear();
    TEST_ASSERT_TRUE(storeWrite(s));
    TEST_ASSERT_EQUAL_STRING(airplay2StoreDump(s).c_str(), storeFileRead(STORE_PATH).c_str());
    TEST_ASSERT_FALSE(storeFileExists(STORE_BAK));
#endif
}

static void test_store_write_file_keeps_a_damaged_file()
{
    TEST_ASSERT_EQUAL_INT(0, mkdir(STORE_DIR.c_str(), 0755));
    Airplay2Store s = sampleStore();
    std::string good = airplay2StoreDump(s);
    const std::string damaged[] = {"", "{\"me\":{\"id\":", good + std::string(9000, ' ')};
    for (const std::string &d : damaged)
    {
        remove(STORE_BAK.c_str());
        storeFileWrite(STORE_PATH, d);
        TEST_ASSERT_TRUE(storeWrite(s));
        TEST_ASSERT_TRUE(storeFileRead(STORE_BAK) == d);
        TEST_ASSERT_TRUE(storeFileRead(STORE_PATH) == good);
        TEST_ASSERT_FALSE(storeFileExists(STORE_TMP));
    }
}

static void test_store_write_file_keeps_a_damaged_file_when_backup_fails()
{
    TEST_ASSERT_EQUAL_INT(0, mkdir(STORE_DIR.c_str(), 0755));
    storeFileWrite(STORE_PATH, "damaged");
    std::string missing = STORE_DIR + "/missing/airplay.json.bak";
    TEST_ASSERT_FALSE(airplay2StoreWriteFile(STORE_PATH.c_str(), STORE_TMP.c_str(), missing.c_str(), sampleStore()));
    TEST_ASSERT_EQUAL_STRING("damaged", storeFileRead(STORE_PATH).c_str());
    TEST_ASSERT_FALSE(storeFileExists(STORE_TMP));
    // A failed write of the new file does not move the damaged one either.
    std::string no_tmp = STORE_DIR + "/missing/airplay.json.tmp";
    TEST_ASSERT_FALSE(airplay2StoreWriteFile(STORE_PATH.c_str(), no_tmp.c_str(), STORE_BAK.c_str(), sampleStore()));
    TEST_ASSERT_EQUAL_STRING("damaged", storeFileRead(STORE_PATH).c_str());
    TEST_ASSERT_FALSE(storeFileExists(STORE_BAK));
}

#ifndef _WIN32
// A folder opens but cannot be read: a Retry, so a save must not replace it.
static void test_store_write_file_refuses_when_the_old_file_cannot_be_read()
{
    TEST_ASSERT_EQUAL_INT(0, mkdir(STORE_DIR.c_str(), 0755));
    TEST_ASSERT_EQUAL_INT(0, mkdir(STORE_PATH.c_str(), 0755));
    Airplay2Store s;
    Airplay2Load r = airplay2StoreReadFile(STORE_PATH.c_str(), s);
    storeFileWrite(STORE_TMP, "untouched"); // a save that went ahead would write over it
    bool saved = storeWrite(sampleStore());
    bool moved = storeFileExists(STORE_BAK);
    rmdir(STORE_PATH.c_str());
    rmdir(STORE_BAK.c_str());
    TEST_ASSERT_TRUE(r == Airplay2Load::Retry);
    TEST_ASSERT_FALSE(saved);
    TEST_ASSERT_FALSE(moved);
    TEST_ASSERT_EQUAL_STRING("untouched", storeFileRead(STORE_TMP).c_str());
}
#endif

static void test_start_gate_fresh_start_is_immediate()
{
    Airplay2StartGate g(false);
    TEST_ASSERT_EQUAL(Airplay2StartGate::Wait, g.step(false, "loading", false, 0));
    TEST_ASSERT_EQUAL(Airplay2StartGate::Started, g.step(true, "playing", false, 500));
    Airplay2StartGate p(false);
    TEST_ASSERT_EQUAL(Airplay2StartGate::Started, p.step(true, "paused", true, 0));
}

static void test_start_gate_replacing_waits_for_playing_to_hold()
{
    Airplay2StartGate g(true);
    TEST_ASSERT_EQUAL(Airplay2StartGate::Wait, g.step(true, "playing", false, 100));
    TEST_ASSERT_EQUAL(Airplay2StartGate::Wait, g.step(true, "playing", false, 1099));
    TEST_ASSERT_EQUAL(Airplay2StartGate::Started, g.step(true, "playing", false, 1100));
}

// Both orders seen on an Apple TV 4K (2026-12-19): playing then paused, paused then loading.
static void test_start_gate_replacing_resumes_after_a_late_pause()
{
    Airplay2StartGate g(true);
    TEST_ASSERT_EQUAL(Airplay2StartGate::Wait, g.step(true, "playing", false, 0));
    TEST_ASSERT_EQUAL(Airplay2StartGate::Resume, g.step(true, "paused", true, 300));
    TEST_ASSERT_EQUAL(Airplay2StartGate::Wait, g.step(true, "paused", false, 320));
    TEST_ASSERT_EQUAL(Airplay2StartGate::Wait, g.step(true, "playing", false, 600));
    TEST_ASSERT_EQUAL(Airplay2StartGate::Started, g.step(true, "playing", false, 1600));

    Airplay2StartGate l(true);
    TEST_ASSERT_EQUAL(Airplay2StartGate::Resume, l.step(true, "loading", true, 0));
    TEST_ASSERT_EQUAL(Airplay2StartGate::Wait, l.step(true, "loading", false, 5000));
    TEST_ASSERT_EQUAL(Airplay2StartGate::Wait, l.step(true, "playing", false, 5100));
    TEST_ASSERT_EQUAL(Airplay2StartGate::Started, l.step(true, "playing", false, 6100));
}

// A TV that insists on a pause (someone holding its remote) is not fought for ever.
static void test_start_gate_gives_in_to_a_lasting_pause()
{
    Airplay2StartGate g(true);
    for (int i = 0; i < 3; i++) TEST_ASSERT_EQUAL(Airplay2StartGate::Resume, g.step(true, "paused", true, i * 100));
    TEST_ASSERT_EQUAL(Airplay2StartGate::Wait, g.step(true, "paused", true, 300));
    TEST_ASSERT_EQUAL(Airplay2StartGate::Started, g.step(true, "paused", false, 1300));
}

// One pushed pause, and a resume that was lost or refused: asked again each second, then accepted.
static void test_start_gate_repeats_a_lost_resume()
{
    Airplay2StartGate g(true);
    TEST_ASSERT_EQUAL(Airplay2StartGate::Resume, g.step(true, "paused", true, 5000));
    TEST_ASSERT_EQUAL(Airplay2StartGate::Wait, g.step(true, "paused", false, 5999));
    TEST_ASSERT_EQUAL(Airplay2StartGate::Resume, g.step(true, "paused", false, 6000));
    TEST_ASSERT_EQUAL(Airplay2StartGate::Resume, g.step(true, "paused", false, 7000));
    TEST_ASSERT_EQUAL(Airplay2StartGate::Wait, g.step(true, "paused", false, 7999));
    TEST_ASSERT_EQUAL(Airplay2StartGate::Started, g.step(true, "paused", false, 8000));

    // A pause known only from a poll is never pushed.
    Airplay2StartGate p(true);
    TEST_ASSERT_EQUAL(Airplay2StartGate::Wait, p.step(true, "paused", false, 100));
    TEST_ASSERT_EQUAL(Airplay2StartGate::Resume, p.step(true, "paused", false, 1100));
}

static void test_start_gate_rebuffering_restarts_the_second()
{
    Airplay2StartGate g(true);
    TEST_ASSERT_EQUAL(Airplay2StartGate::Wait, g.step(true, "playing", false, 100));
    TEST_ASSERT_EQUAL(Airplay2StartGate::Wait, g.step(true, "loading", false, 900));
    TEST_ASSERT_EQUAL(Airplay2StartGate::Wait, g.step(true, "playing", false, 1200));
    TEST_ASSERT_EQUAL(Airplay2StartGate::Wait, g.step(true, "playing", false, 2199));
    TEST_ASSERT_EQUAL(Airplay2StartGate::Started, g.step(true, "playing", false, 2200));
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_sha512_abc);
    RUN_TEST(test_hmac_sha512_rfc4231_case2);
    RUN_TEST(test_hkdf_sha512_pinned);
    RUN_TEST(test_x25519_rfc7748_5_2_vector1);
    RUN_TEST(test_x25519_rfc7748_6_1_alice_bob);
    RUN_TEST(test_x25519_rejects_all_zero_result);
    RUN_TEST(test_ed25519_rfc8032_test1);
    RUN_TEST(test_ed25519_rfc8032_test2);
    RUN_TEST(test_chacha20poly1305_rfc8439_2_8_2);
    RUN_TEST(test_nonce_layouts);
    RUN_TEST(test_random_override);
    RUN_TEST(test_srp_matches_srptools_vector);
    RUN_TEST(test_srp_leading_zero_vectors);
    RUN_TEST(test_srp_rejects_wrong_server_proof);
    RUN_TEST(test_srp_rejects_zero_B);
    RUN_TEST(test_srp_pin_is_a_string);
    RUN_TEST(test_tlv8_splits_and_joins_long_values);
    RUN_TEST(test_tlv8_joins_only_adjacent_fragments);
    RUN_TEST(test_pair_setup_matches_transcript);
    RUN_TEST(test_pair_setup_wrong_pin_error);
    RUN_TEST(test_pair_setup_rejects_bad_m6_signature);
    RUN_TEST(test_pair_verify_matches_transcript);
    RUN_TEST(test_pair_verify_rejects_unknown_tv_key);
    RUN_TEST(test_cipher_round_trip_1024_boundary);
    RUN_TEST(test_cipher_open_fed_byte_by_byte);
    RUN_TEST(test_cipher_open_two_and_a_half_frames);
    RUN_TEST(test_cipher_open_rejects_bad_tag);
    RUN_TEST(test_pair_verify_error2_means_tv_no_longer_paired);
    RUN_TEST(test_cipher_open_rejects_oversize_frame);
    RUN_TEST(test_steps_must_run_in_order);
    RUN_TEST(test_pair_verify_m4_error2_means_tv_no_longer_paired);
    RUN_TEST(test_bplist_round_trip_all_types);
    RUN_TEST(test_bplist_decodes_tv_setup_reply);
    RUN_TEST(test_bplist_decodes_stream_reply);
    RUN_TEST(test_bplist_decodes_nested_playbackinfo);
    RUN_TEST(test_bplist_reencodes_insert_queue_item);
    RUN_TEST(test_bplist_decodes_all_fixtures);
    RUN_TEST(test_bplist_rejects_truncated);
    RUN_TEST(test_bplist_rejects_cycle_and_deep_nesting);
    RUN_TEST(test_bplist_encoder_matches_plistlib_golden);
    RUN_TEST(test_bplist_survives_corrupted_body);
    RUN_TEST(test_bplist_dates_bad_ascii_and_repeated_keys);
    RUN_TEST(test_bplist_payload_budget);
    RUN_TEST(test_setup_session_body_has_required_keys);
    RUN_TEST(test_setup_stream_body_matches_capture_shape);
    RUN_TEST(test_insert_item_keys);
    RUN_TEST(test_request_framing);
    RUN_TEST(test_event_state_fixtures);
    RUN_TEST(test_event_info_response_status);
    RUN_TEST(test_event_info_response_corner_cases);
    RUN_TEST(test_event_error);
    RUN_TEST(test_event_split_across_reads_and_two_in_one);
    RUN_TEST(test_event_lowercase_headers);
    RUN_TEST(test_hls_detection_case_and_query);
    RUN_TEST(test_start_failure_text);
    RUN_TEST(test_store_round_trip);
    RUN_TEST(test_store_rejects_wrong_shapes);
    RUN_TEST(test_store_keeps_unknown_tvs_entries_valid);
    RUN_TEST(test_store_dump_survives_non_utf8_id);
    RUN_TEST(test_store_ensure_identity_is_uuid_v4);
    RUN_TEST(test_store_open_failure_is_missing_only_for_enoent);
    RUN_TEST(test_store_read_file_tells_missing_from_damaged);
    RUN_TEST(test_store_write_file_backs_up_nothing_when_missing_or_good);
    RUN_TEST(test_store_write_file_keeps_a_damaged_file);
    RUN_TEST(test_store_write_file_keeps_a_damaged_file_when_backup_fails);
#ifndef _WIN32
    RUN_TEST(test_store_write_file_refuses_when_the_old_file_cannot_be_read);
#endif
    RUN_TEST(test_start_gate_fresh_start_is_immediate);
    RUN_TEST(test_start_gate_replacing_waits_for_playing_to_hold);
    RUN_TEST(test_start_gate_replacing_resumes_after_a_late_pause);
    RUN_TEST(test_start_gate_gives_in_to_a_lasting_pause);
    RUN_TEST(test_start_gate_repeats_a_lost_resume);
    RUN_TEST(test_start_gate_rebuffering_restarts_the_second);
    return UNITY_END();
}
