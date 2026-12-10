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

// Sonos local WebSocket API: the messages for playing an audio clip
// (namespace audioClip:1) over whatever a speaker is playing. Pure, natively
// tested. Each message is a JSON array [header, body].
// https://docs.sonos.com/docs/control-sonos-players-locally
#pragma once
#include <cstdint>
#include <string>

#define SONOS_WS_API_KEY "123e4567-e89b-12d3-a456-426655440000"
#define SONOS_WS_PROTOCOL "v1.api.smartspeaker.audio"

std::string sonosWsUrl(const std::string &ip);            // wss://<ip>:1443/websocket/api
std::string sonosWsHouseholdRequest();                    // [{},{}]: any reply names the household
std::string sonosWsGroupsRequest(const std::string &household);
std::string sonosWsClipRequest(const std::string &player, const std::string &stream_url, int32_t volume); // volume < 0: omitted

bool sonosWsHouseholdId(const std::string &reply, std::string &id);
// The player whose websocketUrl is ws_url. err: "speaker not found" / "this sonos cannot play clips".
bool sonosWsPlayerId(const std::string &reply, const std::string &ws_url, std::string &id, std::string &err);
// True when the header says success; else err = the body's reason (or errorCode), lowercased.
bool sonosWsClipResult(const std::string &reply, std::string &err);
