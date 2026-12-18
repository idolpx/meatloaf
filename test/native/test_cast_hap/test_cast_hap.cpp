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

#include <unity.h>
#include <cstdio>
#include <cstring>
#include <string>
#include "cast_hap_crypto.h"
#include "cast_hap_srp.h"
#include "fixtures/srp_vector.h"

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

void setUp() {}
void tearDown() {}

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
    RUN_TEST(test_srp_rejects_wrong_server_proof);
    RUN_TEST(test_srp_rejects_zero_B);
    RUN_TEST(test_srp_pin_is_a_string);
    return UNITY_END();
}
