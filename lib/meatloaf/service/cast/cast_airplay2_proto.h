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

// Message builders and parsers for tvOS AirPlay 2 queue playback.
// Origin: message shapes and header values follow node-appletv-remote
// (src/airplay-playback.ts, src/raop/airplay2.ts), MIT, Copyright Ted Slesinski.
#if !defined(DISABLE_CAST) && !defined(DISABLE_AIRPLAY2) && !defined(MIN_CONFIG) // MEATLOAF-GATE
#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>
#include "cast_bplist.h"
#include "cast_driver.h"

// "METHOD uri proto\r\nCSeq..headers..Content-Type/Content-Length\r\n\r\nbody"
std::string airplay2Request(const std::string &method, const std::string &uri, const char *proto,
                            int cseq, const std::vector<std::pair<std::string, std::string>> &headers,
                            const std::string &body, const std::string &content_type);
std::string airplay2SetupSessionBody(const std::string &mac, const std::string &session_uuid, uint16_t timing_port);
std::string airplay2SetupStreamBody(const std::string &channel_uuid, const std::string &client_uuid);
// A session for remote control alone (MRP), next to one that plays. Values as pyatv (MIT) sends them.
std::string airplay2SetupRemoteBody(const std::string &mac, const std::string &session_uuid);
std::string airplay2SetupDataStreamBody(const std::string &channel_uuid, const std::string &client_uuid, int64_t seed);
// bplist of {params:{data:<bplist of data>}}
std::string airplay2Command(const BValue &data);
BValue airplay2InsertItem(const std::string &url, const std::string &item_uuid);
BValue airplay2SetRate(double rate);
BValue airplay2PlaybackInfoRequest(int64_t message_id);
BValue airplay2ActionAtItemEnd();

// Event channel: removes ONE complete request (headers + Content-Length body) from buf,
// returns its body and a 200 reply echoing CSeq/Server. False when buf holds no complete
// request yet (left untouched) or when it is malformed (buf is then cleared).
bool airplay2NextEvent(std::string &buf, std::string &body, std::string &reply);

struct Airplay2Event
{
    enum Kind { None, State, InfoResponse, Error } kind = None;
    std::string state;
    int64_t message_id = 0;
    CastStatus status;
    std::string error;
};
Airplay2Event airplay2ParseEvent(const std::string &body);

bool airplay2IsHls(const std::string &url);
std::string airplay2StartFailure(const std::string &url);

// When has a queued link really started? A TV that is still shutting down the session it
// replaces pauses the player a moment later, which would leave the NEW video paused at 0. So
// while replacing, a pause is answered with play again (Resume, at most 3 times, repeated when
// the pause lasts) and `playing` must hold for settle_ms; after 3 a lasting pause is accepted.
// Without a replaced session the first playing or paused counts.
class Airplay2StartGate
{
public:
    enum Step { Wait, Resume, Started };
    explicit Airplay2StartGate(bool replacing) : replacing_(replacing) {}
    // started: the TV has reported playing or paused; state: its last reported state;
    // paused: it pushed a pause since the last call, even if another state followed.
    Step step(bool started, const std::string &state, bool paused, int64_t now_ms);

private:
    static const int64_t settle_ms = 1000;
    static const int max_resumes = 3;
    bool replacing_;
    int resumes_ = 0;
    int64_t since_ = 0; // when the current state began, or the last resume
    std::string state_;
};
#endif // MEATLOAF-GATE
