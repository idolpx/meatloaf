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
    CastResult fastForward(int32_t) override { return key("Fwd", budget()); }
    CastResult rewind(int32_t) override { return key("Rev", budget()); }
    CastResult next() override { return CastResult::Fail("next not supported on roku"); }
    CastResult previous() override { return CastResult::Fail("prev not supported on roku"); }
    CastResult status(CastStatus &st) override;
    // ECP has only volume keys (acted on by Roku TVs, and by others over HDMI-CEC): no level,
    // no readback, and mute is a toggle.
    CastResult setVolume(int32_t) override { return CastResult::Fail("roku can only step volume"); }
    CastResult stepVolume(int32_t delta) override;
    CastResult setMuted(bool) override { return key("VolumeMute", budget()); }

private:
    static int64_t budget();
    CastResult setPlaying(bool want);
    CastResult key(const char *k, int64_t deadline_ms);
    // One request bounded by the absolute deadline (esp_timer ms); GET body goes to `out`.
    CastResult request(bool post, const std::string &path, std::string *out, int64_t deadline_ms);
    CastResult statusBy(CastStatus &st, int64_t deadline_ms);

    CastDevice dev_;
    std::string last_source_; // Roku does not report what it plays
    std::string last_plugin_; // channel id we launched (837 YouTube, 15985 URL)
};
