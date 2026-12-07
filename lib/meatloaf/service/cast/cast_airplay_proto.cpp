// AirPlay 1 request text and response parsing. Protocol notes are in cast_drivers.h.
// MEATLOAF-GATE
#if !defined(DISABLE_CAST) && !defined(MIN_CONFIG)

#include "cast_airplay_proto.h"

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>

std::string airplayRequest(const std::string &method, const std::string &path, const std::string &session_id,
                           const std::string &body, const std::string &content_type)
{
    std::string r = method + " " + path + " HTTP/1.1\r\n";
    r += "User-Agent: MediaControl/1.0\r\n";
    r += "X-Apple-Session-ID: " + session_id + "\r\n";
    if (!content_type.empty()) r += "Content-Type: " + content_type + "\r\n";
    r += "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n";
    return r + body;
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

// The element after <key>name</key>: "true"/"false" for <true/>/<false/>, else its text.
static bool plistValue(const std::string &plist, const char *name, std::string &out)
{
    std::string key = std::string("<key>") + name + "</key>";
    size_t at = plist.find(key);
    if (at == std::string::npos) return false;
    at = plist.find('<', at + key.size());
    if (at == std::string::npos) return false;
    if (plist.compare(at, 7, "<true/>") == 0) { out = "true"; return true; }
    if (plist.compare(at, 8, "<false/>") == 0) { out = "false"; return true; }
    size_t open_end = plist.find('>', at);
    size_t close = plist.find('<', open_end == std::string::npos ? at : open_end);
    if (open_end == std::string::npos || close == std::string::npos) return false;
    out = plist.substr(open_end + 1, close - open_end - 1);
    return true;
}

static bool plistNumber(const std::string &plist, const char *name, double &out)
{
    std::string v;
    if (!plistValue(plist, name, v)) return false;
    char *end = nullptr;
    out = strtod(v.c_str(), &end); // "inf" parses as infinity
    return end != v.c_str();
}

static bool plistBool(const std::string &plist, const char *name)
{
    std::string v;
    return plistValue(plist, name, v) && v == "true";
}

bool airplayParsePlaybackInfo(const std::string &plist, CastStatus &st)
{
    st = CastStatus();
    if (plist.find("<plist") == std::string::npos || plist.find("<dict") == std::string::npos)
        return false;

    double duration = 0, position = 0, rate = 0;
    bool has_duration = plistNumber(plist, "duration", duration);
    plistNumber(plist, "position", position);
    plistNumber(plist, "rate", rate);
    bool ready = plistBool(plist, "readyToPlay");
    bool empty = plistBool(plist, "playbackBufferEmpty");

    if (!has_duration)
        return true; // nothing loaded (or a load that failed): idle

    st.duration = (std::isfinite(duration) && duration > 0) ? (int32_t)duration : -1;
    st.position = (std::isfinite(position) && position >= 0) ? (int32_t)position : -1;
    if (rate > 0)
        st.state = CastState::Playing;
    else if (!ready || empty)
        st.state = CastState::Buffering;
    else
        st.state = CastState::Paused;
    return true;
}

int32_t airplaySeekTarget(double position, double duration, int32_t delta)
{
    double t = position + delta;
    if (duration > 0 && t > duration) t = duration;
    if (t < 0) t = 0;
    return (int32_t)t;
}

std::string airplayHttpError(int code, const std::string &path)
{
    if (code == 401 || code == 403 || code == 470)
        return "airplay pairing not supported yet";
    if ((code == 404 || code == 501) && path == "/play")
        return "this airplay receiver cannot play links";
    return "airplay http " + std::to_string(code);
}

#endif // DISABLE_CAST
