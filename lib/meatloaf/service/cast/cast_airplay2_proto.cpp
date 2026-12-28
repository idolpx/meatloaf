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

// tvOS AirPlay 2 queue playback messages.
// Origin: message shapes and header values follow node-appletv-remote
// (src/airplay-playback.ts, src/raop/airplay2.ts), MIT, Copyright Ted Slesinski.
#if !defined(DISABLE_CAST) && !defined(DISABLE_AIRPLAY2) && !defined(MIN_CONFIG) // MEATLOAF-GATE
#include "cast_airplay2_proto.h"

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>

static const size_t EVENT_MAX_BODY = 1024 * 1024;
static const size_t EVENT_MAX_HEAD = 16 * 1024;

static BValue kv(BValue d, const char *k, const BValue &v)
{
    d.dict.push_back(std::make_pair(std::string(k), v));
    return d;
}

std::string airplay2Request(const std::string &method, const std::string &uri, const char *proto,
                            int cseq, const std::vector<std::pair<std::string, std::string>> &headers,
                            const std::string &body, const std::string &content_type)
{
    std::string r = method + " " + uri + " " + proto + "\r\nCSeq: " + std::to_string(cseq) + "\r\n";
    for (auto &h : headers) r += h.first + ": " + h.second + "\r\n";
    if (!body.empty() && !content_type.empty()) r += "Content-Type: " + content_type + "\r\n";
    r += "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n";
    return r + body;
}

std::string airplay2SetupSessionBody(const std::string &mac, const std::string &session_uuid, uint16_t timing_port)
{
    BValue d = BValue::dictionary();
    d = kv(d, "deviceID", BValue::str(mac));
    d = kv(d, "macAddress", BValue::str(mac));
    d = kv(d, "sessionUUID", BValue::str(session_uuid));
    d = kv(d, "timingPort", BValue::integer(timing_port));
    d = kv(d, "timingProtocol", BValue::str("NTP"));
    d = kv(d, "isMultiSelectAirPlay", BValue::boolean(true));
    d = kv(d, "groupContainsGroupLeader", BValue::boolean(false));
    d = kv(d, "model", BValue::str("iPhone14,3"));
    d = kv(d, "name", BValue::str("Meatloaf"));
    d = kv(d, "osBuildVersion", BValue::str("20F66"));
    d = kv(d, "osName", BValue::str("iPhone OS"));
    d = kv(d, "osVersion", BValue::str("16.5"));
    d = kv(d, "senderSupportsRelay", BValue::boolean(false));
    d = kv(d, "sourceVersion", BValue::str("690.7.1"));
    d = kv(d, "statsCollectionEnabled", BValue::boolean(false));
    return bplistEncode(d);
}

std::string airplay2SetupStreamBody(const std::string &channel_uuid, const std::string &client_uuid)
{
    BValue s = BValue::dictionary();
    s = kv(s, "type", BValue::integer(130));
    s = kv(s, "controlType", BValue::integer(1));
    s = kv(s, "channelID", BValue::str(channel_uuid));
    s = kv(s, "clientUUID", BValue::str(client_uuid));
    s = kv(s, "clientTypeUUID", BValue::str("A6B27562-B43A-4F2D-B75F-82391E250194"));
    BValue a = BValue::array();
    a.arr.push_back(s);
    return bplistEncode(kv(BValue::dictionary(), "streams", a));
}

std::string airplay2SetupRemoteBody(const std::string &mac, const std::string &session_uuid)
{
    BValue d = BValue::dictionary();
    d = kv(d, "isRemoteControlOnly", BValue::boolean(true));
    d = kv(d, "osName", BValue::str("iPhone OS"));
    d = kv(d, "sourceVersion", BValue::str("550.10"));
    d = kv(d, "timingProtocol", BValue::str("None"));
    d = kv(d, "model", BValue::str("iPhone10,6"));
    d = kv(d, "deviceID", BValue::str(mac));
    d = kv(d, "osVersion", BValue::str("14.7.1"));
    d = kv(d, "osBuildVersion", BValue::str("18G82"));
    d = kv(d, "macAddress", BValue::str(mac));
    d = kv(d, "sessionUUID", BValue::str(session_uuid));
    d = kv(d, "name", BValue::str("Meatloaf"));
    return bplistEncode(d);
}

