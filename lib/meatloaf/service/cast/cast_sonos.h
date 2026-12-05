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

private:
    // One AVTransport action bounded by the absolute deadline (esp_timer ms); response body to `out`.
    CastResult action(const char *name, const std::string &args, std::string *out, int64_t deadline_ms,
                      bool rendering = false);
    CastResult seekAbs(int32_t sec, int64_t deadline_ms);

    CastDevice dev_;
};
