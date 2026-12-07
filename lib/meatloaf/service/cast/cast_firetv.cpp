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

// cast:// driver: Fire TV over ADB (TCP 5555). Protocol notes are in cast_drivers.h.
// MEATLOAF-GATE
#if !defined(DISABLE_CAST) && !defined(MIN_CONFIG)

#include "cast_firetv.h"
#include "cast_adb_key.h"
#include "cast_drivers.h"

#include "../../../../include/debug.h"
#include "meat_session.h"

#include <esp_timer.h>

#include <algorithm>
#include <cerrno>

#define ADB_REPLY_MS 3000      // one reply
#define ADB_COMMAND_MS 5000    // a control or status command
#define ADB_PLAY_MS 9000       // connect + auth + am start (twice for the browser fallback)
#define ADB_PENDING_MS 60000   // how long an unanswered Allow prompt is kept
#define ADB_PENDING_POLL_MS 200
#define ADB_SHELL_MAX 8192
#define ADB_RX_MAX 65536
#define ADB_KEEPALIVE_MS 10000

static int64_t nowMs() { return esp_timer_get_time() / 1000; }

static uint32_t leftMs(int64_t deadline_ms)
{
    int64_t l = deadline_ms - nowMs();
    return l < 100 ? 100 : (uint32_t)l;
}

/********************************************************
 * FireTvMSession
 ********************************************************/

FireTvMSession::FireTvMSession(std::string host, uint16_t port) : TCPMSession(host, port)
{
    // Must be spelled exactly as SessionBroker::obtain() spells it.
    key = getScheme() + "://" + host + ":" + std::to_string(port);
    keep_alive_interval = ADB_KEEPALIVE_MS;
    connect_timeout_ms = ADB_REPLY_MS;
    mutex_ = xSemaphoreCreateRecursiveMutex();
}

FireTvMSession::~FireTvMSession()
{
    if (mutex_ && xSemaphoreTakeRecursive(mutex_, portMAX_DELAY) == pdTRUE)
    {
        drop();
        xSemaphoreGiveRecursive(mutex_);
    }
    else
        drop();
    if (mutex_) vSemaphoreDelete(mutex_);
    mutex_ = nullptr;
}

bool FireTvMSession::lock(uint32_t wait_ms)
{
    TickType_t t = wait_ms == UINT32_MAX ? portMAX_DELAY : pdMS_TO_TICKS(wait_ms);
    return mutex_ && xSemaphoreTakeRecursive(mutex_, t) == pdTRUE;
}

void FireTvMSession::unlock()
{
    if (mutex_) xSemaphoreGiveRecursive(mutex_);
}

void FireTvMSession::drop()
{
    TCPMSession::disconnect();
    rx_.clear();
    phase_ = Phase::None;
    sent_signature_ = false;
}

bool FireTvMSession::connect()
{
    if (!lock(ADB_REPLY_MS)) return connected;
    bool ok = connected;
    if (!ok)
    {
        drop();
        ok = TCPMSession::connect();
        connect_timeout_ms = ADB_REPLY_MS; // a command may have shortened it
    }
    unlock();
    return ok;
}

void FireTvMSession::disconnect()
{
    // Called by the broker under its own lock: do not wait long. A session this misses is closed
    // by its destructor when the last holder lets go.
    if (!lock(500)) return;
    drop();
    unlock();
}

bool FireTvMSession::keep_alive()
{
    // A command is using the connection, which proves it alive.
    if (!lock(0)) return true;
    // A waiting prompt is left alone: reading here would swallow the CNXN its Allow sends.
    if (connected && phase_ == Phase::Ready)
    {
        AdbMessage m;
        // Notices a TV that closed the connection; stray messages for finished streams go.
        while (receive(m, 0) == Rx::Message) {}
    }
    if (connected) updateActivity();
    unlock();
    // A dropped session is still "healthy": the broker disposes it (!isConnected) and the next
    // command obtains a fresh one on the IEC task.
    return true;
}

