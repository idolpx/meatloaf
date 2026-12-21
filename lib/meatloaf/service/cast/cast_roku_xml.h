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

// Roku ECP XML parsing (pure).
#pragma once
#include "cast_driver.h"
#include <functional>
#include <string>

bool rokuParseMediaPlayer(const std::string &xml, CastStatus &out);
std::string rokuParseDeviceName(const std::string &xml);

// Roku ECP request construction (pure).
std::string rokuPercentEncode(const std::string &s);
// Path+query that plays the media: YouTube in its app (837), any other link in Meatloaf Player
// (channel "dev") with t=v/a/i from the media kind (no t when unknown); "" when the media is empty.
std::string rokuLaunchPath(const CastMedia &m);
// Play key (a toggle) decision for pause/resume: 1 = send, 0 = already there or in flux (do
// not send), -1 = nothing is playing (Idle/Error).
int rokuPlayKeyAction(bool want_playing, CastState cur);
// Channel id of the <plugin> element in /query/media-player; "" when absent.
std::string rokuPluginId(const std::string &xml);

// Meatloaf Player: the Roku channel Meatloaf installs as the developer ("dev") channel.
#define ROKU_PLAYER_NAME "Meatloaf Player"
// /query/device-info
bool rokuDeveloperEnabled(const std::string &device_info_xml);
std::string rokuSerialNumber(const std::string &device_info_xml);
// /query/apps: version of the installed Meatloaf Player; "" when the dev slot is empty or holds
// another channel.
std::string rokuPlayerVersion(const std::string &apps_xml);
// /query/media-player or /query/active-app: Meatloaf Player is the one in front.
bool rokuPlayerIsCurrent(const std::string &xml);
// ECP input events, delivered to the running channel.
std::string rokuInputSeek(int32_t sec);
std::string rokuInputCmd(const char *cmd);
// multipart/form-data body for POST /plugin_install (boundary without the leading "--").
std::string rokuInstallBody(const std::string &boundary, const uint8_t *zip, size_t len);
// What the developer installer's answer means.
CastResult rokuInstallResult(int http_code, const std::string &body);

// HTTP digest auth for the developer installer, done by hand: the Roku closes the connection after
// its 401 challenge, so the authorized request has to go out on a new connection (RFC 2617, qop=auth).
struct RokuDigest
{
    std::string realm, nonce, qop;
};
// The WWW-Authenticate value ("Digest qop=\"auth\", realm=..., nonce=..."); false without a nonce.
bool rokuParseDigestChallenge(const std::string &header, RokuDigest &out);
// The Authorization value for one request (nc 00000001). md5hex returns the lowercase hex MD5.
std::string rokuDigestAuthorization(const RokuDigest &d, const std::string &user, const std::string &password,
                                    const std::string &method, const std::string &uri, const std::string &cnonce,
                                    const std::function<std::string(const std::string &)> &md5hex);
