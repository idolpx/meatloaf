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

// Derived from pyatv (MIT), pyatv/protocols/companion.
#if !defined(DISABLE_CAST) && !defined(DISABLE_AIRPLAY2) && !defined(MIN_CONFIG) // MEATLOAF-GATE
#include "cast_airplay2_remote.h"

#include "../../../../include/debug.h"
#include "fnWiFi.h"

#include <esp_random.h>
#include <esp_timer.h>

#include <algorithm>
#include <cerrno>
#include <new>

#define CL_REPLY_MS 3000   // one reply
#define CL_LAUNCH_MS 6000  // a waking TV refuses links this long
#define CL_RETRY_MS 1000
#define YOUTUBE_APP "com.google.ios.youtube"

static int64_t nowMs() { return esp_timer_get_time() / 1000; }

static int64_t replyBy(int64_t deadline_ms) { return std::min<int64_t>(deadline_ms, nowMs() + CL_REPLY_MS); }

static uint32_t leftMs(int64_t deadline_ms) { return (uint32_t)std::max<int64_t>(deadline_ms - nowMs(), 100); }

CompanionLink::CompanionLink(std::string ip, uint16_t port) : ip_(std::move(ip)), port_(port)
{
    xid_ = esp_random() & 0xFFFF;
}

CompanionLink::~CompanionLink()
{
    if (sock_.isOpen()) sock_.close();
}

bool CompanionLink::lost(std::string &err, const char *why)
{
    err = why;
    if (sock_.isOpen()) sock_.close();
    return false;
}

bool CompanionLink::send(CompanionFrame type, const std::string &payload, std::string &err, int64_t deadline_ms)
{
    if (!sock_.isOpen() || nowMs() >= deadline_ms)
    {
        err = "no response";
        return false;
    }
    const std::string f = codec_.seal(type, payload);
    sock_.setPlainWriteTimeout(leftMs(deadline_ms));
    return sock_.write(f.data(), f.size()) == f.size() || lost(err, "apple tv connection lost");
}

bool CompanionLink::readFrame(uint8_t &type, std::string &payload, std::string &err, int64_t deadline_ms)
{
    for (;;)
    {
        if (nowMs() >= deadline_ms) // also while data keeps arriving
        {
            err = "no response";
            return false;
        }
        switch (codec_.next(type, payload))
        {
        case CompanionCodec::Next::Frame: return true;
        case CompanionCodec::Next::Failed: return lost(err, "bad data from the apple tv");
        case CompanionCodec::Next::None: break;
        }
        if (!sock_.isOpen()) return lost(err, "apple tv connection lost");
        uint8_t buf[512];
        errno = 0;
        int n = sock_.read(buf, sizeof(buf));
        int e = errno;
        if (n > 0)
        {
            if (!codec_.feed(buf, (size_t)n)) return lost(err, "bad data from the apple tv");
            continue;
        }
        // MeatSocket reports every recv() failure as "no data"; only "try again" really is.
        if (n != (int)_MEAT_NO_DATA_AVAIL || (e != 0 && e != EAGAIN && e != EWOULDBLOCK && e != EINTR))
            return lost(err, "apple tv connection lost");
        vTaskDelay(1);
    }
}

bool CompanionLink::verify(const HapIdentity &me, const HapPeer &peer, std::string &err, int64_t deadline_ms)
{
    HapPairVerify *pv = new (std::nothrow) HapPairVerify(me, peer);
    if (!pv)
    {
        err = "out of memory";
        return false;
    }
    // Sends one TLV and waits for the TV's; only the first frame is a PVStart.
    auto exchange = [&](const std::string &tlv, bool first, std::string &answer) {
        const int64_t by = replyBy(deadline_ms);
        if (!send(first ? CompanionFrame::PVStart : CompanionFrame::PVNext, companionPairVerify(tlv, first), err, by))
            return false;
        uint8_t type = 0;
        std::string payload;
        do
        {
            if (!readFrame(type, payload, err, by)) return false;
        } while (type != (uint8_t)CompanionFrame::PVNext);
        if (companionPairingData(payload, answer)) return true;
        err = "unexpected pairing reply";
        return false;
    };
    std::string answer, m3;
    const bool ok = exchange(pv->m1(), true, answer) && pv->m2(answer, m3, err) && exchange(m3, false, answer) &&
                    pv->m4(answer, err);
    if (ok) codec_.enableEncryption(pv->shared());
    delete pv; // wipes the shared secret and its copy of our seed
    return ok;
}