bool FireTvMSession::send(const AdbMessage &m, int64_t deadline_ms)
{
    (void)deadline_ms;
    if (!connected || !socket()->isOpen()) return false;
    std::string bytes = adbEncode(m);
    size_t n = socket()->write(bytes.data(), bytes.size());
    if (n != bytes.size())
    {
        drop();
        lost_ = true;
        return false;
    }
    return true;
}

FireTvMSession::Rx FireTvMSession::receive(AdbMessage &out, int64_t deadline_ms)
{
    for (;;)
    {
        AdbTake t = adbTakeMessage(rx_, out, ADB_RX_MAX);
        if (t == AdbTake::Message) return Rx::Message;
        if (t == AdbTake::Bad)
        {
            Debug_printv("adb %s: bad message, dropping", host.c_str());
            drop();
            lost_ = true;
            return Rx::Dead;
        }
        if (!connected || !socket()->isOpen())
        {
            drop();
            lost_ = true;
            return Rx::Dead;
        }
        char buf[512];
        errno = 0;
        int n = socket()->read(buf, sizeof(buf));
        int e = errno;
        if (n > 0)
        {
            rx_.append(buf, (size_t)n);
            continue;
        }
        // MeatSocket reports every recv() failure as "no data"; a reset or dead peer is not one.
        if (n == (int)_MEAT_NO_DATA_AVAIL &&
            (e == ECONNRESET || e == ENOTCONN || e == ETIMEDOUT || e == EPIPE || e == ECONNABORTED))
            n = 0;
        if (n == (int)_MEAT_NO_DATA_AVAIL)
        {
            if (nowMs() >= deadline_ms) return Rx::Timeout;
            vTaskDelay(1);
            continue;
        }
        drop(); // 0 = closed by the TV, anything else = not open
        lost_ = true;
        return Rx::Dead;
    }
}

AdbAuth FireTvMSession::ensure(int64_t deadline_ms)
{
    if (!lock(leftMs(deadline_ms))) return AdbAuth::Failed;
    lost_ = false;
    AdbAuth result = AdbAuth::Failed;

    if (phase_ == Phase::Pending && nowMs() - pending_since_ms_ > ADB_PENDING_MS)
    {
        Debug_printv("adb %s: Allow prompt not answered in %d s, starting over", host.c_str(),
                     ADB_PENDING_MS / 1000);
        drop();
    }
    if (connected && !socket()->isOpen()) drop();
    if (!connected)
    {
        connect_timeout_ms = std::min<uint32_t>(leftMs(deadline_ms), ADB_REPLY_MS);
        bool ok = TCPMSession::connect();
        connect_timeout_ms = ADB_REPLY_MS;
        if (!ok)
        {
            unlock();
            return AdbAuth::Failed;
        }
    }
    if (phase_ == Phase::Ready)
    {
        unlock();
        return AdbAuth::Ready;
    }
    if (phase_ == Phase::None)
    {
        if (adbKeyEnsure() != AdbKeyState::Ready)
        {
            unlock();
            return AdbAuth::KeyNotReady;
        }
        if (!send(adbConnectMessage(), deadline_ms))
        {
            unlock();
            return AdbAuth::Failed;
        }
        phase_ = Phase::Handshake;
        sent_signature_ = false;
    }

    for (;;)
    {
        int64_t until = phase_ == Phase::Pending ? std::min(deadline_ms, nowMs() + ADB_PENDING_POLL_MS)
                                                 : std::min(deadline_ms, nowMs() + ADB_REPLY_MS);
        AdbMessage m;
        Rx r = receive(m, until);
        if (r == Rx::Dead)
        {
            result = AdbAuth::Failed;
            break;
        }
        if (r == Rx::Timeout)
        {
            if (phase_ == Phase::Pending)
                result = AdbAuth::Pending;
            else
            {
                drop();
                result = AdbAuth::Failed;
            }
            break;
        }
        if (m.command == ADB_CNXN)
        {
            phase_ = Phase::Ready;
            updateActivity();
            result = AdbAuth::Ready;
            break;
        }
        if (m.command != ADB_AUTH || m.arg0 != ADB_AUTH_TOKEN) continue;
        if (!sent_signature_)
        {
            std::string sig;
            if (!adbKeySign(m.data, sig) || !send(AdbMessage{ADB_AUTH, ADB_AUTH_SIGNATURE, 0, sig}, deadline_ms))
            {
                drop();
                result = AdbAuth::Failed;
                break;
            }
            sent_signature_ = true;
        }
        else if (phase_ != Phase::Pending)
        {
            // The TV does not know our key: offer it, which puts the prompt on screen.
            std::string blob = adbKeyPublicBlob();
            if (blob.empty() || !send(AdbMessage{ADB_AUTH, ADB_AUTH_RSAPUBLICKEY, 0, blob}, deadline_ms))
            {
                drop();
                result = AdbAuth::Failed;
                break;
            }
            Debug_printv("adb %s: key offered, waiting for Allow on the tv", host.c_str());
            phase_ = Phase::Pending;
            pending_since_ms_ = nowMs();
            result = AdbAuth::Pending;
            break;
        }
    }
    unlock();
    return result;
}

