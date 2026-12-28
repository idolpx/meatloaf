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

#if !defined(DISABLE_CAST) && !defined(DISABLE_AIRPLAY2) && !defined(MIN_CONFIG) // MEATLOAF-GATE
#include "cast_bplist.h"

#include <cstring>

const BValue *BValue::get(const char *key) const
{
    if (type != Dict) return nullptr;
    for (const auto &kv : dict)
        if (kv.first == key) return &kv.second;
    return nullptr;
}

BValue BValue::str(const std::string &v) { BValue x; x.type = String; x.s = v; return x; }
BValue BValue::integer(int64_t v) { BValue x; x.type = Int; x.i = v; return x; }
BValue BValue::real(double v) { BValue x; x.type = Real; x.r = v; return x; }
BValue BValue::boolean(bool v) { BValue x; x.type = Bool; x.b = v; return x; }
BValue BValue::data(const std::string &v) { BValue x; x.type = Data; x.s = v; return x; }
BValue BValue::array() { BValue x; x.type = Array; return x; }
BValue BValue::dictionary() { BValue x; x.type = Dict; return x; }

// ---------------------------------------------------------------- encoder
namespace {
struct EObj { std::string head; std::vector<int> refs; std::string tail; };

void putBE(std::string &o, uint64_t v, int n)
{
    for (int k = n - 1; k >= 0; k--) o += (char)((v >> (8 * k)) & 0xFF);
}

std::string lenHead(uint8_t marker, size_t n)
{
    std::string h;
    if (n < 15) { h += (char)(marker | n); return h; }
    h += (char)(marker | 0x0F);
    if (n < 0x100) { h += (char)0x10; putBE(h, n, 1); }
    else if (n < 0x10000) { h += (char)0x11; putBE(h, n, 2); }
    else { h += (char)0x12; putBE(h, n, 4); }
    return h;
}

// UTF-8 -> UTF-16 units; false when the text is all ASCII (caller keeps 0x5n).
bool toUtf16(const std::string &s, std::vector<uint16_t> &out)
{
    bool ascii = true;
    for (unsigned char c : s) if (c >= 0x80) { ascii = false; break; }
    if (ascii) return false;
    size_t i = 0;
    while (i < s.size()) {
        unsigned char c = s[i];
        uint32_t cp = 0xFFFD; size_t len = 1;
        if (c < 0x80) cp = c;
        else if (c >= 0xC2 && c < 0xE0 && i + 1 < s.size() && (s[i + 1] & 0xC0) == 0x80) {
            cp = ((c & 0x1F) << 6) | (s[i + 1] & 0x3F); len = 2;
        } else if (c >= 0xE0 && c < 0xF0 && i + 2 < s.size() && (s[i + 1] & 0xC0) == 0x80 && (s[i + 2] & 0xC0) == 0x80) {
            cp = ((c & 0x0F) << 12) | ((s[i + 1] & 0x3F) << 6) | (s[i + 2] & 0x3F); len = 3;
            if (cp < 0x800 || (cp >= 0xD800 && cp < 0xE000)) { cp = 0xFFFD; len = 1; }
        } else if (c >= 0xF0 && c < 0xF5 && i + 3 < s.size() && (s[i + 1] & 0xC0) == 0x80 && (s[i + 2] & 0xC0) == 0x80 && (s[i + 3] & 0xC0) == 0x80) {
            cp = ((c & 0x07) << 18) | ((s[i + 1] & 0x3F) << 12) | ((s[i + 2] & 0x3F) << 6) | (s[i + 3] & 0x3F); len = 4;
            if (cp < 0x10000 || cp > 0x10FFFF) { cp = 0xFFFD; len = 1; }
        }
        i += len;
        if (cp >= 0x10000) {
            cp -= 0x10000;
            out.push_back((uint16_t)(0xD800 | (cp >> 10)));
            out.push_back((uint16_t)(0xDC00 | (cp & 0x3FF)));
        } else out.push_back((uint16_t)cp);
    }
    return true;
}

int encodeObj(const BValue &v, std::vector<EObj> &objs)
{
    int idx = (int)objs.size();
    objs.emplace_back();
    EObj o;
    switch (v.type) {
    case BValue::Null: o.head += (char)0x00; break;
    case BValue::Bool: o.head += (char)(v.b ? 0x09 : 0x08); break;
    case BValue::Int: {
        int64_t x = v.i;
        if (x >= 0 && x < 0x100) { o.head += (char)0x10; putBE(o.head, (uint64_t)x, 1); }
        else if (x >= 0 && x < 0x10000) { o.head += (char)0x11; putBE(o.head, (uint64_t)x, 2); }
        else if (x >= 0 && x < 0x100000000LL) { o.head += (char)0x12; putBE(o.head, (uint64_t)x, 4); }
        else { o.head += (char)0x13; putBE(o.head, (uint64_t)x, 8); }
        break;
    }
    case BValue::Real:
    case BValue::Date: {
        uint64_t bits; memcpy(&bits, &v.r, 8);
        o.head += (char)(v.type == BValue::Date ? 0x33 : 0x23); putBE(o.head, bits, 8);
        break;
    }
    case BValue::String: {
        std::vector<uint16_t> u;
        if (toUtf16(v.s, u)) {
            o.head = lenHead(0x60, u.size());
            for (uint16_t c : u) putBE(o.tail, c, 2);
        } else {
            o.head = lenHead(0x50, v.s.size());
            o.tail = v.s;
        }
        break;
    }
    case BValue::Data: o.head = lenHead(0x40, v.s.size()); o.tail = v.s; break;
    case BValue::Array:
        o.head = lenHead(0xA0, v.arr.size());
        for (const auto &c : v.arr) o.refs.push_back(encodeObj(c, objs));
        break;
    case BValue::Dict: {
        o.head = lenHead(0xD0, v.dict.size());
        for (const auto &kv : v.dict) o.refs.push_back(encodeObj(BValue::str(kv.first), objs));
        for (const auto &kv : v.dict) o.refs.push_back(encodeObj(kv.second, objs));
        break;
    }
    }
    objs[idx] = o;
    return idx;
}
} // namespace

