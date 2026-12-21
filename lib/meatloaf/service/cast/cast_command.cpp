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

#include "cast_command.h"
#include "string_utils.h"

#include <cctype>
#include <cerrno>
#include <cstdint>
#include <cstdlib>

static std::string lowerAscii(std::string s)
{
    for (auto &c : s)
        if (c >= 'A' && c <= 'Z')
            c = (char)(c - 'A' + 'a');
    return s;
}

static std::string trim(const std::string &s)
{
    size_t b = 0, e = s.size();
    while (b < e && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n'))
        b++;
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n'))
        e--;
    return s.substr(b, e - b);
}

static bool parseInt(const std::string &s, long &v)
{
    if (s.empty())
        return false;
    char *end = nullptr;
    errno = 0;
    v = strtol(s.c_str(), &end, 10);
    return end && *end == '\0' && errno == 0 && v >= INT32_MIN && v <= INT32_MAX;
}

bool castParseCommand(const std::string &line, CastCommand &out, std::string &err)
{
    std::string l = trim(line);
    size_t sp = l.find_first_of(" \t");
    std::string verb = lowerAscii(l.substr(0, sp));
    std::string arg = sp == std::string::npos ? "" : trim(l.substr(sp));
    out = CastCommand();

    if (verb == "play")
    {
        if (arg.empty()) { out.verb = CastVerb::Resume; return true; } // a play button
        out.verb = CastVerb::Play;
        out.arg = arg;
        return true;
    }
    if (verb == "clip")
    {
        // clip <link> [volume]: a trailing number is the volume, the rest the link.
        size_t last = arg.find_last_of(" \t");
        std::string tail = last == std::string::npos ? arg : arg.substr(last + 1);
        std::string link = arg;
        out.level = -1;
        if (!tail.empty() && tail.find_first_not_of("0123456789") == std::string::npos)
        {
            long v;
            if (!parseInt(tail, v) || v > 100) { err = "bad volume"; return false; }
            out.level = (int32_t)v;
            link = last == std::string::npos ? "" : trim(arg.substr(0, last));
        }
        if (link.empty()) { err = "clip needs a link"; return false; }
        out.verb = CastVerb::Clip;
        out.arg = link;
        return true;
    }
    if (verb == "pair")
    {
        // pair [pin]: the 4 digits an Apple TV shows. Kept as text, a leading zero matters.
        if (!arg.empty() && (arg.size() != 4 || arg.find_first_not_of("0123456789") != std::string::npos))
        {
            err = "bad pin";
            return false;
        }
        out.verb = CastVerb::Pair;
        out.arg = arg;
        return true;
    }
    if (verb == "install")
    {
        if (arg.empty())
        {
            err = "install needs a password";
            return false;
        }
        out.verb = CastVerb::Install;
        out.arg = arg; // kept as typed: a password is case-sensitive
        return true;
    }
    if (verb == "pause") { out.verb = CastVerb::Pause; return true; }
    if (verb == "resume") { out.verb = CastVerb::Resume; return true; }
    if (verb == "next" || verb == "prev" || verb == "previous")
    {
        if (!arg.empty()) { err = "unexpected argument"; return false; }
        out.verb = verb == "next" ? CastVerb::Next : CastVerb::Prev;
        return true;
    }
    if (verb == "stop") { out.verb = CastVerb::Stop; return true; }
    if (verb == "seek")
    {
        long v;
        if (!parseInt(arg, v)) { err = "bad seek"; return false; }
        out.verb = CastVerb::Seek;
        out.seconds = (int32_t)v;
        out.relative = arg[0] == '+' || arg[0] == '-';
        return true;
    }
    if (verb == "ff" || verb == "rew")
    {
        long v = 30;
        if (!arg.empty() && (!parseInt(arg, v) || v < 0)) { err = "bad seconds"; return false; }
        out.verb = verb == "ff" ? CastVerb::FastForward : CastVerb::Rewind;
        out.seconds = (int32_t)v;
        return true;
    }
    if (verb == "vol" || verb == "volume")
    {
        long v;
        if (!parseInt(arg, v)) { err = "bad volume"; return false; }
        out.verb = CastVerb::Volume;
        out.relative = arg[0] == '+' || arg[0] == '-';
        if (!out.relative && v > 100) { err = "bad volume"; return false; }
        if (v < -100) v = -100;
        if (v > 100) v = 100;
        out.level = (int32_t)v;
        return true;
    }
    if (verb == "mute" || verb == "unmute")
    {
        if (!arg.empty()) { err = "unexpected argument"; return false; }
        out.verb = verb == "mute" ? CastVerb::Mute : CastVerb::Unmute;
        return true;
    }
    err = "unknown command";
    return false;
}

bool castYouTubeId(const std::string &link, std::string &id)
{
    std::string s = link;
    size_t p = s.find("://");
    if (p != std::string::npos)
        s = s.substr(p + 3);
    std::string low = lowerAscii(s);
    const char *prefixes[] = {"www.", "m."};
    for (auto pf : prefixes)
    {
        std::string P(pf);
        if (low.compare(0, P.size(), P) == 0)
        {
            s = s.substr(P.size());
            low = low.substr(P.size());
        }
    }
    std::string rest;
    if (low.compare(0, 9, "youtu.be/") == 0)
        rest = s.substr(9);
    else if (low.compare(0, 18, "youtube.com/watch?") == 0)
    {
        std::string q = "&" + s.substr(18);
        size_t v = q.find("&v=");
        if (v == std::string::npos)
            return false;
        rest = q.substr(v + 3);
    }
    else if (low.compare(0, 18, "youtube.com/shorts") == 0 && s.size() > 19 && s[18] == '/')
        rest = s.substr(19);
    else
        return false;
    size_t e = rest.find_first_of("&?#/");
    rest = rest.substr(0, e);
    if (rest.empty())
        return false;
    for (unsigned char c : rest)
        if (!isalnum(c) && c != '_' && c != '-')
            return false;
    id = rest;
    return true;
}

std::string castContentType(const std::string &path, CastKind &kind)
{
    kind = CastKind::Unknown;
    size_t d = path.rfind('.');
    size_t sl = path.rfind('/');
    std::string ext = (d == std::string::npos || (sl != std::string::npos && d < sl)) ? "" : lowerAscii(path.substr(d + 1));
    struct E { const char *ext, *type; CastKind kind; };
    static const E tbl[] = {
        {"mp3", "audio/mpeg", CastKind::Audio}, {"m4a", "audio/mp4", CastKind::Audio},
        {"aac", "audio/aac", CastKind::Audio}, {"ogg", "audio/ogg", CastKind::Audio},
        {"flac", "audio/flac", CastKind::Audio}, {"wav", "audio/wav", CastKind::Audio},
        {"mp4", "video/mp4", CastKind::Video}, {"m4v", "video/mp4", CastKind::Video},
        {"webm", "video/webm", CastKind::Video}, {"mkv", "video/x-matroska", CastKind::Video},
        {"m3u8", "application/x-mpegURL", CastKind::Video},
        {"jpg", "image/jpeg", CastKind::Image}, {"jpeg", "image/jpeg", CastKind::Image},
        {"png", "image/png", CastKind::Image}, {"gif", "image/gif", CastKind::Image},
        {"bmp", "image/bmp", CastKind::Image}, {"webp", "image/webp", CastKind::Image}};
    for (auto &e : tbl)
        if (ext == e.ext)
        {
            kind = e.kind;
            return e.type;
        }
    return "video/mp4";
}

static std::string pctEncodePath(const std::string &p)
{
    static const char *hex = "0123456789ABCDEF";
    std::string o;
    for (unsigned char c : p)
    {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '.' || c == '_' || c == '~' || c == '/')
            o += (char)c;
        else
        {
            o += '%';
            o += hex[c >> 4];
            o += hex[c & 15];
        }
    }
    return o;
}

