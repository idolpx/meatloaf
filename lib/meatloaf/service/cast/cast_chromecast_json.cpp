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

// MEATLOAF-GATE
#if !defined(DISABLE_CAST) && !defined(MIN_CONFIG)

#include "cast_chromecast_json.h"

#include <cmath>
#include <cstdint>
#include <cstdlib>
// This build has no -DNDEBUG, so nlohmann's default JSON_ASSERT -> assert()
// pulls __PRETTY_FUNCTION__ strings into .flash.rodata. Keep the abort on a
// failed invariant, without the assert text.
#ifndef JSON_ASSERT
#define JSON_ASSERT(x) do { if (!(x)) std::abort(); } while (0)
#endif
#include <json.hpp>

using json = nlohmann::json;

static bool parseObj(const std::string &s, json &j)
{
    j = json::parse(s, nullptr, false);
    return !j.is_discarded() && j.is_object();
}

static std::string strField(const json &o, const char *k)
{
    if (!o.is_object()) return "";
    auto it = o.find(k);
    if (it == o.end() || !it->is_string()) return "";
    return it->get<std::string>();
}

static int32_t secField(const json &o, const char *k)
{
    if (!o.is_object()) return -1;
    auto it = o.find(k);
    if (it == o.end() || !it->is_number()) return -1;
    double d = it->get<double>();
    if (d < 0 || d > 2147483000.0) return -1;
    return (int32_t)std::floor(d);
}

std::string ccMessageType(const std::string &s)
{
    json j;
    if (!parseObj(s, j)) return "";
    return strField(j, "type");
}

static bool hasMediaNamespace(const json &app)
{
    auto it = app.find("isIdleScreen");
    if (it != app.end() && it->is_boolean() && it->get<bool>()) return false;
    auto ns = app.find("namespaces");
    if (ns == app.end() || !ns->is_array()) return false;
    for (const auto &n : *ns)
        if (strField(n, "name") == CC_NS_MEDIA) return true;
    return false;
}

bool ccParseReceiverStatus(const std::string &s, CcReceiver &out)
{
    json j;
    if (!parseObj(s, j)) return false;
    auto st = j.find("status");
    if (st == j.end() || !st->is_object()) return false;
    CcReceiver r;
    auto vol = st->find("volume");
    if (vol != st->end() && vol->is_object())
    {
        auto lv = vol->find("level");
        if (lv != vol->end() && lv->is_number())
        {
            double d = lv->get<double>();
            if (d >= 0 && d <= 1) r.volume = (int32_t)std::lround(d * 100);
        }
        auto mu = vol->find("muted");
        if (mu != vol->end() && mu->is_boolean()) r.muted = mu->get<bool>();
    }
    auto apps = st->find("applications");
    if (apps != st->end() && apps->is_array())
    {
        // Prefer an application that plays media; else the first one (its
        // appId still tells play() whether a launch is needed).
        const json *pick = nullptr;
        for (const auto &a : *apps)
        {
            if (!a.is_object()) continue;
            if (!pick) pick = &a;
            if (hasMediaNamespace(a))
            {
                pick = &a;
                break;
            }
        }
        if (pick)
        {
            r.app_id = strField(*pick, "appId");
            r.transport_id = strField(*pick, "transportId");
            r.session_id = strField(*pick, "sessionId");
            r.media = hasMediaNamespace(*pick);
            r.idle = false;
        }
    }
    out = r;
    return true;
}

static bool isYoutubeId(const std::string &s)
{
    if (s.size() != 11) return false;
    for (char c : s)
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-'))
            return false;
    return true;
}

