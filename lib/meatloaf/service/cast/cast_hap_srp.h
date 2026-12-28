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

// SRP-6a client for HAP pair-setup: RFC 5054 3072-bit group, SHA-512, user
// "Pair-Setup". Hashing follows srptools 1.0.1 as pyatv drives it (the salt is
// hashed raw; S, A, B and the XOR term inside M1/M2 as minimal big-endian
// integers), because that is what Apple TVs accept. Only the public
// mbedtls_mpi API is used, so the ESP32 hardware bignum acceleration applies.
#if !defined(DISABLE_CAST) && !defined(DISABLE_AIRPLAY2) && !defined(MIN_CONFIG) // MEATLOAF-GATE
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

struct HapSrpClient;  // opaque; heap-allocated

// a: 32-byte client private value, nullptr = random. Returns nullptr on a bad B
// (B mod N == 0) or on an allocation failure.
HapSrpClient *hapSrpStart(const uint8_t salt[16], const uint8_t *B, size_t bn,
                          const std::string &pin, const uint8_t *a);
// A (384 bytes), M1 proof (64), session key K (64); valid after a successful start.
const std::vector<uint8_t> &hapSrpA(const HapSrpClient *c);
const uint8_t *hapSrpProof(const HapSrpClient *c);
const uint8_t *hapSrpKey(const HapSrpClient *c);
bool hapSrpVerifyServer(const HapSrpClient *c, const uint8_t *M2, size_t n);
void hapSrpFree(HapSrpClient *c);
#endif // MEATLOAF-GATE
