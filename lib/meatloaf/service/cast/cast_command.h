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

// cast:// command parsing, status formatting, media resolution, naming
#pragma once
#include "cast_driver.h"
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <string>
#include <utility>
#include <vector>

enum class CastVerb { Play, Pause, Resume, Stop, Seek, FastForward, Rewind, Next, Prev, Volume, Mute, Unmute, Install, Clip, Pair };

struct CastCommand
{
    CastVerb verb = CastVerb::Stop;
    std::string arg;
    int32_t seconds = 0;
    bool relative = false;
    int32_t level = 0; // Volume: 0-100, or a signed step when relative; Clip: 0-100, or -1 = speaker default
};

bool castParseCommand(const std::string &line, CastCommand &out, std::string &err);
bool castYouTubeId(const std::string &link, std::string &id);
// Content type from the extension; an unknown extension answers "video/mp4" with kind Unknown.
std::string castContentType(const std::string &path, CastKind &kind);
bool castLocalUrl(const std::string &path, const std::string &ip,
                  const std::vector<std::string> &web_roots, std::string &url, std::string &err);
bool castResolveMedia(const std::string &arg, const std::string &ip,
                      const std::vector<std::string> &web_roots,
                      const std::function<bool(const std::string &)> &local_file_ok,
                      CastMedia &out, std::string &err);
// Longest status line, CR included, a C64 INPUT# can take (its buffer is 88 bytes).
static const size_t CAST_STATUS_MAX = 88;
std::string castFormatStatus(const CastStatus &st);

class CastLineBuffer
{
public:
    static const size_t MAX = 1024;
    void feed(const uint8_t *p, size_t n);
    bool next(std::string &line, bool &overflow);
    void clear();

private:
    std::string cur_;
    bool over_ = false;
    std::deque<std::pair<std::string, bool>> ready_;
};

// One entry per IP: a player found by two protocols (a Roku also answering AirPlay) keeps the
// type that has a driver (Roku, Chromecast) over a stub type, else the first found; a kept
// entry with no name takes the other's. Order of first appearance is preserved.
void castDedupeByIp(std::vector<CastDevice> &devs);
void castAssignNames(std::vector<CastDevice> &devs);
bool castNameMatches(const std::string &name, const std::string &pattern);

// The part of a cast:// path after "cast://": "<device>[#<fragment>]". The fragment is either a
// link to play ("#http://...") or "u=<link>" and/or "c=<command>" ("#u=<link>&c=pause",
// "#c=vol%2050"). The link is kept as typed; the command is percent-decoded. An empty device
// means the last player opened.
struct CastOpenTarget
{
    std::string device;
    std::string url;
    std::string control;
    bool hasAction() const { return !url.empty() || !control.empty(); }
};
void castParseOpenTarget(const std::string &rest, CastOpenTarget &out);
