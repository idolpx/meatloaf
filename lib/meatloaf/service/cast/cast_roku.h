// Roku ECP driver (HTTP on port 8060).
#pragma once
#include "cast_driver.h"

class RokuDriver : public CastDriver
{
public:
    explicit RokuDriver(CastDevice dev) : dev_(std::move(dev)) {}

    CastResult play(const CastMedia &m) override;
    CastResult pause() override { return setPlaying(false); }
    CastResult resume() override { return setPlaying(true); }
    CastResult stop() override;
    CastResult seekTo(int32_t) override { return CastResult::Fail("seek not supported"); }
    CastResult seekBy(int32_t) override { return CastResult::Fail("seek not supported"); }
    CastResult fastForward(int32_t) override { return key("Fwd"); }
    CastResult rewind(int32_t) override { return key("Rev"); }
    CastResult status(CastStatus &st) override;

private:
    CastResult setPlaying(bool want);
    CastResult key(const char *k);
    // One bounded request (3 s); body of a GET goes to `out`.
    CastResult request(bool post, const std::string &path, std::string *out);

    CastDevice dev_;
    std::string last_source_; // Roku does not report what it plays
};
