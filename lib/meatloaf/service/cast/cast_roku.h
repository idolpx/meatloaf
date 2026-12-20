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

    // YouTube plays in its app (837); any other link in Meatloaf Player, which is checked for and
    // installed (developer mode, password) on the first such play of this driver.
    CastResult play(const CastMedia &m) override;
    CastResult pause() override { return setPlaying(false); }
    CastResult resume() override { return setPlaying(true); }
    CastResult stop() override;
    // Seeking needs Meatloaf Player in front (ECP input events); other channels have no seek.
    CastResult seekTo(int32_t sec) override;
    CastResult seekBy(int32_t sec) override;
    CastResult fastForward(int32_t sec) override;
    CastResult rewind(int32_t sec) override;
    CastResult next() override { return CastResult::Fail("next not supported on roku"); }
    CastResult previous() override { return CastResult::Fail("prev not supported on roku"); }
    CastResult status(CastStatus &st) override;
    // ECP has only volume keys (acted on by Roku TVs, and by others over HDMI-CEC): no level,
    // no readback, and mute is a toggle.
    CastResult setVolume(int32_t) override { return CastResult::Fail("roku can only step volume"); }
    CastResult stepVolume(int32_t delta) override;
    CastResult setMuted(bool) override { return key("VolumeMute", budget()); }
    CastResult installPlayer(const std::string &password) override;

private:
    static int64_t budget();
    CastResult setPlaying(bool want);
    CastResult key(const char *k, int64_t deadline_ms);
    // One request bounded by the absolute deadline (esp_timer ms); GET body goes to `out`.
    CastResult request(bool post, const std::string &path, std::string *out, int64_t deadline_ms);
    // Status; `ours` (when given) says Meatloaf Player is the channel in front.
    CastResult statusBy(CastStatus &st, int64_t deadline_ms, bool *ours = nullptr);
    // Seek within Meatloaf Player: absolute, or relative to the current position.
    CastResult seekWithin(int32_t sec, bool relative);
    // Developer mode on and the current Meatloaf Player installed (installing it if needed).
    CastResult ensurePlayer(int64_t deadline_ms);
    CastResult install(const std::string &password, int64_t deadline_ms);
    static std::string savedPassword(const std::string &serial);
    static void savePassword(const std::string &serial, const std::string &password);

    CastDevice dev_;
    std::string last_source_; // Roku does not report what it plays
    std::string last_plugin_; // channel id we launched (837 YouTube, dev Meatloaf Player)
    std::string serial_;      // from /query/device-info, keys the saved password
    bool player_ready_ = false;   // developer mode + current player verified for this driver
    bool last_image_ = false;     // the last play was an image
    bool showing_image_ = false;  // the last status found that image still in front
};