bool ccParseMediaStatus(const std::string &s, CastStatus &out, int32_t &media_session_id)
{
    json j;
    if (!parseObj(s, j)) return false;
    auto st = j.find("status");
    if (st == j.end() || !st->is_array()) return false;
    CastStatus c;
    if (st->empty() || !(*st)[0].is_object())
    {
        out = c; // Idle
        return true;
    }
    const json &e = (*st)[0];
    auto id = e.find("mediaSessionId");
    if (id != e.end() && id->is_number_integer()) media_session_id = id->get<int32_t>();
    std::string ps = strField(e, "playerState");
    if (ps == "PLAYING") c.state = CastState::Playing;
    else if (ps == "PAUSED") c.state = CastState::Paused;
    else if (ps == "BUFFERING") c.state = CastState::Buffering;
    else c.state = CastState::Idle;
    if (c.state == CastState::Idle)
    {
        // The reply to LOAD is IDLE with extendedStatus LOADING while the receiver fetches
        // the media: a live session, not a dead one (seen on a Google Home).
        auto ext = e.find("extendedStatus");
        if (ext != e.end() && ext->is_object() && strField(*ext, "playerState") == "LOADING")
            c.state = CastState::Buffering;
        else if (strField(e, "idleReason") == "ERROR")
        {
            c.state = CastState::Error;
            c.error = "load failed";
        }
    }
    c.position = secField(e, "currentTime");
    auto m = e.find("media");
    if (m != e.end() && m->is_object())
    {
        c.duration = secField(*m, "duration");
        std::string cid = strField(*m, "contentId");
        c.source = isYoutubeId(cid) ? "youtube:" + cid : cid;
    }
    out = c;
    return true;
}

int32_t ccRequestId(const std::string &s)
{
    json j;
    if (!parseObj(s, j)) return -1;
    auto it = j.find("requestId");
    if (it == j.end() || !it->is_number_integer()) return -1;
    int64_t v = it->get<int64_t>();
    if (v < 0 || v > INT32_MAX) return -1;
    return (int32_t)v;
}

std::string ccReplyError(const std::string &s)
{
    json j;
    if (!parseObj(s, j)) return "bad response";
    std::string t = strField(j, "type");
    if (t == "RECEIVER_STATUS" || t == "MEDIA_STATUS") return "";
    std::string r = strField(j, "reason");
    if (r.empty()) r = t.empty() ? "bad response" : t;
    for (auto &c : r)
    {
        if (c == '_') c = ' ';
        else if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    }
    return r;
}

int ccLoadProgress(const std::string &s, int32_t request_id, std::string &err)
{
    json j;
    if (!parseObj(s, j)) return 0;
    int32_t rid = ccRequestId(s);
    std::string t = strField(j, "type");
    if (t == "ERROR" && (rid == request_id || rid == 0 || rid == -1))
    {
        // The receiver's own report of a media failure (Cast DetailedErrorCode). It can follow
        // a LOAD reply that already said PLAYING.
        int32_t code = -1;
        auto c = j.find("detailedErrorCode");
        if (c != j.end() && c->is_number_integer()) code = c->get<int32_t>();
        if (code == 102) err = "cannot decode this media";
        else if (code == 103) err = "media network error";
        else if (code == 104) err = "media format not supported";
        else err = "media error " + std::to_string(code);
        return -1;
    }
    if (t != "MEDIA_STATUS")
    {
        if (rid != request_id) return 0;
        err = ccReplyError(s);
        return err.empty() ? 0 : -1;
    }
    if (rid != request_id && rid != 0 && rid != -1) return 0;
    CastStatus c;
    int32_t id = -1;
    if (!ccParseMediaStatus(s, c, id)) return 0;
    if (c.state == CastState::Error)
    {
        err = c.error;
        return -1;
    }
    if (c.state == CastState::Idle) return 0;
    // ccParseMediaStatus reports a LOADING load as Buffering; only a real state means it started.
    auto st = j.find("status");
    const std::string ps = strField((*st)[0], "playerState");
    return (ps == "PLAYING" || ps == "PAUSED" || ps == "BUFFERING") ? 1 : 0;
}