bool castLocalUrl(const std::string &path, const std::string &ip,
                  const std::vector<std::string> &web_roots, std::string &url, std::string &err)
{
    if (path.empty() || path[0] != '/')
    {
        err = "absolute path required";
        return false;
    }
    std::string norm;
    for (char c : path)
        if (!(c == '/' && !norm.empty() && norm.back() == '/'))
            norm += c;
    {
        size_t i = 1;
        while (i <= norm.size())
        {
            size_t e = norm.find('/', i);
            if (e == std::string::npos) e = norm.size();
            std::string seg = norm.substr(i, e - i);
            if (seg == "." || seg == "..")
            {
                err = "invalid path";
                return false;
            }
            i = e + 1;
        }
    }
    for (auto &r : web_roots)
        if (!r.empty() && norm.compare(0, r.size(), r) == 0)
        {
            err = "web root not allowed";
            return false;
        }
    if (ip.empty())
    {
        err = "no network";
        return false;
    }
    url = "http://" + ip + pctEncodePath(norm);
    return true;
}

bool castResolveMedia(const std::string &arg, const std::string &ip,
                      const std::vector<std::string> &web_roots,
                      const std::function<bool(const std::string &)> &local_file_ok,
                      CastMedia &out, std::string &err)
{
    out = CastMedia();
    std::string id;
    if (castYouTubeId(arg, id))
    {
        out.kind = CastMedia::YouTube;
        out.value = id;
        return true;
    }
    std::string low = lowerAscii(arg.substr(0, 8));
    if (low.compare(0, 7, "http://") == 0 || low.compare(0, 8, "https://") == 0)
    {
        out.kind = CastMedia::Url;
        out.value = arg;
        out.content_type = castContentType(arg.substr(0, arg.find_first_of("?#")), out.media);
        out.audio = out.media == CastKind::Audio;
        return true;
    }
    if (!arg.empty() && arg[0] == '/')
    {
        std::string url;
        if (!castLocalUrl(arg, ip, web_roots, url, err))
            return false;
        if (!local_file_ok || !local_file_ok(arg))
        {
            err = "file not found";
            return false;
        }
        out.kind = CastMedia::Url;
        out.value = url;
        out.content_type = castContentType(arg, out.media);
        out.audio = out.media == CastKind::Audio;
        return true;
    }
    err = "unsupported link";
    return false;
}

