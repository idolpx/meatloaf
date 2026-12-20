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

// The other connections to a tvOS Apple TV: Companion, which wakes it and opens links in its apps.
// The flow (pair-verify, _systemInfo, _sessionStart, commands by xid) follows pyatv's
// protocols/companion (MIT).
#if !defined(DISABLE_CAST) && !defined(DISABLE_AIRPLAY2) && !defined(MIN_CONFIG) // MEATLOAF-GATE
#pragma once

#include "cast_companion_proto.h"
#include "cast_driver.h"
#include "cast_hap.h"
#include "network/tcp.h"

#include <cstdint>
#include <string>

#define COMPANION_NOT_OPENED "apple tv did not open this link"

// One command's worth of a Companion connection; lives on the calling task. Deadlines are
// absolute, in esp_timer milliseconds.
class CompanionLink
{
public:
    CompanionLink(std::string ip, uint16_t port);
    ~CompanionLink();
    CompanionLink(const CompanionLink &) = delete;
    CompanionLink &operator=(const CompanionLink &) = delete;

    // Connect, pair-verify, _systemInfo, _sessionStart.
    bool open(const HapIdentity &me, const HapPeer &peer, std::string &err, int64_t deadline_ms);
    // The TCP connection was made, whatever came after it.
    bool connected() const { return connected_; }
    // False with the TV's own error text, or when no reply came.
    bool request(const char *name, const BValue &content, BValue &reply, std::string &err, int64_t deadline_ms);
    // Wakes the TV and opens the video in its YouTube app, retrying while the TV is still waking.
    CastResult openYouTube(const std::string &id, int64_t deadline_ms);

private:
    bool verify(const HapIdentity &me, const HapPeer &peer, std::string &err, int64_t deadline_ms);
    bool send(CompanionFrame type, const std::string &payload, std::string &err, int64_t deadline_ms);
    bool readFrame(uint8_t &type, std::string &payload, std::string &err, int64_t deadline_ms);
    bool lost(std::string &err, const char *why); // closes the connection; always false

    std::string ip_;
    uint16_t port_;
    MeatSocket sock_;
    CompanionCodec codec_;
    int64_t xid_ = 0;
    bool connected_ = false;
};
#endif // MEATLOAF-GATE