bool FireTvMSession::shell(const std::string &cmd, std::string &out, std::string &err, int64_t deadline_ms)
{
    err = "no response";
    out.clear();
    if (!lock(leftMs(deadline_ms))) return false;
    lost_ = false;
    const uint32_t local = next_local_id_++;
    if (next_local_id_ == 0) next_local_id_ = 1;
    std::string dest = "shell:" + cmd;
    dest.push_back('\0');
    bool ok = false;
    if (send(AdbMessage{ADB_OPEN, local, 0, dest}, deadline_ms))
    {
        uint32_t remote = 0;
        bool opened = false;
        for (;;)
        {
            AdbMessage m;
            Rx r = receive(m, std::min(deadline_ms, nowMs() + ADB_REPLY_MS));
            if (r == Rx::Dead) break;
            if (r == Rx::Timeout)
            {
                drop(); // the stream's state is unknown now
                // No OKAY at all: the connection went quiet while idle (a TV that slept), which
                // is worth the one reconnect run() allows.
                if (!opened) lost_ = true;
                break;
            }
            if (m.arg1 != local) continue; // another stream's leftovers
            if (m.command == ADB_OKAY)
            {
                remote = m.arg0;
                opened = true;
            }
            else if (m.command == ADB_WRTE)
            {
                size_t room = ADB_SHELL_MAX - std::min<size_t>(out.size(), ADB_SHELL_MAX);
                out.append(m.data, 0, std::min(room, m.data.size()));
                if (!send(AdbMessage{ADB_OKAY, local, m.arg0, ""}, deadline_ms)) break;
            }
            else if (m.command == ADB_CLSE)
            {
                if (!opened)
                {
                    err = "shell refused";
                    break;
                }
                send(AdbMessage{ADB_CLSE, local, remote, ""}, deadline_ms);
                ok = true;
                break;
            }
        }
    }
    if (ok)
    {
        err.clear();
        updateActivity();
    }
    unlock();
    return ok;
}

/********************************************************
 * FireTvDriver
 ********************************************************/

FireTvDriver::~FireTvDriver()
{
    if (sess_) sess_->unhold();
}

CastResult FireTvDriver::acquire(int64_t deadline_ms)
{
    auto s = SessionBroker::obtain<FireTvMSession>(dev_.ip, ADB_PORT,
                                                   std::min<uint32_t>(leftMs(deadline_ms), ADB_REPLY_MS));
    if (!s) return CastResult::Fail("no response");
    if (s != sess_)
    {
        s->hold();
        if (sess_) sess_->unhold();
        sess_ = s;
    }
    return CastResult::Ok();
}

