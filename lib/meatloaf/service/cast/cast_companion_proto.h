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

// Companion (tvOS remote) framing and OPACK messages, after pyatv
// (MIT) protocols/companion. Frame: [type][len big-endian 24][payload]; once
// encrypted a non-empty payload carries a 16-byte tag and the header is the
// AAD. The AEAD nonce is a 12-byte little-endian counter per direction (the
// counter in bytes 0-7), NOT hapCounterNonce's layout.
#if !defined(DISABLE_CAST) && !defined(DISABLE_AIRPLAY2) && !defined(MIN_CONFIG) // MEATLOAF-GATE
#pragma once

#include "cast_bplist.h"
#include <cstddef>
#include <cstdint>
#include <string>

enum class CompanionFrame : uint8_t { PVStart = 5, PVNext = 6, Opack = 8 };

class CompanionCodec {
public:
    ~CompanionCodec();
    // HKDF-SHA512, salt "", infos "ClientEncrypt-main" (write), "ServerEncrypt-main" (read).
    void enableEncryption(const uint8_t shared[32]);
    // Same, with the two infos swapped: the peer's side, for tests.
    void enableEncryptionPeer(const uint8_t shared[32]);
    std::string seal(CompanionFrame type, const std::string &payload);
    // False: over 64 KB buffered, or failed before.
    bool feed(const uint8_t *p, size_t n);
    enum class Next { None, Frame, Failed };
    // Failed on a bad tag (or a frame that cannot hold one) and from then on.
    Next next(uint8_t &type, std::string &payload);

private:
    void setKeys(const uint8_t shared[32], const char *wr, const char *rd);
    bool enc_ = false, failed_ = false;
    uint8_t wkey_[32] = {}, rkey_[32] = {};
    uint64_t wctr_ = 0, rctr_ = 0;
    std::string buf_;
};

std::string companionPairVerify(const std::string &tlv, bool first);
bool companionPairingData(const std::string &payload, std::string &tlv);
std::string companionRequest(const char *name, const BValue &content, int64_t xid);
// True when payload is the reply to xid; err is its "_em" or "".
bool companionReply(const std::string &payload, int64_t xid, BValue &content, std::string &err);
BValue companionSystemInfo(const std::string &client_id, const std::string &mac);
BValue companionSessionStart(uint32_t sid);
BValue companionWake();   // sent as "_hidC"
BValue companionLaunch(const std::string &url);   // sent as "_launchApp"
// apps: reply to "FetchLaunchableApplicationsEvent", {bundle id: name}.
bool companionHasApp(const BValue &apps, const char *bundle_id);
#endif // MEATLOAF-GATE