std::string bplistEncode(const BValue &v)
{
    std::vector<EObj> objs;
    encodeObj(v, objs);
    size_t n = objs.size();
    int refSize = n <= 0xFF ? 1 : n <= 0xFFFF ? 2 : 4;

    std::string out = "bplist00";
    std::vector<uint64_t> offs;
    for (const auto &o : objs) {
        offs.push_back(out.size());
        out += o.head;
        for (int r : o.refs) putBE(out, (uint64_t)r, refSize);
        out += o.tail;
    }
    uint64_t tableOff = out.size();
    int offSize = tableOff <= 0xFF ? 1 : tableOff <= 0xFFFF ? 2 : 4;
    for (uint64_t f : offs) putBE(out, f, offSize);
    out.append(6, '\0');
    out += (char)offSize;
    out += (char)refSize;
    putBE(out, n, 8);
    putBE(out, 0, 8); // top object is index 0
    putBE(out, tableOff, 8);
    return out;
}

// ---------------------------------------------------------------- decoder
namespace {
const int MAX_DEPTH = 16;
const uint64_t MAX_OBJECTS = 65536;
const int MAX_NODES = 20000;
const uint64_t MAX_DICT = 1024;    // keys per dict: each is compared with those before it
const uint64_t MAX_PAYLOAD = 1u << 20; // total string/data bytes copied per decode

struct Dec {
    const uint8_t *p; size_t size;
    int offSize, refSize; uint64_t numObjs, tableOff;
    int nodes = 0;
    uint64_t payload = 0;

