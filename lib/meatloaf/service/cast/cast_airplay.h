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

// AirPlay 1 driver (Apple TV 2nd/3rd gen, no pairing). Protocol notes are in cast_drivers.h.
#pragma once
#include "cast_driver.h"
#include "network/tcp.h"

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include <memory>
#include <string>

// One HTTP connection per receiver. An AirPlay 1 receiver stops the video when the connection that
// sent /play closes, so the session holds itself (MSession::hold) from a successful play until a
// status reports idle, and its keep-alive polls /playback-info meanwhile: closing the C64 channel
// leaves the video playing.
//
// Commands run on the IEC task and keep_alive()/disconnect() on the broker task, so every socket
// use takes the session's RECURSIVE mutex. Deadlines are absolute, in esp_timer milliseconds.
class AirPlayMSession : public TCPMSession
{
public:
    AirPlayMSession(std::string host, uint16_t port = 7000);
    ~AirPlayMSession() override;

    static std::string getScheme() { return "airplay"; }

    bool lock(uint32_t wait_ms);
    void unlock();
    void setLabel(const std::string &name, const std::string &model);

    bool connect() override;
    void disconnect() override;
    bool keep_alive() override;

    // One request and its response. A connection found dead before any reply byte is reopened
    // once. False with err set otherwise.
    bool request(const std::string &method, const std::string &path, const std::string &body,
                 const std::string &content_type, int &code, std::string &resp, std::string &err,
                 int64_t deadline_ms);
    // The same for a body streamed from `body`: the head, then `first` (already read, e.g. to
    // check the type), then `body` in 4 KB chunks until `length` bytes went out, then the response.
    // Nothing is buffered whole. A connection found dead while sending the head is reopened once;
    // once the body is being read it is never retried.
    bool requestStream(const std::string &method, const std::string &path, const std::string &content_type,
                       MStream &body, size_t length, const uint8_t *first, size_t first_len, int &code,
                       std::string &resp, std::string &err, int64_t deadline_ms);
    // Hold the session while media is loaded on the receiver. Either way it clears a refused load.
    void playing(bool on, const std::string &source = "");
    // The link last played on this session (kept across a closed and reopened channel).
    std::string source();
    // The status to report for a parsed /playback-info: an idle before anything loaded is a refused
    // load, reported as an error until the next play or stop. Releases the hold once the media has
    // ended or was refused.
    void settle(CastStatus &st);

private:
    enum class Rx { Response, Timeout, Dead };
    Rx receive(int &code, std::string &body, int64_t deadline_ms);
    bool open(int64_t deadline_ms);
    void drop();

    SemaphoreHandle_t mutex_ = nullptr;
    std::string session_id_;
    std::string rx_;
    std::string name_, model_;
    bool playing_ = false;
    bool loaded_ = false;   // a duration or playback was seen since the last play
    std::string failed_;    // the last play was refused by the receiver
    std::string source_;
};

class AirPlayDriver : public CastDriver
{
public:
    explicit AirPlayDriver(CastDevice dev) : dev_(std::move(dev)) {}
    ~AirPlayDriver() override;

    // Each public call forwards to the tvOS (AirPlay 2) driver once this receiver turned out to
    // need pairing; see toTvos().
    CastResult play(const CastMedia &m) override;
    CastResult pause() override;
    CastResult resume() override;
    CastResult stop() override;
    CastResult seekTo(int32_t sec) override;
    CastResult seekBy(int32_t sec) override;
    CastResult fastForward(int32_t sec) override { return seekBy(sec); }
    CastResult rewind(int32_t sec) override { return seekBy(-sec); }
    CastResult status(CastStatus &st) override;
    CastResult pair(const std::string &pin) override;

private:
    CastResult playV1(const CastMedia &m);
    CastResult pauseV1();
    CastResult resumeV1();
    CastResult stopV1();
    CastResult seekToV1(int32_t sec);
    CastResult seekByV1(int32_t sec);
    CastResult statusV1(CastStatus &st);
    // A receiver with no TXT model that answered 401/403/470 is a tvOS Apple TV: from then on
    // every call goes to an AirPlay 2 driver for the same device. False in a build without it.
    bool toTvos();

    CastResult acquire(int64_t deadline_ms);
    // The error for a non-2xx answer; notes a receiver that turned out to need AirPlay 2.
    CastResult refused(int code, const std::string &path);
    // One request; a non-2xx answer becomes airplayHttpError().
    CastResult call(const std::string &method, const std::string &path, int64_t deadline_ms,
                    std::string *resp = nullptr, const std::string &body = "",
                    const std::string &content_type = "");
    CastResult info(CastStatus &st, int64_t deadline_ms);
    // An image link: streamed from an MStream into PUT /photo (JPEG only).
    CastResult showPhoto(const CastMedia &m);

    CastDevice dev_;
    std::shared_ptr<AirPlayMSession> sess_; // held while this driver lives
    bool last_image_ = false;               // the last play showed a photo
    std::string last_image_src_;
    bool want_tvos_ = false;                // a pairing answer from a receiver with no model
    std::shared_ptr<CastDriver> tvos_;      // the AirPlay 2 driver everything goes to then
};
