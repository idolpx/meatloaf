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

// Sonos driver: UPnP AVTransport (SOAP over HTTP on port 1400).
#pragma once
#include "cast_driver.h"

class SonosDriver : public CastDriver
{
public:
    explicit SonosDriver(CastDevice dev) : dev_(std::move(dev)) {}

    CastResult play(const CastMedia &m) override;
    CastResult pause() override;
    CastResult resume() override;
    CastResult stop() override;
    CastResult seekTo(int32_t sec) override;
    CastResult seekBy(int32_t sec) override;
    CastResult fastForward(int32_t sec) override { return seekBy(sec); }
    CastResult rewind(int32_t sec) override { return seekBy(-sec); }
    CastResult next() override;
    CastResult previous() override;
    CastResult status(CastStatus &st) override;
    CastResult setVolume(int32_t level) override;
    CastResult stepVolume(int32_t delta) override;
    CastResult setMuted(bool muted) override;
#if !defined(DISABLE_WS) // MEATLOAF-GATE
    // An alert over the current audio: the local WebSocket API's audioClip:1.
    CastResult clip(const CastMedia &m, int32_t volume) override;
#endif

private:
    // One AVTransport action bounded by the absolute deadline (esp_timer ms); response body to `out`.
    CastResult action(const char *name, const std::string &args, std::string *out, int64_t deadline_ms,
                      bool rendering = false);
    CastResult seekAbs(int32_t sec, int64_t deadline_ms);

    CastDevice dev_;
    std::string household_; // learnt on the first clip, kept for the driver's life
    std::string player_;
};
