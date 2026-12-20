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

// HAP pair-setup, pair-verify and the encrypted-frame cipher AirPlay 2 uses,
// as one client. TLV8 framing, message order and HKDF labels follow pyatv's
// auth/hap_srp.py (the controller side); unlike pyatv this also verifies the
// accessory's signature in pair-setup M6.
#if !defined(DISABLE_CAST) && !defined(DISABLE_AIRPLAY2) && !defined(MIN_CONFIG) // MEATLOAF-GATE
#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

struct HapSrpClient;

// Values longer than 255 bytes are split into 255-byte items; an empty value
// is one zero-length item.
std::string tlv8Encode(const std::vector<std::pair<uint8_t, std::string>> &items);
// Same-type runs are joined. False on a truncated item.
bool tlv8Decode(const std::string &in, std::map<uint8_t, std::string> &out);

struct HapIdentity { std::string id; uint8_t seed[32]; uint8_t pk[32]; };  // ours
struct HapPeer     { std::string id; uint8_t pk[32]; };                     // the TV

// One pairing attempt; heap-allocate it. A 4-digit PIN is shown on the TV.
class HapPairSetup {
public:
    HapPairSetup(const HapIdentity &me, const std::string &pin);
    ~HapPairSetup();
    HapPairSetup(const HapPairSetup &) = delete;
    HapPairSetup &operator=(const HapPairSetup &) = delete;
    std::string m1();
    bool m2(const std::string &body, std::string &m3, std::string &err);
    bool m4(const std::string &body, std::string &m5, std::string &err);
    bool m6(const std::string &body, HapPeer &peer, std::string &err);
private:
    HapIdentity me_;
    std::string pin_;
    HapSrpClient *srp_ = nullptr;
    uint8_t sessionKey_[32] = {0};
    uint8_t controllerX_[32] = {0};
    uint8_t accessoryX_[32] = {0};
    int step_ = 0;  // last message handled: 0, 2, 4
};

class HapPairVerify {
public:
    HapPairVerify(const HapIdentity &me, const HapPeer &peer);
    ~HapPairVerify();
    std::string m1();
    bool m2(const std::string &body, std::string &m3, std::string &err);
    bool m4(const std::string &body, std::string &err);
    const uint8_t *shared() const { return shared_; }
private:
    HapIdentity me_;
    HapPeer peer_;
    uint8_t sk_[32] = {0}, pub_[32] = {0}, tvPub_[32] = {0};
    uint8_t shared_[32] = {0};
    bool gotM2_ = false;
};

// One direction pair of a connection: ≤1024-byte frames, [len LE16][data][tag].
// maxFrame: the largest to accept; the MRP data channel gets whole messages in one frame.
class HapCipher {
public:
    HapCipher(const uint8_t *shared, const char *salt, const char *writeInfo, const char *readInfo,
              size_t maxFrame = 1024);
    ~HapCipher();
    std::string seal(const std::string &plain);
    // Appends decrypted bytes to out and keeps any partial frame inside. False on
    // a bad tag, and the cipher stays failed.
    bool open(const uint8_t *data, size_t n, std::string &out);
private:
    uint8_t wkey_[32], rkey_[32];
    const size_t maxFrame_;
    uint64_t wcount_ = 0, rcount_ = 0;
    std::string pending_;
    bool failed_ = false;
};
#endif // MEATLOAF-GATE
