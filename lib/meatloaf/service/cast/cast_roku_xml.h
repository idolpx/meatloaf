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
#include <string>

bool rokuParseMediaPlayer(const std::string &xml, CastStatus &out);
std::string rokuParseDeviceName(const std::string &xml);

// Roku ECP request construction (pure).
std::string rokuPercentEncode(const std::string &s);
// Path+query for a play request; false (err set) when the media is empty.
bool rokuPlayPath(const CastMedia &m, std::string &path, std::string &err);
// Play key (a toggle) decision for pause/resume: 1 = send, 0 = already there or in flux (do
// not send), -1 = nothing is playing (Idle/Error).
int rokuPlayKeyAction(bool want_playing, CastState cur);
// Channel id of the <plugin> element in /query/media-player; "" when absent.
std::string rokuPluginId(const std::string &xml);
