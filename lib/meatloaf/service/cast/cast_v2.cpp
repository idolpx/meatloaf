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

// MEATLOAF-GATE
#if !defined(DISABLE_CAST) && !defined(MIN_CONFIG)

#include "cast_v2.h"

static void putVarint(std::string &o, uint64_t v)
{
    while (v >= 0x80)
    {
        o.push_back(char((v & 0x7F) | 0x80));
        v >>= 7;
    }
    o.push_back(char(v));
}

static void putString(std::string &o, uint8_t field, const std::string &s)
{
    o.push_back(char((field << 3) | 2));
    putVarint(o, s.size());
    o += s;
}

std::string castV2Encode(const CastV2Message &m)
{
    std::string b;
    b.push_back(char(1 << 3)); // field 1 protocol_version, varint
    b.push_back(0);            // CASTV2_1_0
    putString(b, 2, m.source);
    putString(b, 3, m.dest);
    putString(b, 4, m.ns);
    b.push_back(char(5 << 3)); // field 5 payload_type, varint
    b.push_back(0);            // STRING
    putString(b, 6, m.payload);
    uint32_t n = (uint32_t)b.size();
    std::string o;
    o.push_back(char(n >> 24));
    o.push_back(char(n >> 16));
    o.push_back(char(n >> 8));
    o.push_back(char(n));
    return o + b;
}

static bool getVarint(const uint8_t *p, size_t len, size_t &i, uint64_t &v)
{
    v = 0;
    for (int shift = 0; shift < 64; shift += 7)
    {
        if (i >= len) return false;
        uint8_t c = p[i++];
        v |= uint64_t(c & 0x7F) << shift;
        if (!(c & 0x80)) return true;
    }
    return false;
}

bool castV2Decode(const uint8_t *body, size_t len, CastV2Message &out)
{
    CastV2Message m;
    size_t i = 0;
    while (i < len)
    {
        uint64_t key;
        if (!getVarint(body, len, i, key)) return false;
        uint32_t field = (uint32_t)(key >> 3), wire = (uint32_t)(key & 7);
        if (wire == 0)
        {
            uint64_t v;
            if (!getVarint(body, len, i, v)) return false;
        }
        else if (wire == 2)
        {
            uint64_t n;
            if (!getVarint(body, len, i, n)) return false;
            if (n > len - i) return false;
            std::string s((const char *)body + i, (size_t)n);
            i += (size_t)n;
            if (field == 2) m.source = s;
            else if (field == 3) m.dest = s;
            else if (field == 4) m.ns = s;
            else if (field == 6) m.payload = s;
        }
        else if (wire == 1)
        {
            if (len - i < 8) return false;
            i += 8;
        }
        else if (wire == 5)
        {
            if (len - i < 4) return false;
            i += 4;
        }
        else
            return false;
    }
    out = m;
    return true;
}

int castV2TakeFrame(std::string &buf, CastV2Message &out, size_t max_len)
{
    if (buf.size() < 4) return 0;
    const uint8_t *p = (const uint8_t *)buf.data();
    uint32_t n = (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
    if (n > max_len) return -1;
    if (buf.size() - 4 < n) return 0;
    CastV2Message m;
    if (!castV2Decode(p + 4, n, m)) return -1;
    buf.erase(0, 4 + (size_t)n);
    out = m;
    return 1;
}

#endif // DISABLE_CAST
