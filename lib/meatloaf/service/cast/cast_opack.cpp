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

// Derived from pyatv (MIT), pyatv/support/opack.py.
#if !defined(DISABLE_CAST) && !defined(DISABLE_AIRPLAY2) && !defined(MIN_CONFIG) // MEATLOAF-GATE
#include "cast_opack.h"
#include <cstring>

static void putLE(std::string &o, uint64_t v, int n)
{
    for (int i = 0; i < n; i++) o += (char)(uint8_t)(v >> (8 * i));
}

static void encode(const BValue &v, std::string &o)
{
    switch (v.type) {
    case BValue::Bool: o += (char)(v.b ? 0x01 : 0x02); break;
    case BValue::Int:
        if (v.i >= 0 && v.i < 0x28) o += (char)(v.i + 8);
        else if (v.i >= 0 && v.i <= 0xFF) { o += (char)0x30; putLE(o, (uint64_t)v.i, 1); }
        else if (v.i >= 0 && v.i <= 0xFFFF) { o += (char)0x31; putLE(o, (uint64_t)v.i, 2); }
        else if (v.i >= 0 && v.i <= 0xFFFFFFFFLL) { o += (char)0x32; putLE(o, (uint64_t)v.i, 4); }
        else { o += (char)0x33; putLE(o, (uint64_t)v.i, 8); }
        break;
    case BValue::Real: {
        uint64_t bits;
        memcpy(&bits, &v.r, 8);
        o += (char)0x36; putLE(o, bits, 8);
        break;
    }
    case BValue::String:
    case BValue::Data: {
        bool str = v.type == BValue::String;
        size_t n = v.s.size();
        if (n <= 0x20) o += (char)((str ? 0x40 : 0x70) + n);
        else if (str) {
            int w = n <= 0xFF ? 1 : n <= 0xFFFF ? 2 : n <= 0xFFFFFF ? 3 : 4;
            o += (char)(0x60 + w); putLE(o, n, w);
        } else {
            int w = n <= 0xFF ? 1 : n <= 0xFFFF ? 2 : 4;
            o += (char)(0x90 + (w == 1 ? 1 : w == 2 ? 2 : 3)); putLE(o, n, w);
        }
        o += v.s;
        break;
    }
    case BValue::Array:
        o += (char)(0xD0 + (v.arr.size() < 0xF ? v.arr.size() : 0xF));
        for (const auto &e : v.arr) encode(e, o);
        if (v.arr.size() >= 0xF) o += (char)0x03;
        break;
    case BValue::Dict:
        o += (char)(0xE0 + (v.dict.size() < 0xF ? v.dict.size() : 0xF));
        for (const auto &kv : v.dict) { encode(BValue::str(kv.first), o); encode(kv.second, o); }
        if (v.dict.size() >= 0xF) o += (char)0x03;
        break;
    default: o += (char)0x04; break;
    }
}

std::string opackEncode(const BValue &v)
{
    std::string o;
    encode(v, o);
    return o;
}

namespace {
const int OP_MAX_DEPTH = 16;
const int OP_MAX_VALUES = 4096;
const size_t OP_MAX_BYTES = 512 * 1024;

struct OpRef { int kind; BValue v; };

struct OpDec {
    const uint8_t *p;
    size_t n;
    size_t pos = 0;
    int values = 0;
    size_t bytes = 0;
    std::vector<OpRef> refs;

    size_t remaining() const { return n - pos; }

