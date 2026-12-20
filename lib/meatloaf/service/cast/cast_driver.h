// Meatloaf - A Commodore 64/128 multi-device emulator
// https://github.com/idolpx/meatloaf
// Copyright(C) 2020 James Johnston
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

// cast:// player driver interface
#pragma once
#include <cerrno>
#include <cstdint>
#include <string>

// TCP port a device announces for an mDNS service ("_companion-link"), matched by IPv4; 0 = not
// found. Blocks for wait_ms, and up to 2 s more when the mDNS task is slow. Defined in cast.cpp.
uint16_t castFindServicePort(const char *service, const std::string &ip, uint32_t wait_ms);

// What the errno of a failed open says about a stored key file: only ENOENT means there is none.
// After any other failure the file may be fine, so it must not be replaced.
inline bool castKeyFileMissing(int err) { return err == ENOENT; }

enum class CastType { Roku, Chromecast, AppleTV, FireTV, Tizen, Sonos };

inline const char *castTypeTag(CastType t)
{
    switch (t)
    {
    case CastType::Roku: return "roku";
    case CastType::Chromecast: return "ccast";
    case CastType::AppleTV: return "atv";
    case CastType::FireTV: return "ftv";
    case CastType::Tizen: return "tizen";
    case CastType::Sonos: return "sonos";
    }
    return "roku";
}

struct CastDevice
{
    std::string name;
    CastType type = CastType::Roku;
    std::string ip;
    uint16_t port = 0;
    std::string id;
    std::string model; // AirPlay TXT "model" (AppleTV3,2, 4670X ...); empty when not announced
};

// What a link holds, from its extension; Unknown when the extension says nothing.
enum class CastKind { Unknown, Video, Audio, Image };

enum class CastState { Idle, Buffering, Playing, Paused, Error };

struct CastStatus
{
    CastState state = CastState::Idle;
    int32_t position = -1; // -1 = unknown
    int32_t duration = -1;
    std::string source;
    std::string error;
};

struct CastMedia
{
    enum Kind { YouTube, Url } kind = Url;
    std::string value;
    std::string content_type;
    CastKind media = CastKind::Unknown;
    bool audio = false; // media == CastKind::Audio
};

struct CastResult
{
    bool ok = true;
    std::string error;
    static CastResult Ok() { return CastResult(); }
    static CastResult Fail(const std::string &e)
    {
        CastResult r;
        r.ok = false;
        r.error = e;
        return r;
    }
};

class CastDriver
{
public:
    virtual ~CastDriver() = default;
    virtual CastResult play(const CastMedia &) = 0;
    virtual CastResult pause() = 0;
    virtual CastResult resume() = 0;
    virtual CastResult stop() = 0;
    virtual CastResult seekTo(int32_t sec) = 0;
    virtual CastResult seekBy(int32_t sec) = 0;
    virtual CastResult fastForward(int32_t sec) = 0;
    virtual CastResult rewind(int32_t sec) = 0;
    virtual CastResult status(CastStatus &) = 0;
    // Move within the player's queue/playlist. Drivers without one keep the default.
    virtual CastResult next() { return CastResult::Fail("not supported"); }
    virtual CastResult previous() { return CastResult::Fail("not supported"); }
    // Volume as a level 0-100, a step of +/-n, or mute. Drivers without control keep the defaults.
    virtual CastResult setVolume(int32_t) { return CastResult::Fail("volume not supported"); }
    virtual CastResult stepVolume(int32_t) { return CastResult::Fail("volume not supported"); }
    virtual CastResult setMuted(bool) { return CastResult::Fail("volume not supported"); }
    // Install the player app the driver plays links through (Roku: Meatloaf Player) using this
    // developer password. Drivers with no such app keep the default.
    virtual CastResult installPlayer(const std::string &) { return CastResult::Fail("not supported"); }
    // pair [pin]: Apple TV pairing; an empty PIN asks the TV to show one.
    virtual CastResult pair(const std::string &) { return CastResult::Fail("not supported"); }
    // Plays an alert over whatever is playing, without stopping it. volume is
    // 0-100, or -1 for the player's default. Sonos only for now.
    virtual CastResult clip(const CastMedia &, int32_t) { return CastResult::Fail("not supported"); }
};

class UnsupportedCastDriver : public CastDriver
{
public:
    CastResult play(const CastMedia &) override { return nope(); }
    CastResult pause() override { return nope(); }
    CastResult resume() override { return nope(); }
    CastResult stop() override { return nope(); }
    CastResult seekTo(int32_t) override { return nope(); }
    CastResult seekBy(int32_t) override { return nope(); }
    CastResult fastForward(int32_t) override { return nope(); }
    CastResult rewind(int32_t) override { return nope(); }
    CastResult status(CastStatus &s) override
    {
        s.state = CastState::Error;
        s.error = "not supported";
        return CastResult::Ok();
    }

private:
    static CastResult nope() { return CastResult::Fail("not supported"); }
};
