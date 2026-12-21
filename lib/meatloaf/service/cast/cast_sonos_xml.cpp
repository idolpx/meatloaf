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

// MEATLOAF-GATE
#if !defined(DISABLE_CAST) && !defined(MIN_CONFIG)

#include "cast_sonos_xml.h"
#include "cast_command.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

std::string sonosXmlEscape(const std::string &s)
{
    std::string o;
    for (char c : s)
    {
        switch (c)
        {
        case '&': o += "&amp;"; break;
        case '<': o += "&lt;"; break;
        case '>': o += "&gt;"; break;
        case '"': o += "&quot;"; break;
        case '\'': o += "&apos;"; break;
        default: o += c;
        }
    }
    return o;
}

std::string sonosXmlUnescape(const std::string &s)
{
    static const struct { const char *ent; char c; } map[] = {
        { "&amp;", '&' }, { "&lt;", '<' }, { "&gt;", '>' }, { "&quot;", '"' }, { "&apos;", '\'' },
    };
    std::string o;
    for (size_t i = 0; i < s.size();)
    {
        bool hit = false;
        if (s[i] == '&')
            for (const auto &m : map)
            {
                size_t n = strlen(m.ent);
                if (s.compare(i, n, m.ent) == 0)
                {
                    o += m.c;
                    i += n;
                    hit = true;
                    break;
                }
            }
        if (!hit) o += s[i++];
    }
    return o;
}

std::string sonosSoapEnvelope(const std::string &action, const std::string &args, const char *urn)
{
    return "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
           "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
           "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body>"
           "<u:" + action + " xmlns:u=\"" + urn + "\"><InstanceID>0</InstanceID>" + args +
           "</u:" + action + "></s:Body></s:Envelope>";
}

int32_t sonosHmsToSeconds(const std::string &hms)
{
    long part[3];
    int n = 0;
    const char *p = hms.c_str();
    while (n < 3)
    {
        char *end = nullptr;
        long v = strtol(p, &end, 10);
        if (end == p || v < 0) return -1;
        part[n++] = v;
        if (*end == '\0' || *end == '.') break; // fractional seconds ignored
        if (*end != ':') return -1;
        p = end + 1;
    }
    if (n != 3 || part[1] > 59 || part[2] > 59) return -1;
    long t = part[0] * 3600 + part[1] * 60 + part[2];
    return t > 2147483000L ? -1 : (int32_t)t;
}

std::string sonosSecondsToHms(int32_t sec)
{
    if (sec < 0) sec = 0;
    char b[24];
    snprintf(b, sizeof(b), "%ld:%02ld:%02ld", (long)(sec / 3600), (long)(sec / 60 % 60), (long)(sec % 60));
    return b;
}

// Text of the first <tag>...</tag>; false when absent.
static bool sonosTag(const std::string &xml, const std::string &tag, std::string &out)
{
    std::string open = "<" + tag + ">", close = "</" + tag + ">";
    size_t a = xml.find(open);
    if (a == std::string::npos) return false;
    a += open.size();
    size_t b = xml.find(close, a);
    if (b == std::string::npos) return false;
    out = xml.substr(a, b - a);
    return true;
}

bool sonosParseTransportState(const std::string &xml, CastState &out)
{
    std::string s;
    if (!sonosTag(xml, "CurrentTransportState", s)) return false;
    if (s == "PLAYING") out = CastState::Playing;
    else if (s == "PAUSED_PLAYBACK") out = CastState::Paused;
    else if (s == "TRANSITIONING") out = CastState::Buffering;
    else out = CastState::Idle; // STOPPED, NO_MEDIA_PRESENT, anything else
    return true;
}

void sonosParsePositionInfo(const std::string &xml, CastStatus &out)
{
    std::string t;
    out.position = sonosTag(xml, "RelTime", t) ? sonosHmsToSeconds(t) : -1;
    out.duration = sonosTag(xml, "TrackDuration", t) ? sonosHmsToSeconds(t) : -1;
    if (out.duration == 0) out.duration = -1; // a live stream reports 0:00:00
    out.source = sonosTag(xml, "TrackURI", t) ? sonosXmlUnescape(t) : "";
    // A link played in the radio form comes back as x-rincon-mp3radio://http://...:
    // report the link itself.
    static const std::string radio = "x-rincon-mp3radio://";
    if (out.source.compare(0, radio.size(), radio) == 0)
    {
        std::string rest = out.source.substr(radio.size());
        out.source = (rest.find("://") != std::string::npos) ? rest : "http://" + rest;
    }
}

int sonosFaultCode(const std::string &xml)
{
    std::string t;
    if (!sonosTag(xml, "errorCode", t)) return -1;
    char *end = nullptr;
    long v = strtol(t.c_str(), &end, 10);
    return (end == t.c_str() || v < 0) ? -1 : (int)v;
}

std::string sonosFaultText(int code)
{
    switch (code)
    {
    case 701: return "not available now"; // transition not available (e.g. nothing loaded)
    case 711: return "illegal seek target";
    case 714: return "unsupported media type";
    case 716: return "media not found";
    case 718: return "invalid instance";
    }
    return "sonos error " + std::to_string(code);
}

std::string sonosRoomName(const std::string &xml)
{
    std::string n;
    if (sonosTag(xml, "roomName", n) && !n.empty()) return sonosXmlUnescape(n);
    if (sonosTag(xml, "friendlyName", n) && !n.empty()) return sonosXmlUnescape(n);
    return "";
}

std::string sonosMdnsName(const std::string &instance)
{
    size_t at = instance.find('@');
    return at == std::string::npos ? "" : instance.substr(at + 1);
}

bool sonosPlayUri(const CastMedia &m, std::string &uri, std::string &err)
{
    if (m.value.empty())
    {
        err = "no media";
        return false;
    }
    if (m.kind == CastMedia::YouTube)
    {
        err = "youtube not supported on sonos";
        return false;
    }
    if (m.media == CastKind::Image)
    {
        err = "sonos cannot show images";
        return false;
    }
    uri = m.value;
    // A Sonos picks the format from the link's extension and refuses a radio stream that
    // has none (UPnP 714): send such a link in its radio form, as SoCo does.
    CastKind kind = CastKind::Unknown;
    castContentType(uri.substr(0, uri.find_first_of("?#")), kind);
    if (kind == CastKind::Unknown)
    {
        for (const char *scheme : { "http://", "https://" })
        {
            const size_t n = strlen(scheme);
            if (uri.compare(0, n, scheme) == 0)
            {
                uri = "x-rincon-mp3radio://" + uri.substr(n);
                break;
            }
        }
    }
    return true;
}

#endif // DISABLE_CAST