std::string airplay2SetupDataStreamBody(const std::string &channel_uuid, const std::string &client_uuid, int64_t seed)
{
    BValue s = BValue::dictionary();
    s = kv(s, "controlType", BValue::integer(2));
    s = kv(s, "channelID", BValue::str(channel_uuid));
    s = kv(s, "seed", BValue::integer(seed));
    s = kv(s, "clientUUID", BValue::str(client_uuid));
    s = kv(s, "type", BValue::integer(130));
    s = kv(s, "wantsDedicatedSocket", BValue::boolean(true));
    s = kv(s, "clientTypeUUID", BValue::str("1910A70F-DBC0-4242-AF95-115DB30604E1"));
    BValue a = BValue::array();
    a.arr.push_back(s);
    return bplistEncode(kv(BValue::dictionary(), "streams", a));
}

std::string airplay2Command(const BValue &data)
{
    BValue params = kv(BValue::dictionary(), "data", BValue::data(bplistEncode(data)));
    return bplistEncode(kv(BValue::dictionary(), "params", params));
}

BValue airplay2InsertItem(const std::string &url, const std::string &item_uuid)
{
    BValue item = BValue::dictionary();
    item = kv(item, "uuid", BValue::str(item_uuid));
    item = kv(item, "mediaType", BValue::str("file"));
    item = kv(item, "Content-Location", BValue::str(url));
    BValue d = BValue::dictionary();
    d = kv(d, "type", BValue::str("insertPlayQueueItem"));
    return kv(d, "item", item);
}

BValue airplay2SetRate(double rate)
{
    BValue d = BValue::dictionary();
    d = kv(d, "type", BValue::str("setRate"));
    return kv(d, "rate", BValue::real(rate));
}

BValue airplay2PlaybackInfoRequest(int64_t message_id)
{
    BValue d = BValue::dictionary();
    d = kv(d, "type", BValue::str("playbackInfo"));
    d = kv(d, "kind", BValue::str("request"));
    return kv(d, "messageID", BValue::integer(message_id));
}

BValue airplay2ActionAtItemEnd()
{
    BValue d = BValue::dictionary();
    d = kv(d, "type", BValue::str("setProperty"));
    d = kv(d, "property", BValue::str("actionAtItemEnd"));
    return kv(d, "value", BValue::integer(1));
}

// Value of header NAME (case-insensitive) in the header block, trimmed; false when absent.
static bool headerValue(const std::string &head, const char *name, std::string &out)
{
    size_t nl = strlen(name), pos = head.find("\r\n");
    while (pos != std::string::npos)
    {
        size_t s = pos + 2, e = head.find("\r\n", s);
        if (e == std::string::npos) e = head.size();
        if (e > s + nl && head[s + nl] == ':')
        {
            size_t i = 0;
            while (i < nl && tolower((unsigned char)head[s + i]) == tolower((unsigned char)name[i])) i++;
            if (i == nl)
            {
                size_t v = s + nl + 1;
                while (v < e && (head[v] == ' ' || head[v] == '\t')) v++;
                size_t t = e;
                while (t > v && (head[t - 1] == ' ' || head[t - 1] == '\t')) t--;
                out = head.substr(v, t - v);
                return true;
            }
        }
        pos = head.find("\r\n", s);
    }
    return false;
}

bool airplay2NextEvent(std::string &buf, std::string &body, std::string &reply)
{
    size_t end = buf.find("\r\n\r\n");
    if (end == std::string::npos)
    {
        if (buf.size() > EVENT_MAX_HEAD) buf.clear();
        return false;
    }
    std::string head = buf.substr(0, end + 2); // keeps the last header's CRLF
    size_t sl = head.find("\r\n");
    std::string start = head.substr(0, sl);
    size_t s1 = start.find(' '), s2 = start.rfind(' ');
    std::string proto = (s1 == std::string::npos || s2 == s1) ? "" : start.substr(s2 + 1);
    if (proto != "RTSP/1.0" && proto != "HTTP/1.1")
    {
        buf.clear();
        return false;
    }
    size_t len = 0;
    std::string v;
    if (headerValue(head, "Content-Length", v))
    {
        char *e = nullptr;
        long n = strtol(v.c_str(), &e, 10);
        if (v.empty() || *e != '\0' || n < 0 || (size_t)n > EVENT_MAX_BODY)
        {
            buf.clear();
            return false;
        }
        len = (size_t)n;
    }
    size_t total = end + 4 + len;
    if (buf.size() < total) return false;

    body = buf.substr(end + 4, len);
    reply = proto + " 200 OK\r\nContent-Length: 0\r\nAudio-Latency: 0\r\n";
    if (headerValue(head, "CSeq", v)) reply += "CSeq: " + v + "\r\n";
    if (headerValue(head, "Server", v)) reply += "Server: " + v + "\r\n";
    reply += "\r\n";
    buf.erase(0, total);
    return true;
}

