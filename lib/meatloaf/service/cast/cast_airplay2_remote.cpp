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

// Derived from pyatv (MIT), pyatv/protocols/companion, mrp and airplay.
#if !defined(DISABLE_CAST) && !defined(DISABLE_AIRPLAY2) && !defined(MIN_CONFIG) // MEATLOAF-GATE
#include "cast_airplay2_remote.h"
#include "cast_airplay2_proto.h"
#include "cast_bplist.h"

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

/********************************************************
 * AirPlay2RemoteSession
 ********************************************************/

struct AirPlay2RemoteSession::Use
{
    AirPlay2RemoteSession &s;
    const bool ok;
    Use(AirPlay2RemoteSession &session, int64_t deadline_ms) : s(session), ok(session.lock(leftMs(deadline_ms)))
    {
        if (ok) s.acquireIO();
    }
    ~Use()
    {
        if (!ok) return;
        s.releaseIO();
        s.unlock();
    }
};

AirPlay2RemoteSession::~AirPlay2RemoteSession()
{
    const bool locked = lock(UINT32_MAX);
    closeAll();
    if (locked) unlock();
}

void AirPlay2RemoteSession::closeAll()
{
    if (data_.isOpen()) data_.close();
    datac_.reset();
    databuf_.clear();
    model_ = MrpModel();
    started_ = false; // an event may have set it, and no playback of ours ends here
    AirPlay2MSession::closeAll();
}

bool AirPlay2RemoteSession::sendData(const std::string &frame, int64_t deadline_ms)
{
    if (!datac_ || !data_.isOpen() || nowMs() >= deadline_ms) return false;
    const std::string f = datac_->seal(frame);
    data_.setPlainWriteTimeout(leftMs(deadline_ms));
    return data_.write(f.data(), f.size()) == f.size();
}

int AirPlay2RemoteSession::readData(int64_t deadline_ms)
{
    if (!datac_ || !data_.isOpen()) return -1;
    int got = 0;
    for (int i = 0; i < 16; i++)
    {
        uint8_t buf[512];
        errno = 0;
        int n = data_.read(buf, sizeof(buf));
        int e = errno;
        if (n > 0)
        {
            got = 1;
            if (!datac_->open(buf, (size_t)n, databuf_) || databuf_.size() > AP2_BUF_MAX) return -1;
            continue;
        }
        if (n == (int)_MEAT_NO_DATA_AVAIL && (e == 0 || e == EAGAIN || e == EWOULDBLOCK || e == EINTR)) break;
        return -1; // closed by the TV or reset
    }
    std::vector<std::string> messages;
    bool sync = false;
    uint64_t seqno = 0;
    for (;;)
    {
        const MrpNext next = mrpNextFrame(databuf_, messages, sync, seqno);
        if (next == MrpNext::Failed) return -1;
        if (next == MrpNext::None) return got;
        for (auto &m : messages)
        {
            model_.message(m, nowMs());
            if (!wait_id_.empty() && m.find(wait_id_) != std::string::npos) answered_ = true;
        }
        if (sync && !sendData(mrpFrameReply(seqno), std::min<int64_t>(deadline_ms, nowMs() + AP2_REPLY_MS))) return -1;
    }
}

bool AirPlay2RemoteSession::drain(int64_t deadline_ms)
{
    int r = 1;
    if (!pumpEvents(deadline_ms) || !events_.isOpen()) r = -1;
    while (r > 0 && nowMs() < deadline_ms) r = readData(deadline_ms);
    if (r < 0)
    {
        Debug_printv("airplay2 %s: mrp connection lost", host.c_str());
        closeAll();
        return false;
    }
    return heartbeat(std::min<int64_t>(deadline_ms, nowMs() + AP2_REPLY_MS)); // closes it too when it fails
}

bool AirPlay2RemoteSession::exchange(const std::string &protobuf, const std::string &id, std::string &err,
                                     int64_t deadline_ms)
{
    wait_id_ = id;
    answered_ = false;
    bool up = sendData(mrpFrame(protobuf, seqno_), deadline_ms);
    while (up && !answered_ && nowMs() < deadline_ms)
    {
        up = drain(deadline_ms);
        if (up && !answered_) vTaskDelay(1);
    }
    wait_id_.clear();
    if (answered_ && up) return true;
    if (!up) closeAll();
    err = up ? "no response" : "apple tv connection lost";
    return false;
}