bool CompanionLink::open(const HapIdentity &me, const HapPeer &peer, std::string &err, int64_t deadline_ms)
{
    const int64_t t0 = nowMs();
    connected_ = sock_.open(ip_.c_str(), port_, std::min<uint32_t>(leftMs(deadline_ms), CL_REPLY_MS));
    if (!connected_)
    {
        Debug_printv("companion %s: cannot connect to port %u", ip_.c_str(), port_);
        err = "no response";
        return false;
    }
    if (!verify(me, peer, err, deadline_ms))
    {
        Debug_printv("companion %s: pair-verify failed: %s", ip_.c_str(), err.c_str());
        return false;
    }
    Debug_printv("companion %s: pair-verify ok in %d ms", ip_.c_str(), (int)(nowMs() - t0));
    BValue reply;
    if (!request("_systemInfo", companionSystemInfo(me.id, fnWiFi.get_mac_str()), reply, err, replyBy(deadline_ms)) ||
        !request("_sessionStart", companionSessionStart(esp_random()), reply, err, replyBy(deadline_ms)))
    {
        err = COMPANION_NOT_OPENED; // the reason is in the log
        return false;
    }
    return true;
}

bool CompanionLink::request(const char *name, const BValue &content, BValue &reply, std::string &err,
                            int64_t deadline_ms)
{
    const int64_t t0 = nowMs(), xid = ++xid_;
    err.clear();
    bool ok = send(CompanionFrame::Opack, companionRequest(name, content, xid), err, deadline_ms);
    // Events and late replies to earlier requests are passed over.
    uint8_t type = 0;
    std::string payload;
    while (ok)
    {
        ok = readFrame(type, payload, err, deadline_ms);
        if (ok && type == (uint8_t)CompanionFrame::Opack && companionReply(payload, xid, reply, err))
        {
            ok = err.empty();
            break;
        }
    }
    Debug_printv("companion %s: %s %s in %d ms", ip_.c_str(), name, ok ? "ok" : err.c_str(), (int)(nowMs() - t0));
    return ok;
}

CastResult CompanionLink::openYouTube(const std::string &id, int64_t deadline_ms)
{
    BValue reply;
    std::string err;
    // A wake that is refused does not matter when the TV is awake; the launch decides.
    request("_hidC", companionWake(), reply, err, replyBy(deadline_ms));

    const BValue link = companionLaunch("youtube://www.youtube.com/watch?v=" + id);
    const int64_t until = std::min<int64_t>(deadline_ms, nowMs() + CL_LAUNCH_MS);
    while (nowMs() < until)
    {
        if (request("_launchApp", link, reply, err, std::max(until, replyBy(deadline_ms)))) return CastResult::Ok();
        if (!sock_.isOpen() || nowMs() + CL_RETRY_MS >= until) break;
        vTaskDelay(pdMS_TO_TICKS(CL_RETRY_MS));
    }
    // tvOS answers the app list only once a TV remote client session is registered.
    BValue rc = BValue::dictionary();
    rc.dict.emplace_back("ProtocolVersionKey", BValue::str("1.2"));
    request("TVRCSessionStart", rc, reply, err, replyBy(deadline_ms));
    if (request("FetchLaunchableApplicationsEvent", BValue::dictionary(), reply, err, replyBy(deadline_ms)) &&
        reply.type == BValue::Dict && !reply.dict.empty())
    {
        const bool has = companionHasApp(reply, YOUTUBE_APP);
        Debug_printv("companion %s: %u apps, youtube %s", ip_.c_str(), (unsigned)reply.dict.size(), has ? "found" : "missing");
        if (!has) return CastResult::Fail("youtube app not installed");
    }
    return CastResult::Fail(COMPANION_NOT_OPENED);
}
#endif // MEATLOAF-GATE
