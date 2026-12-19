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

#include "dav_util.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace WebDav
{
    const char *const PRIVATE_KEY_FILES[3] = {"/.sys/airplay.json", "/.sys/airplay.json.tmp", "/.sys/adbkey"};

    // The path MFile and the filesystem end up with, always absolute.
    static std::string resolvedPath(const std::string &path)
    {
        std::vector<std::string> segs;
        std::string seg;
        size_t end = std::min(path.find_first_of("?#"), path.size());
        for (size_t i = 0; i <= end; i++)
        {
            char c = i < end ? path[i] : '/';
            if (c != '/' && c != '\\')
            {
                if (c != ':' || !seg.empty())   // CBM "dir/:file"
                    seg += c;
                continue;
            }
            if (seg == "..")
            {
                if (!segs.empty())
                    segs.pop_back();
            }
            else if (!seg.empty() && seg != ".")
                segs.push_back(seg);
            seg.clear();
        }
        std::string out;
        for (const auto &s : segs)
            out += "/" + s;
        return out.empty() ? "/" : out;
    }

    bool isPrivateKeyPath(const std::string &path)
    {
        std::string p = resolvedPath(path);
        for (const char *key : PRIVATE_KEY_FILES)
            if (p == key || p.compare(0, strlen(key) + 1, std::string(key) + "/") == 0)
                return true;
        return p.compare(0, 6, "/.sys/") == 0 && p.find('/', 6) == std::string::npos &&
               p.find('*', 6) != std::string::npos;
    }

    bool isPrivateKeyFolder(const std::string &path)
    {
        std::string p = resolvedPath(path);
        return p == "/" || p == "/.sys";
    }

    // Parse a run of decimal digits at s. Returns false when there are none or
    // the value overflows. strtoull would accept a sign and leading space.
    static bool parseDigits(const char *s, size_t len, uint64_t &out)
    {
        if (len == 0)
            return false;
        uint64_t v = 0;
        for (size_t i = 0; i < len; ++i)
        {
            if (s[i] < '0' || s[i] > '9')
                return false;
            uint64_t d = (uint64_t)(s[i] - '0');
            if (v > (UINT64_MAX - d) / 10)
                return false;
            v = v * 10 + d;
        }
        out = v;
        return true;
    }

    RangeResult parseRange(const std::string &header, uint64_t size, ByteRange &out)
    {
        const std::string prefix = "bytes=";
        if (header.compare(0, prefix.size(), prefix) != 0)
            return RangeResult::None;
        std::string spec = header.substr(prefix.size());
        if (spec.find(',') != std::string::npos)
            return RangeResult::Whole;

        size_t dash = spec.find('-');
        if (dash == std::string::npos)
            return RangeResult::None;
        const char *a = spec.c_str();
        size_t alen = dash, blen = spec.size() - dash - 1;
        uint64_t first = 0, last = 0;

        if (alen == 0)
        {
            // suffix range: the last N bytes
            uint64_t n;
            if (!parseDigits(a + dash + 1, blen, n))
                return RangeResult::None;
            if (n == 0 || size == 0)
                return RangeResult::Unsatisfiable;
            out.first = n >= size ? 0 : size - n;
            out.last = size - 1;
            return RangeResult::Satisfiable;
        }

        if (!parseDigits(a, alen, first))
            return RangeResult::None;
        if (blen == 0)
            last = UINT64_MAX;
        else if (!parseDigits(a + dash + 1, blen, last))
            return RangeResult::None;
        if (last < first)
            return RangeResult::None;
        if (first >= size)
            return RangeResult::Unsatisfiable;
        out.first = first;
        out.last = last >= size ? size - 1 : last;
        return RangeResult::Satisfiable;
    }

    std::string formatIso8601(time_t t)
    {
        struct tm tm;
        gmtime_r(&t, &tm);
        char buf[32];
        strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tm);
        return buf;
    }

    bool isDavClient(const std::string &userAgent, const std::string &translate)
    {
        if (translate == "f" || translate == "F")
            return true;
        static const char *agents[] = { "WebDAVFS", "Microsoft-WebDAV-MiniRedir", "litmus" };
        for (const char *a : agents)
            if (userAgent.find(a) != std::string::npos)
                return true;
        return false;
    }

    uint32_t parseLockTimeout(const std::string &h)
    {
        const uint32_t def = 600, max = 3600;
        if (h.empty())
            return def;
        // Use the first listed value (RFC 4918 10.7).
        std::string first = h.substr(0, h.find(','));
        while (!first.empty() && isspace((unsigned char)first.front()))
            first.erase(0, 1);
        while (!first.empty() && isspace((unsigned char)first.back()))
            first.pop_back();
        if (first == "Infinite")
            return max;
        const std::string p = "Second-";
        if (first.compare(0, p.size(), p) != 0)
            return def;
        uint64_t v;
        if (!parseDigits(first.c_str() + p.size(), first.size() - p.size(), v))
            return def;
        if (v < 1)
            return 1;
        return v > max ? max : (uint32_t)v;
    }

    std::string extractLockToken(const std::string &h)
    {
        const std::string tag = "<opaquelocktoken:";
        size_t s = h.find(tag);
        if (s == std::string::npos)
            return "";
        size_t e = h.find('>', s);
        if (e == std::string::npos)
            return "";
        return h.substr(s + 1, e - s - 1);
    }

    static std::string unquote(std::string s)
    {
        if (s.size() >= 2 && s.front() == '"' && s.back() == '"')
            s = s.substr(1, s.size() - 2);
        if (s.compare(0, 2, "W/") == 0)
            s = unquote(s.substr(2));
        return s;
    }

    bool evalIfHeader(const std::string &h,
                      const std::function<bool(const std::string &)> &tokenHeld,
                      const std::string &etag)
    {
        size_t i = 0;
        bool sawList = false;
        while (i < h.size())
        {
            char c = h[i];
            if (c == '<')
            {
                // Resource tag before a list: skip it.
                size_t e = h.find('>', i);
                if (e == std::string::npos)
                    return false;
                i = e + 1;
                continue;
            }
            if (c != '(')
            {
                ++i;
                continue;
            }
            size_t close = h.find(')', i);
            if (close == std::string::npos)
                return false;
            std::string list = h.substr(i + 1, close - i - 1);
            i = close + 1;
            sawList = true;

            bool listOk = true;
            bool negate = false;
            size_t j = 0;
            while (j < list.size())
            {
                if (list.compare(j, 3, "Not") == 0)
                {
                    negate = true;
                    j += 3;
                    continue;
                }
                char d = list[j];
                bool cond;
                if (d == '<' || d == '[')
                {
                    size_t e = list.find(d == '<' ? '>' : ']', j);
                    if (e == std::string::npos)
                        return false;
                    std::string v = list.substr(j + 1, e - j - 1);
                    j = e + 1;
                    if (d == '<')
                        cond = v != "DAV:no-lock" && tokenHeld(v);
                    else
                        cond = unquote(v) == unquote(etag);
                    if (negate)
                        cond = !cond;
                    negate = false;
                    if (!cond)
                        listOk = false;
                    continue;
                }
                ++j;
            }
            if (listOk)
                return true;
        }
        return !sawList;
    }

    bool xmlWellFormed(const std::string &x)
    {
        size_t i = 0;
        while (i < x.size() && isspace((unsigned char)x[i]))
            ++i;
        if (i == x.size())
            return true;          // no body
        if (x[i] != '<')
            return false;
        std::vector<std::string> stack;        // open element names
        std::vector<std::string> declared;     // prefixes bound so far (flat: bodies are tiny)
        auto prefixOk = [&](const std::string &name) {
            size_t c = name.find(':');
            if (c == std::string::npos)
                return true;
            std::string p = name.substr(0, c);
            for (const auto &d : declared)
                if (d == p)
                    return true;
            return false;
        };
        while ((i = x.find('<', i)) != std::string::npos)
        {
            size_t end = x.find('>', i);
            if (end == std::string::npos)
                return false;
            std::string tag = x.substr(i + 1, end - i - 1);
            i = end + 1;
            if (tag.empty())
                return false;
            if (tag[0] == '?' || tag[0] == '!')
                continue;
            if (tag[0] == '/')
            {
                std::string name = tag.substr(1);
                while (!name.empty() && isspace((unsigned char)name.back()))
                    name.pop_back();
                if (stack.empty() || stack.back() != name)
                    return false;
                stack.pop_back();
                continue;
            }
            bool selfClosing = tag.back() == '/';
            if (selfClosing)
                tag.pop_back();
            std::string name = tag.substr(0, tag.find_first_of(" \t\r\n"));
            // collect xmlns:p="..." declarations on this element first
            size_t a = 0;
            while ((a = tag.find("xmlns:", a)) != std::string::npos)
            {
                size_t eq = tag.find('=', a);
                if (eq == std::string::npos || eq + 2 > tag.size())
                    return false;
                std::string p = tag.substr(a + 6, eq - a - 6);
                char q = tag[eq + 1];
                size_t close = tag.find(q, eq + 2);
                if ((q != '"' && q != '\'') || close == std::string::npos)
                    return false;
                if (close == eq + 2)
                    return false;   // xmlns:p="" is not allowed
                declared.push_back(p);
                a = close + 1;
            }
            if (name.empty() || !prefixOk(name))
                return false;
            if (!selfClosing)
                stack.push_back(name);
        }
        return stack.empty();
    }

    LockTable::LockTable(size_t capacity, std::function<uint32_t()> rng)
        : capacity(capacity), rng(std::move(rng)) {}

    void LockTable::reap(time_t now) const
    {
        for (size_t i = 0; i < locks.size();)
        {
            if (locks[i].expires <= now)
                locks.erase(locks.begin() + i);
            else
                ++i;
        }
    }

    // A lock covers its own path, and every path below it when deep.
    bool LockTable::covers(const Lock &l, const std::string &path) const
    {
        if (l.path == path)
            return true;
        if (!l.deep)
            return false;
        std::string base = l.path;
        if (base.empty() || base.back() != '/')
            base += '/';
        return path.compare(0, base.size(), base) == 0;
    }

    std::string LockTable::newToken()
    {
        uint32_t w[4];
        for (auto &x : w)
            x = rng();
        w[1] = (w[1] & 0xFFFF0FFFu) | 0x00004000u;   // version 4
        w[2] = (w[2] & 0x3FFFFFFFu) | 0x80000000u;   // RFC 4122 variant
        char buf[64];
        snprintf(buf, sizeof(buf), "opaquelocktoken:%08x-%04x-%04x-%04x-%04x%08x",
                 (unsigned)w[0], (unsigned)(w[1] >> 16), (unsigned)(w[1] & 0xFFFF),
                 (unsigned)(w[2] >> 16), (unsigned)(w[2] & 0xFFFF), (unsigned)w[3]);
        return buf;
    }

    LockTable::Status LockTable::acquire(const std::string &path, bool deep, const std::string &owner,
                                         uint32_t timeoutSec, time_t now, std::string &tokenOut, bool shared)
    {
        reap(now);
        for (const Lock &l : locks)
        {
            // Overlap: an existing lock covering this path, or (for a deep
            // request) an existing lock somewhere below it. Two shared locks
            // may overlap; anything involving an exclusive one may not.
            Lock probe{path, "", "", deep, 0, shared};
            if ((covers(l, path) || covers(probe, l.path)) && !(shared && l.shared))
                return Status::Conflict;
        }
        if (locks.size() >= capacity)
            return Status::Full;
        tokenOut = newToken();
        locks.push_back(Lock{path, tokenOut, owner, deep, now + (time_t)timeoutSec, shared});
        return Status::Ok;
    }

    const Lock *LockTable::findToken(const std::string &token, time_t now) const
    {
        reap(now);
        for (const Lock &l : locks)
            if (l.token == token)
                return &l;
        return nullptr;
    }

    bool LockTable::tokenCovers(const std::string &token, const std::string &path, time_t now) const
    {
        const Lock *l = findToken(token, now);
        return l && covers(*l, path);
    }

    LockTable::Status LockTable::refresh(const std::string &token, uint32_t timeoutSec, time_t now)
    {
        reap(now);
        for (Lock &l : locks)
            if (l.token == token)
            {
                l.expires = now + (time_t)timeoutSec;
                return Status::Ok;
            }
        return Status::NotFound;
    }

    LockTable::Status LockTable::release(const std::string &path, const std::string &token, time_t now)
    {
        reap(now);
        for (size_t i = 0; i < locks.size(); ++i)
            if (locks[i].token == token && covers(locks[i], path))
            {
                locks.erase(locks.begin() + i);
                return Status::Ok;
            }
        return Status::NotFound;
    }

    void LockTable::releaseUnder(const std::string &path, time_t now)
    {
        reap(now);
        Lock probe;
        probe.path = path;
        probe.deep = true;
        for (size_t i = locks.size(); i-- > 0;)
            if (covers(probe, locks[i].path))
                locks.erase(locks.begin() + i);
    }

    bool LockTable::blocks(const std::string &path, const std::string &ifHeader, time_t now) const
    {
        // Blocked when the path is covered by locks and the request presents
        // none of their tokens. Holding one is enough: several covering locks
        // can only all be shared ones, and a shared holder may write.
        reap(now);
        // Tokens are the <...> items of the header, compared exactly: a
        // substring test let a corrupted token that contains the real one
        // through.
        std::vector<std::string> presented;
        for (size_t p = 0; (p = ifHeader.find('<', p)) != std::string::npos;)
        {
            size_t e = ifHeader.find('>', p);
            if (e == std::string::npos)
                break;
            presented.push_back(ifHeader.substr(p + 1, e - p - 1));
            p = e + 1;
        }
        bool covered = false;
        for (const Lock &l : locks)
            if (covers(l, path))
            {
                for (const auto &t : presented)
                    if (t == l.token)
                        return false;
                covered = true;
            }
        return covered;
    }

    const Lock *LockTable::find(const std::string &path, time_t now) const
    {
        reap(now);
        for (const Lock &l : locks)
            if (l.path == path)
                return &l;
        return nullptr;
    }

} // namespace WebDav