    bool be(size_t pos, int n, uint64_t &v) const
    {
        if (pos > size || (size_t)n > size - pos) return false;
        v = 0;
        for (int k = 0; k < n; k++) v = (v << 8) | p[pos + k];
        return true;
    }
    bool offsetOf(uint64_t ref, size_t &off) const
    {
        if (ref >= numObjs) return false;
        uint64_t v;
        if (!be((size_t)(tableOff + ref * offSize), offSize, v)) return false;
        if (v < 8 || v >= tableOff) return false;
        off = (size_t)v;
        return true;
    }
    // count/length nibble, with extension int; advances pos
    bool count(uint8_t nib, size_t &pos, uint64_t &n) const
    {
        if (nib != 0x0F) { n = nib; return true; }
        uint64_t m;
        if (!be(pos, 1, m)) return false;
        if ((m & 0xF0) != 0x10) return false;
        int w = 1 << (m & 0x0F);
        if (w > 8) return false;
        pos++;
        if (!be(pos, w, n)) return false;
        pos += w;
        return n < 0x80000000ULL;
    }
    bool parse(uint64_t ref, int depth, BValue &out)
    {
        if (depth > MAX_DEPTH || ++nodes > MAX_NODES) return false;
        size_t pos;
        if (!offsetOf(ref, pos)) return false;
        uint64_t m;
        if (!be(pos, 1, m)) return false;
        pos++;
        uint8_t hi = m >> 4, lo = m & 0x0F;
        switch (hi) {
        case 0x0:
            if (lo == 0) { out = BValue(); return true; }
            if (lo == 8 || lo == 9) { out = BValue::boolean(lo == 9); return true; }
            return false;
        case 0x1: {
            if (lo > 3) return false;
            int w = 1 << lo; uint64_t v;
            if (!be(pos, w, v)) return false;
            int64_t s = (int64_t)v;
            if (w == 8) s = (int64_t)v; // stored two's complement
            out = BValue::integer(s);
            return true;
        }
        case 0x2: {
            if (lo != 2 && lo != 3) return false;
            int w = 1 << lo; uint64_t v;
            if (!be(pos, w, v)) return false;
            if (w == 4) { uint32_t b = (uint32_t)v; float f; memcpy(&f, &b, 4); out = BValue::real(f); }
            else { double d; memcpy(&d, &v, 8); out = BValue::real(d); }
            return true;
        }
        case 0x3: {
            uint64_t v;
            if (lo != 3 || !be(pos, 8, v)) return false;
            double d; memcpy(&d, &v, 8); out = BValue::real(d); out.type = BValue::Date;
            return true;
        }
        case 0x4: case 0x5: {
            uint64_t n;
            if (!count(lo, pos, n)) return false;
            if (pos > size || n > size - pos) return false;
            if ((payload += n) > MAX_PAYLOAD) return false;
            std::string s((const char *)p + pos, (size_t)n);
            if (hi == 0x4) out = BValue::data(s);
            else {
                std::string t;
                for (char ch : s) {
                    if ((unsigned char)ch < 0x80) t += ch;
                    else if ((payload += 2) > MAX_PAYLOAD) return false;
                    else t += "\xEF\xBF\xBD";
                }
                out = BValue::str(t);
            }
            return true;
        }
        case 0x6: {
            uint64_t n;
            if (!count(lo, pos, n)) return false;
            if (pos > size || n > (size - pos) / 2) return false;
            if ((payload += n * 3) > MAX_PAYLOAD) return false;
            std::string s;
            for (uint64_t k = 0; k < n; k++) {
                uint32_t c = (p[pos + 2 * k] << 8) | p[pos + 2 * k + 1];
                if (c >= 0xD800 && c < 0xDC00 && k + 1 < n) {
                    uint32_t d = (p[pos + 2 * k + 2] << 8) | p[pos + 2 * k + 3];
                    if (d >= 0xDC00 && d < 0xE000) { c = 0x10000 + ((c - 0xD800) << 10) + (d - 0xDC00); k++; }
                }
                if (c >= 0xD800 && c < 0xE000) c = 0xFFFD;
                if (c < 0x80) s += (char)c;
                else if (c < 0x800) { s += (char)(0xC0 | (c >> 6)); s += (char)(0x80 | (c & 0x3F)); }
                else if (c < 0x10000) { s += (char)(0xE0 | (c >> 12)); s += (char)(0x80 | ((c >> 6) & 0x3F)); s += (char)(0x80 | (c & 0x3F)); }
                else { s += (char)(0xF0 | (c >> 18)); s += (char)(0x80 | ((c >> 12) & 0x3F)); s += (char)(0x80 | ((c >> 6) & 0x3F)); s += (char)(0x80 | (c & 0x3F)); }
            }
            out = BValue::str(s);
            return true;
        }
        case 0xA: case 0xC: { // array, set (as array)
            uint64_t n;
            if (!count(lo, pos, n)) return false;
            if (n > numObjs || pos > size || n * refSize > size - pos) return false;
            out = BValue::array();
            for (uint64_t k = 0; k < n; k++) {
                uint64_t r; BValue c;
                if (!be(pos + k * refSize, refSize, r) || !parse(r, depth + 1, c)) return false;
                out.arr.push_back(std::move(c));
            }
            return true;
        }
        case 0xD: {
            uint64_t n;
            if (!count(lo, pos, n)) return false;
            if (n > MAX_DICT || n > numObjs || pos > size || 2 * n * refSize > size - pos) return false;
            out = BValue::dictionary();
            for (uint64_t k = 0; k < n; k++) {
                uint64_t kr, vr; BValue kv, vv;
                if (!be(pos + k * refSize, refSize, kr) || !be(pos + (n + k) * refSize, refSize, vr)) return false;
                if (!parse(kr, depth + 1, kv) || kv.type != BValue::String) return false;
                if (!parse(vr, depth + 1, vv)) return false;
                size_t at = 0;
                while (at < out.dict.size() && out.dict[at].first != kv.s) at++;
                if (at < out.dict.size()) out.dict[at].second = std::move(vv);
                else out.dict.emplace_back(kv.s, std::move(vv));
            }
            return true;
        }
        default: return false;
        }
    }
};
} // namespace

bool bplistDecode(const std::string &in, BValue &out)
{
    if (in.size() < 8 + 1 + 32 || memcmp(in.data(), "bplist00", 8) != 0) return false;
    Dec d;
    d.p = (const uint8_t *)in.data(); d.size = in.size();
    size_t t = in.size() - 32;
    d.offSize = d.p[t + 6]; d.refSize = d.p[t + 7];
    if (d.offSize < 1 || d.offSize > 8 || d.refSize < 1 || d.refSize > 8) return false;
    uint64_t top;
    if (!d.be(t + 8, 8, d.numObjs) || !d.be(t + 16, 8, top) || !d.be(t + 24, 8, d.tableOff)) return false;
    if (d.numObjs == 0 || d.numObjs > MAX_OBJECTS || top >= d.numObjs) return false;
    if (d.tableOff < 8 || d.tableOff > t || d.numObjs * d.offSize > t - d.tableOff) return false;
    BValue v;
    if (!d.parse(top, 0, v)) return false;
    out = std::move(v);
    return true;
}
#endif // MEATLOAF-GATE