CastResult AirPlay2RemoteSession::setupData(int64_t deadline_ms)
{
    CastResult r = setupSession(true, deadline_ms);
    if (!r.ok) return r;
    std::string err, resp;
    int code = 0;
    if (!request("RECORD", rtsp_uri_, "RTSP/1.0", {}, "", "", code, resp, err, deadline_ms)) return CastResult::Fail(err);
    if (code / 100 != 2) return CastResult::Fail("apple tv refused record (http " + std::to_string(code) + ")");

    int64_t seed = 0;
    esp_fill_random(&seed, sizeof(seed));
    seed &= INT64_MAX;
    if (!request("SETUP", rtsp_uri_, "RTSP/1.0", {}, airplay2SetupDataStreamBody(makeUuid(), makeUuid(), seed),
                 AP2_BPLIST, code, resp, err, deadline_ms))
        return CastResult::Fail(err);
    BValue v;
    const BValue *streams = nullptr, *port = nullptr;
    if (code / 100 == 2 && bplistDecode(resp, v)) streams = v.get("streams");
    if (streams && streams->type == BValue::Array && !streams->arr.empty()) port = streams->arr[0].get("dataPort");
    if (!port || port->type != BValue::Int || port->i < 1 || port->i > 65535)
        return CastResult::Fail("apple tv gave no data port");
    datac_.reset(new (std::nothrow) HapCipher(shared_, ("DataStream-Salt" + std::to_string(seed)).c_str(),
                                              "DataStream-Output-Encryption-Key", "DataStream-Input-Encryption-Key",
                                              AP2_BUF_MAX));
    if (!datac_) return CastResult::Fail("out of memory");
    if (!data_.open(host.c_str(), (u16_t)port->i, std::min<uint32_t>(leftMs(deadline_ms), AP2_REPLY_MS)))
        return CastResult::Fail("cannot reach the apple tv data port");
    stream_id_ = "mrp"; // the heartbeat runs from here
    last_feedback_ = nowMs();
    seqno_ = 0x100000000ULL + esp_random();

    HapIdentity me;
    HapPeer peer;
    CastDevice dev;
    dev.ip = host;
    dev.id = device_id_;
    const bool known = airplay2FindPairing(dev, me, peer) == Airplay2Pairing::Found;
    volatile uint8_t *s = me.seed;
    for (size_t i = 0; i < sizeof(me.seed); i++) s[i] = 0;
    if (!known) return CastResult::Fail("pairing store not ready, try again");

    // What is playing comes before the answer to the last of these.
    std::string id = makeUuid();
    if (!exchange(mrpDeviceInfo(me.id, id), id, err, deadline_ms)) return CastResult::Fail(err);
    if (!sendData(mrpFrame(mrpConnected(), seqno_), deadline_ms)) return CastResult::Fail("apple tv connection lost");
    id = makeUuid();
    if (!exchange(mrpUpdatesConfig(id), id, err, deadline_ms)) return CastResult::Fail(err);
    return CastResult::Ok();
}

CastResult AirPlay2RemoteSession::openRemote(int64_t deadline_ms)
{
    Use use(*this, deadline_ms);
    if (!use.ok) return CastResult::Fail("busy");
    if (!stream_id_.empty() && drain(deadline_ms)) return CastResult::Ok();
    closeAll();
    const int64_t t0 = nowMs();
    std::string err;
    CastResult r;
    switch (verify(err, deadline_ms))
    {
    case Verify::Ok: r = setupData(deadline_ms); break;
    case Verify::NeedPin: r = CastResult::Fail(AP2_UNPAIRED); break;
    case Verify::Failed: r = CastResult::Fail(err); break;
    }
    if (!r.ok) closeAll();
    Debug_printv("airplay2 %s: mrp %s in %d ms", host.c_str(), r.ok ? "open" : r.error.c_str(), (int)(nowMs() - t0));
    return r;
}

CastResult AirPlay2RemoteSession::send(MrpCommand c, double position, int64_t deadline_ms)
{
    Use use(*this, deadline_ms);
    if (!use.ok) return CastResult::Fail("busy");
    const std::string id = makeUuid();
    std::string err;
    if (!exchange(mrpCommand(c, id, position), id, err, deadline_ms))
    {
        closeAll(); // the next command opens a new one
        return CastResult::Fail(err);
    }
    MrpModel::Result result;
    if (model_.takeResult(id, result) && result.error == 0)
    {
        if (c == MrpCommand::SeekTo) model_.seeked(position, nowMs());
        return CastResult::Ok();
    }
    Debug_printv("airplay2 %s: mrp command %d refused (%d)", host.c_str(), (int)c, result.error);
    return CastResult::Fail(MRP_REFUSED);
}

CastResult AirPlay2RemoteSession::playing(MrpPlaying &out, int64_t deadline_ms)
{
    Use use(*this, deadline_ms);
    if (!use.ok) return CastResult::Fail("busy");
    if (stream_id_.empty() || !drain(deadline_ms)) return CastResult::Fail("apple tv connection lost");
    out = model_.playing(nowMs());
    return CastResult::Ok();
}

CastResult AirPlay2RemoteSession::app(const char *bundle_id, MrpPlaying &out, int64_t deadline_ms)
{
    Use use(*this, deadline_ms);
    if (!use.ok) return CastResult::Fail("busy");
    if (stream_id_.empty() || !drain(deadline_ms)) return CastResult::Fail("apple tv connection lost");
    out = model_.app(bundle_id, nowMs());
    return CastResult::Ok();
}

bool AirPlay2RemoteSession::keep_alive()
{
    if (!lock(0)) return true; // a command is using it
    // Never reopened here: that needs pair-verify, too much for the broker task.
    if (!stream_id_.empty()) drain(nowMs() + AP2_REPLY_MS);
    unlock();
    return true;
}
#endif // MEATLOAF-GATE