bool ccUpdateMedia(const std::string &s, CastStatus &out, int32_t &media_session_id)
{
    int32_t id = -1;
    CastStatus c;
    if (!ccParseMediaStatus(s, c, id)) return false;
    media_session_id = (c.state == CastState::Idle || c.state == CastState::Error) ? -1 : id;
    out = c;
    return true;
}

int32_t ccSeekTarget(int32_t position, int32_t delta, int32_t duration)
{
    int64_t t = (int64_t)position + delta;
    if (t < 0) t = 0;
    if (duration > 0 && t > duration) t = duration;
    if (t > INT32_MAX) t = INT32_MAX;
    return (int32_t)t;
}

std::string ccTypePayload(const char *type)
{
    json j;
    j["type"] = type;
    return j.dump();
}

std::string ccGetStatusPayload(int32_t request_id)
{
    json j;
    j["type"] = "GET_STATUS";
    j["requestId"] = request_id;
    return j.dump();
}

std::string ccLaunchPayload(int32_t request_id, const std::string &app_id)
{
    json j;
    j["type"] = "LAUNCH";
    j["requestId"] = request_id;
    j["appId"] = app_id;
    return j.dump();
}

std::string ccStopAppPayload(int32_t request_id, const std::string &session_id)
{
    json j;
    j["type"] = "STOP";
    j["requestId"] = request_id;
    j["sessionId"] = session_id;
    return j.dump();
}

std::string ccLoadPayload(int32_t request_id, const std::string &session_id, const std::string &content_id,
                          const std::string &content_type)
{
    json j;
    j["type"] = "LOAD";
    j["requestId"] = request_id;
    if (!session_id.empty()) j["sessionId"] = session_id;
    j["media"]["contentId"] = content_id;
    j["media"]["contentType"] = content_type;
    j["media"]["streamType"] = "BUFFERED";
    j["autoplay"] = true;
    j["currentTime"] = 0;
    // A URL from the C64 may hold bytes that are not UTF-8; replace them
    // rather than let dump() abort (-fno-exceptions).
    return j.dump(-1, ' ', false, json::error_handler_t::replace);
}

std::string ccMediaPayload(const char *type, int32_t request_id, int32_t media_session_id)
{
    json j;
    j["type"] = type;
    j["requestId"] = request_id;
    if (media_session_id >= 0) j["mediaSessionId"] = media_session_id;
    return j.dump();
}

std::string ccVolumePayload(int32_t request_id, int32_t level)
{
    if (level < 0) level = 0;
    if (level > 100) level = 100;
    json j;
    j["type"] = "SET_VOLUME";
    j["requestId"] = request_id;
    j["volume"]["level"] = level / 100.0;
    return j.dump();
}

std::string ccMutePayload(int32_t request_id, bool muted)
{
    json j;
    j["type"] = "SET_VOLUME";
    j["requestId"] = request_id;
    j["volume"]["muted"] = muted;
    return j.dump();
}

std::string ccSeekPayload(int32_t request_id, int32_t media_session_id, int32_t seconds)
{
    json j;
    j["type"] = "SEEK";
    j["requestId"] = request_id;
    j["mediaSessionId"] = media_session_id;
    j["currentTime"] = seconds < 0 ? 0 : seconds;
    return j.dump();
}

std::string ccQueueJumpPayload(int32_t request_id, int32_t media_session_id, int32_t jump)
{
    json j;
    j["type"] = "QUEUE_UPDATE";
    j["requestId"] = request_id;
    j["mediaSessionId"] = media_session_id;
    j["jump"] = jump;
    return j.dump();
}

int ccMatchReply(const CastV2Message &sent, int32_t request_id, const CastV2Message &got)
{
    if (got.ns == CC_NS_CONNECTION && got.source == sent.dest && ccMessageType(got.payload) == "CLOSE")
        return -1;
    if (got.ns == sent.ns && ccRequestId(got.payload) == request_id) return 1;
    return 0;
}

#endif // DISABLE_CAST
