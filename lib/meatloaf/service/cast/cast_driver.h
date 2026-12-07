// cast:// player driver interface
#pragma once
#include <cstdint>
#include <string>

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
    bool audio = false;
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
