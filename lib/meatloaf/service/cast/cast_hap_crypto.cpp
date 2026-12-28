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

#if !defined(DISABLE_CAST) && !defined(DISABLE_AIRPLAY2) && !defined(MIN_CONFIG) // MEATLOAF-GATE
#include "cast_hap_crypto.h"

#include <cstring>

#include "monocypher.h"
#include "monocypher-ed25519.h"

#ifdef TEST_NATIVE
#include <cstdio>
#include <cstdlib>
#else
#include <esp_random.h>
#endif

static void (*s_random)(uint8_t *, size_t) = nullptr;

void hapSetRandom(void (*fn)(uint8_t *, size_t)) { s_random = fn; }

void hapRandom(uint8_t *out, size_t n)
{
    if (s_random) { s_random(out, n); return; }
#ifdef TEST_NATIVE
    FILE *f = fopen("/dev/urandom", "rb");
    size_t got = 0;
    if (f) { got = fread(out, 1, n, f); fclose(f); }
    if (got != n) abort(); // never hand back unfilled "random" bytes
#else
    esp_fill_random(out, n);
#endif
}

void hapSha512(const uint8_t *in, size_t n, uint8_t out[64]) { crypto_sha512(out, in, n); }

void hapHmacSha512(const uint8_t *key, size_t kn, const uint8_t *in, size_t n, uint8_t out[64])
{
    crypto_sha512_hmac(out, key, kn, in, n);
}

void hapHkdfSha512(const uint8_t *ikm, size_t n, const char *salt, const char *info, uint8_t *out, size_t outn)
{
    crypto_sha512_hkdf(out, outn, ikm, n,
                       (const uint8_t *)salt, salt ? strlen(salt) : 0,
                       (const uint8_t *)info, info ? strlen(info) : 0);
}

void hapX25519Public(const uint8_t sk[32], uint8_t pk[32]) { crypto_x25519_public_key(pk, sk); }

bool hapX25519Shared(const uint8_t sk[32], const uint8_t peer[32], uint8_t shared[32])
{
    crypto_x25519(shared, sk, peer);
    uint8_t acc = 0;
    for (int i = 0; i < 32; i++) acc |= shared[i];
    if (acc == 0) { crypto_wipe(shared, 32); return false; }
    return true;
}

void hapEd25519Public(const uint8_t seed[32], uint8_t pk[32])
{
    uint8_t sk[64], s[32];
    memcpy(s, seed, 32); // key_pair wipes its seed argument
    crypto_ed25519_key_pair(sk, pk, s);
    crypto_wipe(sk, sizeof sk);
}

void hapEd25519Sign(const uint8_t seed[32], const uint8_t *msg, size_t n, uint8_t sig[64])
{
    uint8_t sk[64], pk[32], s[32];
    memcpy(s, seed, 32);
    crypto_ed25519_key_pair(sk, pk, s);
    crypto_ed25519_sign(sig, sk, msg, n);
    crypto_wipe(sk, sizeof sk);
}

bool hapEd25519Verify(const uint8_t pk[32], const uint8_t *msg, size_t n, const uint8_t sig[64])
{
    return crypto_ed25519_check(sig, pk, msg, n) == 0;
}

// RFC 8439 2.8: poly1305 over aad|pad16|ct|pad16|le64(aad len)|le64(ct len),
// keyed by the first 32 bytes of the ChaCha20 block with counter 0.
static void aeadTag(const uint8_t key[32], const uint8_t nonce[12], const uint8_t *aad, size_t an,
                    const uint8_t *ct, size_t n, uint8_t tag[16])
{
    uint8_t otk[32] = {0};
    crypto_chacha20_ietf(otk, otk, 32, key, nonce, 0);
    crypto_poly1305_ctx c;
    crypto_poly1305_init(&c, otk);
    static const uint8_t zero[16] = {0};
    if (an) crypto_poly1305_update(&c, aad, an);
    if (an % 16) crypto_poly1305_update(&c, zero, 16 - an % 16);
    if (n) crypto_poly1305_update(&c, ct, n);
    if (n % 16) crypto_poly1305_update(&c, zero, 16 - n % 16);
    uint8_t lens[16];
    for (int i = 0; i < 8; i++) {
        lens[i] = (uint8_t)((uint64_t)an >> (8 * i));
        lens[8 + i] = (uint8_t)((uint64_t)n >> (8 * i));
    }
    crypto_poly1305_update(&c, lens, 16);
    crypto_poly1305_final(&c, tag);
    crypto_wipe(otk, sizeof otk);
}

void hapSeal(const uint8_t key[32], const uint8_t nonce[12], const uint8_t *aad, size_t an,
             const uint8_t *in, size_t n, uint8_t *out, uint8_t tag[16])
{
    crypto_chacha20_ietf(out, in, n, key, nonce, 1);
    aeadTag(key, nonce, aad, an, out, n, tag);
}

bool hapOpen(const uint8_t key[32], const uint8_t nonce[12], const uint8_t *aad, size_t an,
             const uint8_t *in, size_t n, const uint8_t tag[16], uint8_t *out)
{
    uint8_t calc[16];
    aeadTag(key, nonce, aad, an, in, n, calc);
    if (crypto_verify16(calc, tag) != 0) return false;
    crypto_chacha20_ietf(out, in, n, key, nonce, 1);
    return true;
}

void hapNonce(const char *label, uint8_t nonce[12])
{
    memset(nonce, 0, 12);
    size_t l = label ? strlen(label) : 0;
    if (l > 8) l = 8;
    memcpy(nonce + 4, label, l);
}

void hapCounterNonce(uint64_t counter, uint8_t nonce[12])
{
    memset(nonce, 0, 12);
    for (int i = 0; i < 8; i++) nonce[4 + i] = (uint8_t)(counter >> (8 * i));
}
#endif // MEATLOAF-GATE