    bool le(size_t w, uint64_t &v)
    {
        if (remaining() < w) return false;
        v = 0;
        for (size_t i = 0; i < w; i++) v |= (uint64_t)p[pos + i] << (8 * i);
        pos += w;
        return true;
    }
    bool take(uint64_t len, std::string &s)
    {
        if (len > remaining()) return false;
        bytes += (size_t)len;
        if (bytes > OP_MAX_BYTES) return false;
        s.assign((const char *)p + pos, (size_t)len);
        pos += (size_t)len;
        return true;
    }
    static bool same(const BValue &a, const BValue &b)
    {
        if (a.type != b.type) return false;
        switch (a.type) {
        case BValue::Int: return a.i == b.i;
        case BValue::Real: return memcmp(&a.r, &b.r, sizeof a.r) == 0;
        default: return a.s == b.s;
        }
    }
    void remember(int kind, const BValue &v)
    {
        for (const auto &e : refs)
            if (e.kind == kind && same(e.v, v)) return;
        refs.push_back({kind, v});
    }
    // Everything but containers, kept out of value() so the recursion frame stays small.
    __attribute__((noinline)) bool scalar(uint8_t t, BValue &out)
    {
        uint64_t x;
        std::string s;
        if (t == 0x01 || t == 0x02) { out = BValue::boolean(t == 1); return true; }
        if (t == 0x04) { out = BValue(); return true; }
        if (t >= 0x08 && t <= 0x2F) { out = BValue::integer(t - 8); return true; }
        if (t == 0x05) {
            if (!take(16, s)) return false;
            out = BValue::data(s); remember(1, out); return true;
        }
        if (t == 0x06) {
            if (!le(8, x)) return false;
            out = BValue::integer((int64_t)x); remember(0, out); return true;
        }
        if (t >= 0x30 && t <= 0x33) {
            if (!le((size_t)1 << (t & 3), x)) return false;
            out = BValue::integer((int64_t)x); remember(0, out); return true;
        }
        if (t == 0x35) {
            if (!le(4, x)) return false;
            uint32_t b = (uint32_t)x; float f;
            memcpy(&f, &b, 4);
            out = BValue::real(f); remember(2, out); return true;
        }
        if (t == 0x36) {
            if (!le(8, x)) return false;
            double d;
            memcpy(&d, &x, 8);
            out = BValue::real(d); remember(2, out); return true;
        }
        if (t >= 0x40 && t <= 0x64) {
            uint64_t len;
            if (t <= 0x60) len = t - 0x40;
            else if (!le(t - 0x60, len)) return false;
            if (!take(len, s)) return false;
            out = BValue::str(s); remember(3, out); return true;
        }
        if ((t >= 0x70 && t <= 0x90) || (t >= 0x91 && t <= 0x94)) {
            uint64_t len;
            if (t <= 0x90) len = t - 0x70;
            else if (!le((size_t)1 << (t - 0x91), len)) return false;
            if (!take(len, s)) return false;
            out = BValue::data(s); remember(4, out); return true;
        }
        if (t >= 0xA0 && t <= 0xC4) {
            uint64_t idx;
            if (t <= 0xC0) idx = t - 0xA0;
            else if (!le(t - 0xC0, idx)) return false;
            if (idx >= refs.size()) return false;
            const BValue &r = refs[(size_t)idx].v;
            bytes += r.s.size();
            if (bytes > OP_MAX_BYTES) return false;
            out = r;
            return true;
        }
        return false;
    }
    bool value(BValue &out, int depth)
    {
        if (++values > OP_MAX_VALUES) return false;
        if (remaining() < 1) return false;
        uint8_t t = p[pos++];
        if ((t & 0xF0) == 0xD0 || (t & 0xF0) == 0xE0) {
            if (++depth > OP_MAX_DEPTH) return false;
            bool dict = (t & 0xF0) == 0xE0;
            unsigned count = t & 0xF;
            bool endless = count == 0xF;
            out = dict ? BValue::dictionary() : BValue::array();
            for (unsigned i = 0; endless || i < count; i++) {
                if (endless) {
                    if (remaining() < 1) return false;
                    if (p[pos] == 0x03) { pos++; return true; }
                }
                if (dict) {
                    out.dict.emplace_back();
                    BValue &slot = out.dict.back().second;
                    if (!value(slot, depth) || slot.type != BValue::String) return false;
                    out.dict.back().first = std::move(slot.s);
                    slot = BValue();
                    if (!value(slot, depth)) return false;
                } else {
                    out.arr.emplace_back();
                    if (!value(out.arr.back(), depth)) return false;
                }
            }
            return true;
        }
        return scalar(t, out);
    }
};
} // namespace

bool opackDecode(const std::string &in, BValue &out)
{
    OpDec d;
    d.p = (const uint8_t *)in.data();
    d.n = in.size();
    BValue v;
    if (!d.value(v, 0) || d.pos != d.n) return false;
    out = std::move(v);
    return true;
}
#endif // MEATLOAF-GATE
