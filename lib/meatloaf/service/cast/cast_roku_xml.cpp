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

#include "cast_roku_xml.h"

#include <cstdlib>

// Text content of the first <tag>...</tag>; false when absent.
static bool tagText(const std::string &xml, const std::string &tag, std::string &out)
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

// Value of attribute `attr` on the first <player ...> element.
static bool playerAttr(const std::string &xml, const std::string &attr, std::string &out)
{
    size_t t = xml.find("<player");
    if (t == std::string::npos) return false;
    size_t end = xml.find('>', t);
    if (end == std::string::npos) return false;
    std::string head = xml.substr(t, end - t);
    std::string key = " " + attr + "=\"";
    size_t a = head.find(key);
    if (a == std::string::npos) return false;
    a += key.size();
    size_t b = head.find('"', a);
    if (b == std::string::npos) return false;
    out = head.substr(a, b - a);
    return true;
}

// "12345 ms" -> whole seconds, floor; -1 when missing/invalid.
static int32_t msToSeconds(const std::string &xml, const std::string &tag)
{
    std::string t;
    if (!tagText(xml, tag, t)) return -1;
    char *end = nullptr;
    long ms = strtol(t.c_str(), &end, 10);
    if (end == t.c_str() || ms < 0) return -1;
    return (int32_t)(ms / 1000);
}

bool rokuParseMediaPlayer(const std::string &xml, CastStatus &out)
{
    std::string st;
    if (!playerAttr(xml, "state", st)) return false;
    CastStatus s;
    if (st == "play") s.state = CastState::Playing;
    else if (st == "pause") s.state = CastState::Paused;
    else if (st == "buffer" || st == "startup") s.state = CastState::Buffering;
    else s.state = CastState::Idle; // close, stop, none, unknown
    s.position = msToSeconds(xml, "position");
    s.duration = msToSeconds(xml, "duration");
    out = s;
    return true;
}

std::string rokuParseDeviceName(const std::string &xml)
{
    std::string n;
    if (tagText(xml, "user-device-name", n) && !n.empty()) return n;
    if (tagText(xml, "friendly-device-name", n) && !n.empty()) return n;
    return "";
}

std::string rokuPercentEncode(const std::string &s)
{
    static const char *hex = "0123456789ABCDEF";
    std::string o;
    for (unsigned char c : s)
    {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~')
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

bool rokuPlayPath(const CastMedia &m, std::string &path, std::string &err)
{
    if (m.value.empty())
    {
        err = "no media";
        return false;
    }
    if (m.kind == CastMedia::YouTube)
        path = "/launch/837?contentId=" + rokuPercentEncode(m.value) + "&mediaType=movie";
    else
        path = std::string("/input/15985?t=") + (m.audio ? "a" : "v") + "&u=" + rokuPercentEncode(m.value) +
               "&k=(null)";
    return true;
}

int rokuPlayKeyAction(bool want_playing, CastState cur)
{
    if (cur == CastState::Idle || cur == CastState::Error) return -1;
    if (want_playing) return cur == CastState::Paused ? 1 : 0;
    return cur == CastState::Playing ? 1 : 0;
}

std::string rokuPluginId(const std::string &xml)
{
    size_t t = xml.find("<plugin");
    if (t == std::string::npos) return "";
    size_t end = xml.find('>', t);
    if (end == std::string::npos) return "";
    std::string head = xml.substr(t, end - t);
    size_t a = head.find(" id=\"");
    if (a == std::string::npos) return "";
    a += 5;
    size_t b = head.find('"', a);
    return b == std::string::npos ? "" : head.substr(a, b - a);
}

#endif // DISABLE_CAST
