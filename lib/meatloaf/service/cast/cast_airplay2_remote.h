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

// The other connections to a tvOS Apple TV: Companion, which wakes it and opens links in its apps,
// and MRP, which reports and controls what it plays. The flows follow pyatv's protocols/companion,
// protocols/mrp and protocols/airplay/ap2_session.py (MIT).
#if !defined(DISABLE_CAST) && !defined(DISABLE_AIRPLAY2) && !defined(MIN_CONFIG) // MEATLOAF-GATE
#pragma once

#include "cast_airplay2.h"
#include "cast_companion_proto.h"
#include "cast_driver.h"
#include "cast_hap.h"
#include "cast_mrp_proto.h"
#include "network/tcp.h"

#include <cstdint>
#include <string>

#define COMPANION_NOT_OPENED "apple tv did not open this link"
#define MRP_REFUSED "apple tv refused the command"
#define YOUTUBE_APP "com.google.ios.youtube"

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

// MRP over an AirPlay 2 session of its own, for remote control alone; it runs next to one that
// plays and does not touch it. Locking, deadlines and the broker's part are AirPlay2MSession's.
class AirPlay2RemoteSession : public AirPlay2MSession
{
public:
    AirPlay2RemoteSession(std::string host, uint16_t port = 7000) : AirPlay2MSession(host, port, getScheme()) {}
    ~AirPlay2RemoteSession() override;

    static std::string getScheme() { return "airplay2mrp"; }

    // Does nothing when open, opens it again when the TV closed it. Never starts a PIN: a TV that
    // does not know us answers AP2_UNPAIRED. Ok = the TV has told what it is playing.
    CastResult openRemote(int64_t deadline_ms);
    // Goes to the app in front; waits for the TV's answer.
    CastResult send(MrpCommand c, double position, int64_t deadline_ms);
    // What the TV shows, and what one app does. out is only set when the answer is Ok: with the
    // connection lost nothing is known.
    CastResult playing(MrpPlaying &out, int64_t deadline_ms);
    CastResult app(const char *bundle_id, MrpPlaying &out, int64_t deadline_ms);
    bool keep_alive() override;

protected:
    void closeAll() override;

private:
    struct Use; // the lock, and busy for the broker
    CastResult setupData(int64_t deadline_ms);
    // Sends a message and waits for the one that repeats its id.
    bool exchange(const std::string &protobuf, const std::string &id, std::string &err, int64_t deadline_ms);
    bool sendData(const std::string &frame, int64_t deadline_ms);
    int readData(int64_t deadline_ms); // -1 broken, 0 nothing there, 1 read some
    bool drain(int64_t deadline_ms);   // false when the connection is over, which closes it

    MeatSocket data_;
    std::unique_ptr<HapCipher> datac_;
    std::string databuf_;   // plaintext not yet parsed (capped)
    uint64_t seqno_ = 0;
    std::string wait_id_;   // the answer exchange() waits for
    bool answered_ = false;
    MrpModel model_;
};
#endif // MEATLOAF-GATE
