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

// AirPlay 1 (Apple TV 2nd/3rd gen, no pairing): request text and response parsing, no I/O.
#pragma once
#include "cast_driver.h"
#include <cstddef>
#include <cstdint>
#include <string>

// A whole HTTP/1.1 request: request line, User-Agent, X-Apple-Session-ID, Content-Type (when given),
// Content-Length (always), blank line, body.
std::string airplayRequest(const std::string &method, const std::string &path, const std::string &session_id,
                           const std::string &body = "", const std::string &content_type = "");
// The request line and headers of such a request, through the blank line, for a body of
// content_length bytes sent separately (a streamed photo).
std::string airplayRequestHead(const std::string &method, const std::string &path, const std::string &session_id,
                               size_t content_length, const std::string &content_type = "");
// The bytes start like a JPEG (FF D8 FF): what PUT /photo takes.
bool airplayIsJpeg(const uint8_t *p, size_t n);
// The text/parameters body of POST /play.
std::string airplayPlayBody(const std::string &url);
// False until the status line, the headers and Content-Length bytes of body are all in buf (no
// Content-Length = no body); consumed = the bytes the response used. A Content-Length over
// AIRPLAY_RESPONSE_MAX answers true with code -1 (a broken or hostile reply).
#define AIRPLAY_RESPONSE_MAX 16384
bool airplayParseResponse(const std::string &buf, int &code, std::string &body, size_t &consumed);
// GET /scrub: "duration: <s>\nposition: <s>\n".
bool airplayParseScrub(const std::string &body, double &duration, double &position);
// GET /playback-info (an XML plist) to state, position and duration in whole seconds (-1 unknown).
bool airplayParsePlaybackInfo(const std::string &plist, CastStatus &st);
// position + delta, clamped to 0..duration; -1 when there is no duration (a live stream cannot be
// seeked: the receiver stops it).
int32_t airplaySeekTarget(double position, double duration, int32_t delta);
// The error a failed request reports.
std::string airplayHttpError(int code, const std::string &path);

// After /play an Apple TV 3 answers /playback-info with the new item (a top-level uuid, no
// duration) while the media loads; that parses as buffering. A receiver that cannot play the media
// (an HTTPS link it cannot verify, a codec it lacks) drops the item about half a second later and
// answers an empty dict, which parses as idle. So idle before anything loaded is a refused load.
#define AIRPLAY_LOAD_FAILED "cannot play this media"
CastState airplayResolveState(CastState parsed, bool seen_loaded);

// TXT "model" names a tvOS Apple TV (AppleTV5,* and later: HD and every 4K), which needs AirPlay 2
// pairing. Major numbers compare numerically. False for an empty or unknown model.
bool appleTvIsTvos(const std::string &model);