std::string castFormatStatus(const CastStatus &st)
{
    const char *state = "idle";
    switch (st.state)
    {
    case CastState::Idle: state = "idle"; break;
    case CastState::Buffering: state = "buffering"; break;
    case CastState::Playing: state = "playing"; break;
    case CastState::Paused: state = "paused"; break;
    case CastState::Error: state = "error"; break;
    }
    std::string q = st.state == CastState::Error ? st.error : st.source;
    for (auto &c : q)
        if (c == '"')
            c = '\'';
        else if ((unsigned char)c < 0x20)
            c = ' ';
    std::string o = state;
    o += ',';
    if (st.position >= 0) o += std::to_string(st.position);
    o += ',';
    if (st.duration >= 0) o += std::to_string(st.duration);
    o += ",\"";
    // C64 INPUT# holds 88 bytes: keep the whole line, CR included, within that
    // by shortening the quoted field to its tail ("..." marks the cut).
    const size_t fixed = o.size() + 2; // closing quote + CR
    const size_t room = fixed < CAST_STATUS_MAX ? CAST_STATUS_MAX - fixed : 0;
    if (q.size() > room)
    {
        if (room > 3)
        {
            size_t from = q.size() - (room - 3);
            while (from < q.size() && ((unsigned char)q[from] & 0xC0) == 0x80)
                from++; // start on a character boundary, not inside a UTF-8 sequence
            q = "..." + q.substr(from);
        }
        else
            q.clear();
    }
    o += q + "\"\r";
    return o;
}

void CastLineBuffer::feed(const uint8_t *p, size_t n)
{
    for (size_t i = 0; i < n; i++)
    {
        char c = (char)p[i];
        if (c == '\r' || c == '\n')
        {
            if (over_)
                ready_.push_back({std::string(), true});
            else if (!cur_.empty())
                ready_.push_back({cur_, false});
            cur_.clear();
            over_ = false;
        }
        else if (!over_)
        {
            if (cur_.size() >= MAX)
            {
                over_ = true;
                cur_.clear();
            }
            else
                cur_ += c;
        }
    }
}

bool CastLineBuffer::next(std::string &line, bool &overflow)
{
    if (ready_.empty())
        return false;
    line = ready_.front().first;
    overflow = ready_.front().second;
    ready_.pop_front();
    return true;
}

void CastLineBuffer::clear()
{
    cur_.clear();
    over_ = false;
    ready_.clear();
}

