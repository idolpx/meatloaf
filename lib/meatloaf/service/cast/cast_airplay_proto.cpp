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

// AirPlay 1 request text and response parsing. Protocol notes are in cast_drivers.h.
// MEATLOAF-GATE
#if !defined(DISABLE_CAST) && !defined(MIN_CONFIG)

#include "cast_airplay_proto.h"

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <climits>
#include <map>

std::string airplayRequestHead(const std::string &method, const std::string &path, const std::string &session_id,
                               size_t content_length, const std::string &content_type)
{
    std::string r = method + " " + path + " HTTP/1.1\r\n";
    r += "User-Agent: MediaControl/1.0\r\n";
    r += "X-Apple-Session-ID: " + session_id + "\r\n";
    if (!content_type.empty()) r += "Content-Type: " + content_type + "\r\n";
    r += "Content-Length: " + std::to_string(content_length) + "\r\n\r\n";
    return r;
}

std::string airplayRequest(const std::string &method, const std::string &path, const std::string &session_id,
                           const std::string &body, const std::string &content_type)
{
    return airplayRequestHead(method, path, session_id, body.size(), content_type) + body;
}

bool airplayIsJpeg(const uint8_t *p, size_t n)
{
    return n >= 3 && p[0] == 0xFF && p[1] == 0xD8 && p[2] == 0xFF;
}

std::string airplayPlayBody(const std::string &url)
{
    return "Content-Location: " + url + "\nStart-Position: 0\n";
}

static bool iequalsPrefix(const std::string &s, size_t at, const char *key)
{
    size_t n = strlen(key);
    if (at + n > s.size()) return false;
    for (size_t i = 0; i < n; i++)
        if (tolower((unsigned char)s[at + i]) != tolower((unsigned char)key[i])) return false;
    return true;
}

bool airplayParseResponse(const std::string &buf, int &code, std::string &body, size_t &consumed)
{
    size_t end = buf.find("\r\n\r\n");
    if (end == std::string::npos) return false;
    if (buf.compare(0, 5, "HTTP/") != 0 && buf.compare(0, 5, "RTSP/") != 0) return false;
    size_t sp = buf.find(' ');
    if (sp == std::string::npos || sp > end) return false;
    code = atoi(buf.c_str() + sp + 1);

    size_t length = 0;
    for (size_t line = buf.find("\r\n") + 2; line < end;)
    {
        size_t eol = buf.find("\r\n", line);
        if (iequalsPrefix(buf, line, "content-length:"))
            length = (size_t)strtoul(buf.c_str() + line + 15, nullptr, 10);
        line = eol + 2;
    }
    size_t start = end + 4;
    if (length > AIRPLAY_RESPONSE_MAX)
    {
        // Larger than anything a receiver sends here: report it rather than wait for it.
        code = -1;
        body.clear();
        consumed = start;
        return true;
    }
    if (buf.size() < start + length) return false;
    body = buf.substr(start, length);
    consumed = start + length;
    return true;
}

// "name: <number>" anywhere in body.
static bool scrubValue(const std::string &body, const char *name, double &out)
{
    size_t at = body.find(name);
    if (at == std::string::npos) return false;
    at += strlen(name);
    while (at < body.size() && (body[at] == ':' || body[at] == ' ')) at++;
    char *end = nullptr;
    out = strtod(body.c_str() + at, &end);
    return end != body.c_str() + at;
}

bool airplayParseScrub(const std::string &body, double &duration, double &position)
{
    return scrubValue(body, "duration", duration) && scrubValue(body, "position", position);
}