CastResult FireTvDriver::run(const std::string &cmd, std::string &out, int64_t deadline_ms)
{
    CastResult r = acquire(deadline_ms);
    if (!r.ok) return r;
    FireTvMSession *s = sess_.get();
    s->acquireIO();
    if (!s->lock(leftMs(deadline_ms)))
    {
        s->releaseIO();
        return CastResult::Fail("busy");
    }
    r = CastResult::Fail("no response");
    for (int attempt = 0; attempt < 2; attempt++)
    {
        AdbAuth a = s->ensure(deadline_ms);
        if (a == AdbAuth::KeyNotReady)
        {
            r = CastResult::Fail("generating adb key, try again");
            break;
        }
        if (a == AdbAuth::Pending)
        {
            r = CastResult::Fail("allow debugging on the tv");
            break;
        }
        if (a == AdbAuth::Failed)
        {
            if (s->lost() && attempt == 0) continue; // a connection that had died: one reconnect
            break;
        }
        std::string err;
        if (s->shell(cmd, out, err, deadline_ms))
        {
            r = CastResult::Ok();
            break;
        }
        r = CastResult::Fail(err);
        if (!(s->lost() && attempt == 0)) break;
    }
    s->unlock();
    s->releaseIO();
    return r;
}

CastResult FireTvDriver::key(int keycode, int repeat)
{
    std::string out;
    return run(adbKeyCommand(keycode, repeat), out, nowMs() + ADB_COMMAND_MS);
}

CastResult FireTvDriver::stepVolume(int32_t delta)
{
    if (delta == 0) return CastResult::Ok();
    return key(delta > 0 ? ADB_KEY_VOL_UP : ADB_KEY_VOL_DOWN, delta > 0 ? delta : -delta);
}

CastResult FireTvDriver::play(const CastMedia &m)
{
    const int64_t deadline = nowMs() + ADB_PLAY_MS;
    std::string out, err;
    CastResult r = run(adbPlayCommand(m, true), out, deadline);
    if (!r.ok) return r;
    AdbAmResult a = adbClassifyAmStart(out, err);
    if (a == AdbAmResult::NoActivity && m.kind == CastMedia::Url)
    {
        // No player app takes this type: let the browser have the bare URL.
        r = run(adbPlayCommand(m, false), out, deadline);
        if (!r.ok) return r;
        a = adbClassifyAmStart(out, err);
    }
    if (a == AdbAmResult::NoActivity) return CastResult::Fail("no app can play this");
    if (a == AdbAmResult::Error) return CastResult::Fail(err);
    return CastResult::Ok();
}

CastResult FireTvDriver::stop()
{
    // Many players honour the stop key; YouTube (and the browser) ignore it, so whatever still
    // plays afterwards is closed.
    CastResult r = key(ADB_KEY_STOP, 1);
    if (!r.ok) return r;
    CastStatus st;
    r = status(st);
    if (!r.ok) return r;
    std::string cmd = adbStopCommand(st);
    if (cmd.empty()) return CastResult::Ok();
    std::string out;
    return run(cmd, out, nowMs() + ADB_COMMAND_MS);
}

CastResult FireTvDriver::status(CastStatus &st)
{
    const int64_t deadline = nowMs() + ADB_COMMAND_MS;
    std::string out;
    // Only the lines the parser reads, so a TV with many sessions stays under the 8 KB cap. The
    // uptime lets the parser advance a playing position past the session's last update.
    CastResult r = run("dumpsys media_session | grep -E 'package=|active=|state=PlaybackState|duration='; "
                       "cat /proc/uptime",
                       out, deadline);
    if (!r.ok) return r;
    CastStatus s;
    if (adbParseMediaSession(out, s))
    {
        st = s;
        return CastResult::Ok();
    }
    r = run("dumpsys window | grep mCurrentFocus", out, deadline);
    if (!r.ok) return r;
    s = CastStatus();
    if (adbSilkFocused(out))
    {
        s.state = CastState::Playing;
        s.source = "browser";
    }
    st = s;
    return CastResult::Ok();
}

std::shared_ptr<CastDriver> makeFireTvDriver(const CastDevice &dev) { return std::make_shared<FireTvDriver>(dev); }

#endif // DISABLE_CAST
