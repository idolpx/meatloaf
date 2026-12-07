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

// Fire TV driver: ADB over TCP 5555. Protocol notes are in cast_drivers.h.
#pragma once
#include "cast_adb.h"
#include "cast_driver.h"
#include "network/tcp.h"

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include <memory>
#include <string>

#define ADB_PORT 5555

enum class AdbAuth { Ready, Pending, KeyNotReady, Failed };

// One ADB connection per TV, kept by SessionBroker while a stream holds it.
//
// The IEC task runs commands and the broker task (core 0) runs keep_alive()/disconnect(), so every
// socket use takes the session's RECURSIVE mutex; a command holds it for its whole sequence.
// Deadlines are absolute, in esp_timer milliseconds.
class FireTvMSession : public TCPMSession
{
public:
    FireTvMSession(std::string host, uint16_t port = ADB_PORT);
    ~FireTvMSession() override;

    static std::string getScheme() { return "adb"; }

    bool lock(uint32_t wait_ms);
    void unlock();

    bool connect() override;
    void disconnect() override;
    bool keep_alive() override;

    // Connected and authorised. A TV that does not know our key is sent it and shows its
    // "Allow debugging?" prompt; the connection is kept so the prompt stays up, and later calls
    // collect the CNXN that arrives when the user presses Allow. A prompt older than 60 s is
    // given up and the next call starts over.
    AdbAuth ensure(int64_t deadline_ms);
    // Run `cmd` in a shell and collect its output (capped at 8 KB). False with err set otherwise;
    // lost() then says whether the connection died, which is worth one reconnect.
    bool shell(const std::string &cmd, std::string &out, std::string &err, int64_t deadline_ms);
    bool lost() const { return lost_; }

private:
    enum class Rx { Message, Timeout, Dead };
    enum class Phase { None, Handshake, Pending, Ready };

    Rx receive(AdbMessage &out, int64_t deadline_ms);
    bool send(const AdbMessage &m, int64_t deadline_ms);
    void drop();

    SemaphoreHandle_t mutex_ = nullptr;
    std::string rx_;
    Phase phase_ = Phase::None;
    bool sent_signature_ = false;
    int64_t pending_since_ms_ = 0;
    uint32_t next_local_id_ = 1;
    bool lost_ = false;
};

class FireTvDriver : public CastDriver
{
public:
    explicit FireTvDriver(CastDevice dev) : dev_(std::move(dev)) {}
    ~FireTvDriver() override;

    CastResult play(const CastMedia &m) override;
    CastResult pause() override { return key(ADB_KEY_PAUSE, 1); }
    CastResult resume() override { return key(ADB_KEY_PLAY, 1); }
    CastResult stop() override;
    CastResult seekTo(int32_t) override { return CastResult::Fail("seek not supported"); }
    CastResult seekBy(int32_t) override { return CastResult::Fail("seek not supported"); }
    CastResult fastForward(int32_t) override { return key(ADB_KEY_FF, 1); }
    CastResult rewind(int32_t) override { return key(ADB_KEY_REW, 1); }
    CastResult next() override { return key(ADB_KEY_NEXT, 1); }
    CastResult previous() override { return key(ADB_KEY_PREV, 1); }
    CastResult status(CastStatus &st) override;
    CastResult setVolume(int32_t) override { return CastResult::Fail("fire tv can only step volume"); }
    CastResult stepVolume(int32_t delta) override;
    CastResult setMuted(bool) override { return key(ADB_KEY_MUTE, 1); }

private:
    CastResult key(int keycode, int repeat);
    // Authorise and run one shell command, reconnecting once if the connection had died.
    CastResult run(const std::string &cmd, std::string &out, int64_t deadline_ms);
    CastResult acquire(int64_t deadline_ms);

    CastDevice dev_;
    std::shared_ptr<FireTvMSession> sess_; // held (see MSession::hold) while this driver lives
};
