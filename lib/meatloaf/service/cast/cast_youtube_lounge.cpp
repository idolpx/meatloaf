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

// YouTube lounge exchange text. Protocol notes are in cast_youtube_lounge.h.
// MEATLOAF-GATE
#if !defined(DISABLE_CAST) && !defined(MIN_CONFIG)

#include "cast_youtube_lounge.h"

#include <cstdlib>
#include <cstring>
// This build has no -DNDEBUG, so nlohmann's default JSON_ASSERT -> assert()
// pulls __PRETTY_FUNCTION__ strings into .flash.rodata. Keep the abort on a
// failed invariant, without the assert text.
#ifndef JSON_ASSERT
#define JSON_ASSERT(x) do { if (!(x)) std::abort(); } while (0)
#endif
#include <json.hpp>

using json = nlohmann::json;

std::string ytMdxStatusRequest() { return "{\"type\":\"getMdxSessionStatus\"}"; }

std::string ytMdxScreenId(const std::string &s)
{
    json j = json::parse(s, nullptr, false); // -fno-exceptions: never the throwing form
    if (j.is_discarded() || !j.is_object()) return "";
    auto t = j.find("type");
    if (t == j.end() || !t->is_string() || t->get<std::string>() != "mdxSessionStatus") return "";
    auto d = j.find("data");
    if (d == j.end() || !d->is_object()) return "";
    auto id = d->find("screenId");
    return (id != d->end() && id->is_string()) ? id->get<std::string>() : "";
}

std::string ytFormEscape(const std::string &v)
{
    static const char *hex = "0123456789ABCDEF";
    std::string o;
    for (unsigned char c : v)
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

std::string ytLoungeTokenBody(const std::string &screen_id) { return "screen_ids=" + ytFormEscape(screen_id); }

bool ytParseLoungeToken(const std::string &s, std::string &token)
{
    json j = json::parse(s, nullptr, false);
    if (j.is_discarded() || !j.is_object()) return false;
    auto sc = j.find("screens");
    if (sc == j.end() || !sc->is_array() || sc->empty() || !(*sc)[0].is_object()) return false;
    auto t = (*sc)[0].find("loungeToken");
    if (t == (*sc)[0].end() || !t->is_string() || t->get<std::string>().empty()) return false;
    token = t->get<std::string>();
    return true;
}

std::string ytBindUrl(const std::string &sid, const std::string &gsessionid, int32_t rid)
{
    std::string u = "https://www.youtube.com/api/lounge/bc/bind?";
    if (!sid.empty()) u += "SID=" + ytFormEscape(sid) + "&gsessionid=" + ytFormEscape(gsessionid) + "&";
    return u + "RID=" + std::to_string(rid) + "&VER=8&CVER=1";
}

std::string ytBindBody()
{
    // The id only has to be stable for this remote; the app string is the one casttube sends.
    return "device=REMOTE_CONTROL&id=meatloafmeatloafmeatloaf00&name=Meatloaf&mdx-version=3"
           "&pairing_type=cast&app=android-phone-13.14.55";
}

// The quoted string after `marker` (e.g. ["c"," ), up to the next quote.
static bool quotedAfter(const std::string &text, const char *marker, std::string &out)
{
    size_t at = text.find(marker);
    if (at == std::string::npos) return false;
    at += strlen(marker);
    size_t end = text.find('"', at);
    if (end == std::string::npos || end == at) return false;
    out = text.substr(at, end - at);
    return true;
}

bool ytParseBind(const std::string &text, std::string &sid, std::string &gsessionid)
{
    std::string s, g;
    if (!quotedAfter(text, "[\"c\",\"", s) || !quotedAfter(text, "[\"S\",\"", g)) return false;
    sid = s;
    gsessionid = g;
    return true;
}

std::string ytSetPlaylistBody(const std::string &video_id)
{
    return "req0__sc=setPlaylist&req0_videoId=" + ytFormEscape(video_id) +
           "&req0_currentTime=0&req0_currentIndex=-1&req0_listId=&req0_audioOnly=false&count=1";
}

#endif // DISABLE_CAST
