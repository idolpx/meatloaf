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

// MRP (MediaRemote) over the AirPlay 2 data channel: framing, the messages
// Meatloaf sends and a model of what the TV says is playing. After pyatv
// (MIT), protocols/mrp and protocols/airplay/channels.py. Pure, no I/O.
#if !defined(DISABLE_CAST) && !defined(DISABLE_AIRPLAY2) && !defined(MIN_CONFIG) // MEATLOAF-GATE
#pragma once

#include "cast_driver.h"
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#define YOUTUBE_APP "com.google.ios.youtube" // the YouTube app on tvOS

// Frame: [size BE32, with this 32-byte header]["sync"|"rply" + 8 zero][command 4][seqno BE64][0 x4][bplist]
std::string mrpFrame(const std::string &protobuf, uint64_t seqno);
std::string mrpFrameReply(uint64_t seqno);

enum class MrpNext { None, Frame, Failed };
// Takes one frame off buf; messages = its protobuf messages (none when the
// payload is not understood). A sync wants mrpFrameReply(seqno). Failed leaves
// buf as it is: the channel is out of step and has to be closed.
MrpNext mrpNextFrame(std::string &buf, std::vector<std::string> &messages, bool &is_sync, uint64_t &seqno);

// id: the message's identifier, which the TV's answer repeats.
std::string mrpDeviceInfo(const std::string &client_id, const std::string &id);
std::string mrpConnected();
// Artwork updates on, the rest off. tvOS 27.4 tells nothing of what is playing without that one;
// the pictures themselves come only when asked for.
std::string mrpUpdatesConfig(const std::string &id);
enum class MrpCommand { Play = 1, Pause = 2, Stop = 4, SeekTo = 45 };
std::string mrpCommand(MrpCommand c, const std::string &id, double position = -1);

struct MrpPlaying {
    std::string app, title;
    CastState state = CastState::Idle;
    double position = -1, duration = -1; // seconds, -1 unknown; duration may be 0 or INFINITY = live
    bool rate_zero = false;              // the TV reported a playback rate of 0
    bool hasItem() const { return !title.empty() || duration > 0; }
};

class MrpModel {
public:
    struct Result { bool got = false; int error = 0; }; // sendError or handlerReturnStatus, 0 = ok
    void message(const std::string &protobuf, int64_t now_ms);
    MrpPlaying playing(int64_t now_ms) const; // the active app
    // That app's announced player, else its default one, else the last one heard of.
    MrpPlaying app(const char *bundle_id, int64_t now_ms) const;
    bool takeResult(const std::string &id, Result &r);
    // A seek sent to the active app: its target is the position until the TV reports one stamped
    // after it, or for 3 s.
    void seeked(double position, int64_t now_ms);

private:
    // Only the queue's current item: the others never show, since the place
    // in the queue moves only with a new queue.
    struct Item {
        std::string id, title;
        double duration = -1, elapsed = -1, stamp = -1, rate = 0;
        bool rate_zero = false;            // a rate of 0 was reported, not the default
        double seek = -1;                  // a sent seek's target, until reported
        int64_t seek_at = 0;               // local ms it was sent
        double seek_tv = -1;               // ... and TV time, -1 unknown
    };
    struct Player {
        std::string app, id;
        bool announced = false, has_item = false;
        CastState state = CastState::Idle;
        Item item;
    };
    struct Pb;
    Player &touch(const std::string &app, const std::string &id);
    Player &touch(Pb path);
    const Player *find(const std::string &app) const;
    static double positionAt(const Item &item, double tv_time);
    void merge(Item &item, Pb metadata, int64_t now_ms);
    void clock(double tv_time, int64_t now_ms);

    std::vector<Player> players_; // the one heard of last is at the end
    std::string active_;
    std::vector<std::pair<std::string, int>> results_;
    bool clock_set_ = false;
    double clock_ = 0; // TV time (seconds since 2001) minus local time, at least
};
// One per TV; outlives the channel. Decides what to report while a YouTube
// link starts and afterwards.
class YouTubeWatch {
public:
    void begin(const MrpPlaying &before, int64_t now_ms); // the link was accepted
    void end();                                           // stop, or an ordinary link
    bool active() const { return active_; }
    bool seen() const { return seen_; } // the video was reported at least once
    // p = the YouTube app's state, or nullptr when it is not known (no MRP connection).
    CastStatus status(const MrpPlaying *p, int64_t now_ms);

private:
    bool active_ = false, seen_ = false;
    int64_t begun_ = 0;
    MrpPlaying before_;
};

// Absolute target in seconds, -1 when it cannot be seeked (err set).
// relative: offset is added to the position. mine = the app our link plays in.
int32_t mrpSeekTarget(const MrpPlaying &p, const char *mine, int32_t offset, bool relative, std::string &err);
#endif // MEATLOAF-GATE