// AppleTV is left out on purpose although it has a driver now: an _airplay answer is a fallback,
// and a player's own protocol (a Roku's ECP, a Sonos's UPnP) must win the IP dedupe over it.
static bool castHasDriver(CastType t)
{
    return t == CastType::Roku || t == CastType::Chromecast || t == CastType::Sonos;
}

void castDedupeByIp(std::vector<CastDevice> &devs)
{
    std::vector<CastDevice> out;
    for (auto &d : devs)
    {
        CastDevice *k = nullptr;
        for (auto &o : out)
            if (o.ip == d.ip) { k = &o; break; }
        if (!k) { out.push_back(d); continue; }
        if (castHasDriver(d.type) && !castHasDriver(k->type))
        {
            std::string name = k->name, model = k->model;
            *k = d;
            if (k->name.empty()) k->name = name;
            if (k->model.empty()) k->model = model;
        }
        else
        {
            if (k->name.empty()) k->name = d.name;
            if (k->model.empty()) k->model = d.model;
        }
    }
    devs.swap(out);
}

void castAssignNames(std::vector<CastDevice> &devs)
{
    std::vector<CastDevice> out;
    for (auto &d : devs)
    {
        bool dup = false;
        for (auto &o : out)
            if (o.ip == d.ip && o.type == d.type) { dup = true; break; }
        if (!dup)
            out.push_back(d);
    }
    for (size_t i = 0; i < out.size(); i++)
    {
        std::string n = lowerAscii(out[i].name);
        for (auto &c : n)
            if (c == '/' || c == ':' || c == '\\' || c == ',' || c == '*' || c == '?' ||
                c == '=' || c == '"')
                c = '-';
        if (n.empty())
            n = out[i].ip;
        std::string cand = n;
        for (int k = 2;; k++)
        {
            bool used = false;
            for (size_t j = 0; j < i; j++)
                if (out[j].name == cand) { used = true; break; }
            if (!used)
                break;
            cand = n + " " + std::to_string(k);
        }
        out[i].name = cand;
    }
    devs = out;
}

bool castNameMatches(const std::string &name, const std::string &pattern)
{
    std::string e = name, p = pattern;
    return mstr::compareFilename(e, p, true, false);
}

static std::string castPercentDecode(const std::string &in)
{
    std::string o;
    for (size_t i = 0; i < in.size(); i++)
    {
        if (in[i] == '%' && i + 2 < in.size() && isxdigit((unsigned char)in[i + 1]) &&
            isxdigit((unsigned char)in[i + 2]))
        {
            o += (char)strtol(in.substr(i + 1, 2).c_str(), nullptr, 16);
            i += 2;
        }
        else
            o += in[i];
    }
    return o;
}

static bool castKeyIs(const std::string &s, size_t at, char key)
{
    return at + 1 < s.size() && tolower((unsigned char)s[at]) == key && s[at + 1] == '=';
}

void castParseOpenTarget(const std::string &rest, CastOpenTarget &out)
{
    out = CastOpenTarget();
    size_t hash = rest.find('#');
    out.device = rest.substr(0, hash);
    if (hash == std::string::npos) return;
    std::string frag = rest.substr(hash + 1);
    if (castKeyIs(frag, 0, 'c'))
    {
        // c=<command>[&u=<link>]: a command has no '&', so the first "&u=" ends it
        size_t u = frag.find("&u=");
        if (u == std::string::npos) u = frag.find("&U=");
        out.control = castPercentDecode(frag.substr(2, u == std::string::npos ? std::string::npos : u - 2));
        if (u != std::string::npos) out.url = frag.substr(u + 3);
    }
    else if (castKeyIs(frag, 0, 'u'))
    {
        // u=<link>[&c=<command>]: the link may hold '&' and '=', so the LAST "&c=" ends it
        size_t c = frag.rfind("&c=");
        size_t C = frag.rfind("&C=");
        if (c == std::string::npos || (C != std::string::npos && C > c)) c = C;
        out.url = frag.substr(2, c == std::string::npos ? std::string::npos : c - 2);
        if (c != std::string::npos) out.control = castPercentDecode(frag.substr(c + 3));
    }
    else
        out.url = frag;
}

#endif // DISABLE_CAST