// The keys of the top-level dict and their values: "true"/"false" for <true/>/<false/>, the text
// of <real>/<integer>/<string>. A nested dict or array (loadedTimeRanges carries its own
// "duration") is skipped. False when there is no top-level dict.
static bool plistTopLevel(const std::string &p, std::map<std::string, std::string> &out)
{
    size_t at = p.find("<plist");
    if (at == std::string::npos) return false;
    at = p.find("<dict", at);
    if (at == std::string::npos) return false;
    if (p.compare(at, 7, "<dict/>") == 0) return true;
    at = p.find('>', at);
    if (at == std::string::npos) return false;
    at++;
    int depth = 0;
    std::string key;
    while ((at = p.find('<', at)) != std::string::npos)
    {
        size_t end = p.find('>', at);
        if (end == std::string::npos) return false;
        std::string tag = p.substr(at + 1, end - at - 1);
        size_t next = end + 1;
        if (tag == "/dict" || tag == "/array")
        {
            if (depth == 0) return true; // end of the top-level dict
            depth--;
        }
        else if (tag == "dict" || tag == "array")
            depth++;
        else if (depth == 0 && tag == "key")
        {
            size_t close = p.find("</key>", next);
            if (close == std::string::npos) return false;
            key = p.substr(next, close - next);
            next = close + 6;
        }
        else if (depth == 0 && !key.empty() && (tag == "true/" || tag == "false/"))
        {
            out[key] = tag == "true/" ? "true" : "false";
            key.clear();
        }
        else if (depth == 0 && !key.empty() && !tag.empty() && tag[0] != '/' && tag.back() != '/')
        {
            size_t close = p.find('<', next);
            if (close == std::string::npos) return false;
            out[key] = p.substr(next, close - next);
            key.clear();
            next = close;
        }
        at = next;
    }
    return true;
}

static bool plistNumber(const std::map<std::string, std::string> &m, const char *name, double &out)
{
    auto it = m.find(name);
    if (it == m.end()) return false;
    char *end = nullptr;
    out = strtod(it->second.c_str(), &end); // "inf" parses as infinity
    return end != it->second.c_str();
}

static bool plistBool(const std::map<std::string, std::string> &m, const char *name)
{
    auto it = m.find(name);
    return it != m.end() && it->second == "true";
}

// Whole seconds of a finite, non-negative value, saturating instead of overflowing.
static int32_t airplaySeconds(double v)
{
    return v >= (double)INT32_MAX ? INT32_MAX : (int32_t)v;
}

bool airplayParsePlaybackInfo(const std::string &plist, CastStatus &st)
{
    st = CastStatus();
    std::map<std::string, std::string> m;
    if (!plistTopLevel(plist, m)) return false;

    double duration = 0, position = 0, rate = 0;
    bool has_duration = plistNumber(m, "duration", duration);
    plistNumber(m, "position", position);
    plistNumber(m, "rate", rate);

    if (!has_duration)
    {
        // An item that is still loading carries a uuid; no item at all is idle.
        if (m.count("uuid")) st.state = CastState::Buffering;
        return true;
    }

    st.duration = (std::isfinite(duration) && duration > 0) ? airplaySeconds(duration) : -1;
    st.position = (std::isfinite(position) && position >= 0) ? airplaySeconds(position) : -1;
    // playbackBufferEmpty stays true while playing or paused (Apple TV 3), so readyToPlay decides.
    if (rate > 0)
        st.state = CastState::Playing;
    else if (plistBool(m, "readyToPlay"))
        st.state = CastState::Paused;
    else
        st.state = CastState::Buffering;
    return true;
}

CastState airplayResolveState(CastState parsed, bool seen_loaded)
{
    if (parsed == CastState::Idle && !seen_loaded) return CastState::Error;
    return parsed;
}

int32_t airplaySeekTarget(double position, double duration, int32_t delta)
{
    if (!std::isfinite(duration) || !(duration > 0)) return -1;
    double t = position + delta;
    if (t > duration) t = duration;
    if (!(t > 0)) t = 0;
    return airplaySeconds(t);
}

std::string airplayHttpError(int code, const std::string &path)
{
    if (code == 401 || code == 403 || code == 470)
        return "airplay pairing not supported yet";
    if ((code == 404 || code == 501) && path == "/play")
        return "this airplay receiver cannot play links";
    return "airplay http " + std::to_string(code);
}

bool appleTvIsTvos(const std::string &model)
{
    static const char prefix[] = "AppleTV";
    const size_t n = sizeof(prefix) - 1;
    if (model.compare(0, n, prefix) != 0) return false;
    size_t i = n;
    long major = 0;
    while (i < model.size() && isdigit((unsigned char)model[i]) && major < 1000)
        major = major * 10 + (model[i++] - '0');
    if (i == n || i >= model.size() || model[i] != ',') return false;
    return major >= 5;
}

#endif // DISABLE_CAST
