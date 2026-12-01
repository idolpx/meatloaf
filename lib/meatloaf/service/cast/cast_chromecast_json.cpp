// MEATLOAF-GATE
#ifndef DISABLE_CAST

#include "cast_chromecast_json.h"

#include <json.hpp>
#include <cmath>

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

bool ccParseReceiverStatus(const std::string &s, CcReceiver &out)
{
    json j;
    if (!parseObj(s, j)) return false;
    auto st = j.find("status");
    if (st == j.end() || !st->is_object()) return false;
    CcReceiver r;
    auto apps = st->find("applications");
    if (apps != st->end() && apps->is_array() && !apps->empty() && (*apps)[0].is_object())
    {
        const json &a = (*apps)[0];
        r.app_id = strField(a, "appId");
        r.transport_id = strField(a, "transportId");
        r.session_id = strField(a, "sessionId");
        r.idle = false;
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

#endif // DISABLE_CAST
