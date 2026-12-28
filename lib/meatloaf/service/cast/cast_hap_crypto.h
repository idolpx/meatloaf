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

// HAP (HomeKit Accessory Protocol) crypto primitives for AirPlay 2 pairing,
// over Monocypher. Fixed-size arrays; bool = success.
#if !defined(DISABLE_CAST) && !defined(DISABLE_AIRPLAY2) && !defined(MIN_CONFIG) // MEATLOAF-GATE
#pragma once

#include <cstddef>
#include <cstdint>

void hapSha512(const uint8_t *in, size_t n, uint8_t out[64]);
void hapHmacSha512(const uint8_t *key, size_t kn, const uint8_t *in, size_t n, uint8_t out[64]);
// RFC 5869 over HMAC-SHA512; salt and info are ASCII strings, as HAP uses them.
void hapHkdfSha512(const uint8_t *ikm, size_t n, const char *salt, const char *info, uint8_t *out, size_t outn);

void hapX25519Public(const uint8_t sk[32], uint8_t pk[32]);
// False when the result is all zero (a low-order peer point).
bool hapX25519Shared(const uint8_t sk[32], const uint8_t peer[32], uint8_t shared[32]);

void hapEd25519Public(const uint8_t seed[32], uint8_t pk[32]);
void hapEd25519Sign(const uint8_t seed[32], const uint8_t *msg, size_t n, uint8_t sig[64]);
bool hapEd25519Verify(const uint8_t pk[32], const uint8_t *msg, size_t n, const uint8_t sig[64]);

// RFC 8439 ChaCha20-Poly1305. out may equal in.
void hapSeal(const uint8_t key[32], const uint8_t nonce[12], const uint8_t *aad, size_t an,
             const uint8_t *in, size_t n, uint8_t *out, uint8_t tag[16]);
// False (and out untouched) when the tag does not verify.
bool hapOpen(const uint8_t key[32], const uint8_t nonce[12], const uint8_t *aad, size_t an,
             const uint8_t *in, size_t n, const uint8_t tag[16], uint8_t *out);

// Four zero bytes, then the 8-byte ASCII label (e.g. "PS-Msg05").
void hapNonce(const char *label, uint8_t nonce[12]);
// Four zero bytes, then the counter little-endian.
void hapCounterNonce(uint64_t counter, uint8_t nonce[12]);

void hapRandom(uint8_t *out, size_t n);
void hapSetRandom(void (*fn)(uint8_t *, size_t));
#endif // MEATLOAF-GATE
