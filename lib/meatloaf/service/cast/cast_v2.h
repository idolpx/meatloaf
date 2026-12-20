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

// CastV2 CastMessage framing (pure).
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

struct CastV2Message
{
    std::string source, dest, ns, payload;
};

// Returns 4-byte big-endian length prefix + protobuf body.
std::string castV2Encode(const CastV2Message &m);
// body excludes the length prefix. False on truncation/malformed input.
bool castV2Decode(const uint8_t *body, size_t len, CastV2Message &out);

// Take one length-prefixed frame off the front of `buf` (bytes as read from
// the socket). 1 = a frame was decoded into `out` and removed from `buf`;
// 0 = more bytes needed; -1 = the stream is unusable (length over max_len, or
// a body that does not decode) and the connection must be dropped.
int castV2TakeFrame(std::string &buf, CastV2Message &out, size_t max_len = 65536);
