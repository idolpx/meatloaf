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

#if !defined(DISABLE_CAST) && !defined(MIN_CONFIG) // MEATLOAF-GATE

#include "cast_sonos_ws.h"

#include <cctype>
#include <cstdlib>
// This build has no -DNDEBUG, so nlohmann's default JSON_ASSERT -> assert()
// pulls __PRETTY_FUNCTION__ strings into .flash.rodata. Keep the abort on a
// failed invariant, without the assert text.
#ifndef JSON_ASSERT
#define JSON_ASSERT(x) do { if (!(x)) std::abort(); } while (0)
#endif
#include <json.hpp>

using json = nlohmann::json;

// A reply is [header, body]; anything else is not one.
static bool wsReply(const std::string &s, json &j)
{
    j = json::parse(s, nullptr, false);
    return !j.is_discarded() && j.is_array() && j.size() >= 1 && j[0].is_object();
}

static std::string wsStr(const json &o, const char *key)
{
    if (!o.is_object()) return "";
    auto it = o.find(key);
    if (it == o.end() || !it->is_string()) return "";
    return it->get<std::string>();
}

std::string sonosWsUrl(const std::string &ip)
{
    return "wss://" + ip + ":1443/websocket/api";
}

std::string sonosWsHouseholdRequest()
{
    return "[{},{}]";
}

std::string sonosWsGroupsRequest(const std::string &household)
{
    json j = json::array({json::object(), json::object()});
    j[0]["namespace"] = "groups:1";
    j[0]["command"] = "getGroups";
    j[0]["householdId"] = household;
    return j.dump(-1, ' ', false, json::error_handler_t::replace);
}

std::string sonosWsClipRequest(const std::string &player, const std::string &stream_url, int32_t volume)
{
    json j = json::array({json::object(), json::object()});
    j[0]["namespace"] = "audioClip:1";
    j[0]["command"] = "loadAudioClip";
    j[0]["playerId"] = player;
    j[1]["name"] = "Meatloaf";
    j[1]["appId"] = "cc.meatloaf";
    j[1]["streamUrl"] = stream_url;
    if (volume >= 0) j[1]["volume"] = volume;
    // A URL from the C64 may hold bytes that are not UTF-8; dump() would abort (-fno-exceptions).
    return j.dump(-1, ' ', false, json::error_handler_t::replace);
}

bool sonosWsHouseholdId(const std::string &reply, std::string &id)
{
    json j;
    if (!wsReply(reply, j)) return false;
    id = wsStr(j[0], "householdId");
    return !id.empty();
}

bool sonosWsPlayerId(const std::string &reply, const std::string &ws_url, std::string &id, std::string &err)
{
    json j;
    if (!wsReply(reply, j) || j.size() < 2 || !j[1].is_object())
    {
        err = "bad response";
        return false;
    }
    auto players = j[1].find("players");
    if (players != j[1].end() && players->is_array())
    {
        for (const auto &p : *players)
        {
            if (wsStr(p, "websocketUrl") != ws_url) continue;
            auto caps = p.find("capabilities");
            bool clip = false;
            if (caps != p.end() && caps->is_array())
                for (const auto &c : *caps)
                    if (c.is_string() && c.get<std::string>() == "AUDIO_CLIP") clip = true;
            if (!clip)
            {
                err = "this sonos cannot play clips";
                return false;
            }
            id = wsStr(p, "id");
            if (id.empty())
            {
                err = "bad response";
                return false;
            }
            return true;
        }
    }
    err = "speaker not found";
    return false;
}

bool sonosWsClipResult(const std::string &reply, std::string &err)
{
    json j;
    if (!wsReply(reply, j))
    {
        err = "bad response";
        return false;
    }
    auto ok = j[0].find("success");
    if (ok != j[0].end() && ok->is_boolean() && ok->get<bool>()) return true;
    std::string why;
    if (j.size() >= 2)
    {
        why = wsStr(j[1], "reason");
        if (why.empty()) why = wsStr(j[1], "errorCode");
    }
    if (why.empty()) why = "clip failed";
    for (auto &ch : why) ch = (char)tolower((unsigned char)ch);
    err = why;
    return false;
}

#endif // DISABLE_CAST
