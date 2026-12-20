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

// Apple binary property list (bplist00) codec for AirPlay 2 messages.
// Decodes bool, int (1/2/4/8 bytes, signed 64), real (4/8 bytes), date,
// ASCII and UTF-16 strings (to UTF-8; a byte over 0x7F in an ASCII string becomes U+FFFD), data,
// arrays, sets (as Array) and dicts with string keys (the last of a repeated key counts). UID and 16-byte ints are rejected.
#if !defined(DISABLE_CAST) && !defined(DISABLE_AIRPLAY2) && !defined(MIN_CONFIG) // MEATLOAF-GATE
#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

struct BValue {
    enum Type { Null, Bool, Int, Real, Date, String, Data, Array, Dict } type = Null;
    bool b = false;
    int64_t i = 0;
    double r = 0; // Real, and Date as seconds since 2001
    std::string s; // String (UTF-8) and Data bytes
    std::vector<BValue> arr;
    std::vector<std::pair<std::string, BValue>> dict;

    // nullptr when absent or not a Dict
    const BValue *get(const char *key) const;

    static BValue str(const std::string &v);
    static BValue integer(int64_t v);
    static BValue real(double v);
    static BValue boolean(bool v);
    static BValue data(const std::string &v);
    static BValue array();
    static BValue dictionary();
};

std::string bplistEncode(const BValue &v);
// False on any malformed input; never reads past `in`. Recursion depth is
// capped at 16 and the node count is bounded.
bool bplistDecode(const std::string &in, BValue &out);
#endif // MEATLOAF-GATE
