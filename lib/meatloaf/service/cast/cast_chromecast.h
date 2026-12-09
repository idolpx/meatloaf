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

// Chromecast driver (CastV2 over TLS on port 8009). Protocol notes are in cast_drivers.h.
#pragma once
#include "cast_chromecast_json.h"
#include "cast_driver.h"
#include "cast_v2.h"
#include "network/tcp.h"

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include <atomic>
#include <memory>
#include <string>

// One TLS control connection per device, kept by SessionBroker while a stream holds it.
//
// Two tasks use it: the IEC task runs commands, the broker task (core 0) runs keep_alive() and
// may reconnect or disconnect it. EVERY socket use takes the session's mutex. It is RECURSIVE:
// a command holds it for its whole sequence (so the keep-alive drain cannot swallow a reply the
// command is waiting for) while the send/receive helpers take it again themselves.
//
// Deadlines are absolute, in esp_timer milliseconds.
class ChromecastMSession : public TCPSMSession
{
public:
    ChromecastMSession(std::string host, uint16_t port = 8009);
    ~ChromecastMSession() override;

    static std::string getScheme() { return "ccast"; }

    bool lock(uint32_t wait_ms);
    void unlock();

    bool connect() override;
    void disconnect() override;
    bool keep_alive() override;

    enum class Rx { Frame, Timeout, Dead };

    int32_t nextRequestId();
    // Connected and the virtual connection to receiver-0 opened. Reconnects when the TLS
    // connection was lost.
    bool ensureReceiver(int64_t deadline_ms);
    // Open the virtual connection to an application's transport (once per connection).
    bool join(const std::string &transport, int64_t deadline_ms);
    bool send(const CastV2Message &msg, int64_t deadline_ms);
    // Next frame of any kind. A PING is answered and a CLOSE of a virtual connection we opened
    // is noted before the frame is handed back.
    Rx receive(CastV2Message &out, int64_t deadline_ms);
    // Send, then read frames until one on the same namespace carries `request_id`. Its payload
    // (a status or an error reply - the caller checks the type) goes to `reply`. False on a
    // timeout, a dead connection, or the addressed app/receiver closing; lastError() says which.
    bool request(const CastV2Message &msg, int32_t request_id, std::string &reply, int64_t deadline_ms);
    const std::string &lastError() const { return last_error_; }

    static constexpr const char *SENDER = "sender-0";
    static constexpr const char *RECEIVER = "receiver-0";

private:
    void resetProtocol();
    void drop();
    void handle(const CastV2Message &m, int64_t deadline_ms);

    SemaphoreHandle_t mutex_ = nullptr;
    std::string rx_;          // bytes read but not yet a whole frame
    bool receiver_open_ = false;
    std::string joined_;      // transport we sent CONNECT to on this connection
    std::atomic<int32_t> next_id_{1};
    std::string last_error_;
    int64_t last_rx_ms_ = 0;  // the receiver PINGs every 5 s; silence past that means it is gone
};

#define CC_LAUNCH_WAIT_MS 6000 // default media receiver: launch reply + transport (was 3 s + 3 s)

class ChromecastDriver : public CastDriver
{
public:
    explicit ChromecastDriver(CastDevice dev) : dev_(std::move(dev)) {}
    ~ChromecastDriver() override;

    CastResult play(const CastMedia &m) override;
    CastResult pause() override { return control("PAUSE", false, 0); }
    CastResult resume() override { return control("PLAY", false, 0); }
    CastResult next() override { return control("NEXT", false, 0); }
    CastResult previous() override { return control("PREV", false, 0); }
    CastResult stop() override { return control("STOP", false, 0); }
    CastResult seekTo(int32_t sec) override { return control("SEEK", false, sec); }
    CastResult seekBy(int32_t sec) override { return control("SEEK", true, sec); }
    CastResult fastForward(int32_t sec) override { return seekBy(sec); }
    CastResult rewind(int32_t sec) override { return seekBy(-sec); }
    CastResult status(CastStatus &st) override;
    CastResult setVolume(int32_t level) override { return volume(false, level); }
    CastResult stepVolume(int32_t delta) override { return volume(true, delta); }
    CastResult setMuted(bool muted) override;

private:
    class Guard;
    CastResult volume(bool relative, int32_t v);
    CastResult receiverCommand(const std::string &payload, int32_t id, int64_t deadline_ms);
    CastResult acquire(int64_t deadline_ms);
    CastResult receiverStatus(CcReceiver &r, int64_t deadline_ms);
    CastResult mediaStatus(CastStatus &st, int64_t deadline_ms);
    CastResult control(const char *type, bool relative, int32_t sec);
    CastResult launchApp(const char *app_id, CcReceiver &r, int64_t deadline_ms, uint32_t wait_ms = CC_LAUNCH_WAIT_MS);
    CastResult playYouTube(const std::string &video_id);

    CastDevice dev_;
    std::shared_ptr<ChromecastMSession> sess_; // held (see MSession::hold) while this driver lives
    std::string transport_;                    // the media application's transport
    int32_t media_session_id_ = -1;            // -1 = no live media session
    bool last_image_ = false;                  // the last play showed a picture
    std::string last_image_src_;               // ... and this was its link
};
