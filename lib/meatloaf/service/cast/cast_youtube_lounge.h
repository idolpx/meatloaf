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

// YouTube on a Chromecast: the text of the "lounge" exchange that makes the YouTube receiver app
// play a video (the protocol casttube/pychromecast use). Pure, so it is natively tested.
//
//   1. Launch app YT_APP_ID, then ask it on YT_NS_MDX: {"type":"getMdxSessionStatus"}.
//      It answers {"type":"mdxSessionStatus","data":{"screenId":"..."}}.
//   2. POST YT_LOUNGE_TOKEN_URL, body ytLoungeTokenBody(screenId) -> JSON with the lounge token.
//   3. POST ytBindUrl() with header X-YouTube-LoungeId-Token, body ytBindBody() -> a text reply
//      carrying the session id (SID) and gsessionid.
//   4. POST ytBindUrl(sid, gsessionid, 1), body ytSetPlaylistBody(video) -> the TV plays it.
//
// After that the app reports the video on the ordinary media namespace, so status and every
// control go through the default media path.
#pragma once

#include <cstdint>
#include <string>

#define YT_APP_ID "233637DE"
#define YT_NS_MDX "urn:x-cast:com.google.youtube.mdx"
#define YT_LOUNGE_TOKEN_URL "https://www.youtube.com/api/lounge/pairing/get_lounge_token_batch"
#define YT_LOUNGE_HEADER "X-YouTube-LoungeId-Token"

std::string ytMdxStatusRequest();                                   // {"type":"getMdxSessionStatus"}
// The screenId of an mdxSessionStatus message, "" for anything else.
std::string ytMdxScreenId(const std::string &json);
std::string ytFormEscape(const std::string &v);                     // application/x-www-form-urlencoded
std::string ytLoungeTokenBody(const std::string &screen_id);
// screens[0].loungeToken. False when absent or not JSON.
bool ytParseLoungeToken(const std::string &json, std::string &token);
// The bind URL: with no session ids, the one that opens a session (RID=0).
std::string ytBindUrl(const std::string &sid = "", const std::string &gsessionid = "", int32_t rid = 0);
std::string ytBindBody();
// SID from ["c","<sid>",...] and gsessionid from ["S","<id>"]. False unless both are there.
bool ytParseBind(const std::string &text, std::string &sid, std::string &gsessionid);
std::string ytSetPlaylistBody(const std::string &video_id);