static bool numeric(const BValue *v, double &out)
{
    if (!v) return false;
    if (v->type == BValue::Int) { out = (double)v->i; return true; }
    if (v->type == BValue::Real) { out = v->r; return true; }
    return false;
}

// CMTime -> whole seconds. Valid only with flags bit 0; same truncate/saturate
// semantics as airplaySeconds() in cast_airplay_proto.cpp. -1 when unknown.
static int32_t cmTimeSeconds(const BValue *t, bool allow_zero)
{
    if (!t || t->type != BValue::Dict) return -1;
    double value, scale, flags;
    if (!numeric(t->get("value"), value) || !numeric(t->get("timescale"), scale) || !numeric(t->get("flags"), flags)) return -1;
    if (((int64_t)flags & 1) == 0 || scale <= 0) return -1;
    double sec = value / scale;
    if (!std::isfinite(sec) || sec < 0 || (!allow_zero && sec <= 0)) return -1;
    return sec >= (double)INT32_MAX ? INT32_MAX : (int32_t)sec;
}

static CastState stateFromName(const std::string &n)
{
    if (n == "playing") return CastState::Playing;
    if (n == "paused") return CastState::Paused;
    if (n == "stopped") return CastState::Idle;
    return CastState::Buffering; // loading, missing, unknown
}

Airplay2Event airplay2ParseEvent(const std::string &body)
{
    Airplay2Event ev;
    BValue outer;
    if (body.empty() || !bplistDecode(body, outer)) return ev;
    const BValue *params = outer.get("params");
    const BValue *data = params ? params->get("data") : nullptr;
    if (!data || data->type != BValue::Data) return ev;
    BValue in;
    if (!bplistDecode(data->s, in)) return ev;

    const BValue *type = in.get("type"), *kind = in.get("kind"), *mid = in.get("messageID");
    bool is_type = type && type->type == BValue::String;
    double id;
    if (kind && kind->type == BValue::String && kind->s == "response" && numeric(mid, id))
    {
        ev.kind = Airplay2Event::InfoResponse;
        ev.message_id = mid->type == BValue::Int ? mid->i : (int64_t)id;
        const BValue *info = in.get("info");
        if (info && info->type == BValue::Dict)
        {
            const BValue *ps = info->get("playbackState");
            ev.state = (ps && ps->type == BValue::String) ? ps->s : "";
            ev.status.state = stateFromName(ev.state);
            ev.status.duration = cmTimeSeconds(info->get("duration"), false);
            ev.status.position = cmTimeSeconds(info->get("position"), true);
        }
        else
            ev.status.state = CastState::Buffering;
        return ev;
    }
    if (is_type && type->s == "error")
    {
        ev.kind = Airplay2Event::Error;
        const BValue *e = in.get("error");
        std::string code = "unknown", domain = "unknown domain";
        if (e && e->type == BValue::Dict)
        {
            const BValue *c = e->get("code"), *d = e->get("domain");
            if (c && c->type == BValue::Int) code = std::to_string(c->i);
            if (d && d->type == BValue::String) domain = d->s;
        }
        ev.error = "playback error " + code + " (" + domain + ")";
        ev.status.state = CastState::Error;
        ev.status.error = ev.error;
        return ev;
    }
    if (is_type && type->s == "playbackState")
    {
        const BValue *n = in.get("name");
        if (n && n->type == BValue::String)
        {
            ev.kind = Airplay2Event::State;
            ev.state = n->s;
            ev.status.state = stateFromName(n->s);
        }
    }
    return ev;
}

bool airplay2IsHls(const std::string &url)
{
    size_t q = url.find_first_of("?#");
    std::string p = url.substr(0, q);
    static const char ext[] = ".m3u8";
    size_t n = sizeof(ext) - 1;
    if (p.size() < n) return false;
    for (size_t i = 0; i < n; i++)
        if (tolower((unsigned char)p[p.size() - n + i]) != ext[i]) return false;
    return true;
}

std::string airplay2StartFailure(const std::string &url)
{
    std::string m = "apple tv did not start this link";
    if (!airplay2IsHls(url)) m += " (mp4 links may need hls on this apple tv)";
    return m;
}

Airplay2StartGate::Step Airplay2StartGate::step(bool started, const std::string &state, bool paused, int64_t now_ms)
{
    if (!started) return Wait;
    if (!replacing_) return Started;
    if (paused || state != state_) since_ = now_ms;
    state_ = state;
    const bool held = now_ms - since_ >= settle_ms;
    if ((paused || (held && state == "paused")) && resumes_ < max_resumes)
    {
        resumes_++;
        since_ = now_ms;
        return Resume;
    }
    return held && (state == "playing" || state == "paused") ? Started : Wait;
}
#endif // MEATLOAF-GATE
