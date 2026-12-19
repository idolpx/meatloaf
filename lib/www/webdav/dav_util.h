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

// WebDAV helpers with no ESP-IDF, lwIP or httpd dependency, so they can be
// tested natively (test/native/test_webdav_util). Keep it that way.

#pragma once

#include <cstddef>
#include <cstdint>
#include <ctime>
#include <functional>
#include <string>
#include <vector>

namespace WebDav
{
    struct ByteRange
    {
        uint64_t first;
        uint64_t last;  // inclusive
    };

    // None: no header, or one that is not a valid single bytes range (serve 200).
    // Whole: a multi-range request (serve the whole file, 200).
    enum class RangeResult { None, Satisfiable, Unsatisfiable, Whole };

    RangeResult parseRange(const std::string &header, uint64_t size, ByteRange &out);

    // "2026-11-28T13:33:57Z" (UTC), the form RFC 4918 requires for creationdate.
    std::string formatIso8601(time_t t);

    // A WebDAV client (Finder, Windows mini-redirector, litmus) or a request
    // asking for the untranslated resource (Translate: f).
    bool isDavClient(const std::string &userAgent, const std::string &translate);

    // Seconds from a Timeout header: default 600, Infinite -> 3600, clamped to [1, 3600].
    uint32_t parseLockTimeout(const std::string &timeoutHeader);

    // The "opaquelocktoken:..." inside <...> of an If or Lock-Token header, or "".
    std::string extractLockToken(const std::string &header);

    // Well-formedness check for small request bodies (PROPFIND, PROPPATCH,
    // LOCK): balanced tags, and every element prefix bound by a non-empty
    // xmlns:prefix declaration. An empty body is well-formed (no body).
    bool xmlWellFormed(const std::string &body);

    // RFC 4918 10.4 If header: true when any list holds. A list holds when
    // every condition in it does; "Not" negates one. A state token holds when
    // tokenHeld(token) says so (DAV:no-lock never does); an entity tag holds
    // when it equals etag (quotes ignored). Resource tags are ignored - every
    // list is applied to the request URI. An empty header holds.
    bool evalIfHeader(const std::string &header,
                      const std::function<bool(const std::string &)> &tokenHeld,
                      const std::string &etag);

    // Files on internal flash that hold private keys (the AirPlay 2 controller
    // seed, the adb RSA key). The web server never reads, writes, copies or
    // moves them. config.json and the rest of /.sys stay reachable.
    extern const char *const PRIVATE_KEY_FILES[3];

    // True when path names one of them in any spelling MFile would open: give
    // it the percent-DECODED path. Repeated and back slashes, "." and "..", a
    // trailing slash, a "?query" or "#fragment" and CBM's "/:" are resolved.
    // A path below one counts (a decoder filesystem can open a file as a folder), and
    // a "*" in a name in /.sys counts too, since FlashMFile resolves it to the
    // first match. Case matters, as it does on LittleFS.
    bool isPrivateKeyPath(const std::string &path);

    // True when path is a folder those files live in or below ("/" or "/.sys").
    bool isPrivateKeyFolder(const std::string &path);

    struct Lock
    {
        std::string path, token, owner;
        bool deep;
        time_t expires;
        bool shared;
    };

    class LockTable
    {
    public:
        enum class Status { Ok, Conflict, Full, NotFound };

        LockTable(size_t capacity, std::function<uint32_t()> rng);

        // Shared locks coexist with each other; anything else conflicts.
        Status acquire(const std::string &path, bool deep, const std::string &owner,
                       uint32_t timeoutSec, time_t now, std::string &tokenOut, bool shared = false);
        Status refresh(const std::string &token, uint32_t timeoutSec, time_t now);
        Status release(const std::string &path, const std::string &token, time_t now);

        // Drops every lock on path or below it: the resource is gone (DELETE,
        // the source of a MOVE). Locks on its ancestors stay.
        void releaseUnder(const std::string &path, time_t now);

        // True when path is locked (directly, or by a deep lock on an ancestor)
        // and ifHeader carries none of the covering locks' tokens.
        bool blocks(const std::string &path, const std::string &ifHeader, time_t now) const;

        // The lock on exactly this path, or nullptr.
        const Lock *find(const std::string &path, time_t now) const;

        // The lock with this token, or nullptr.
        const Lock *findToken(const std::string &token, time_t now) const;

        // True when the lock with this token covers path (its own path, or
        // below it for a deep lock).
        bool tokenCovers(const std::string &token, const std::string &path, time_t now) const;

    private:
        void reap(time_t now) const;
        bool covers(const Lock &l, const std::string &path) const;
        std::string newToken();

        size_t capacity;
        std::function<uint32_t()> rng;
        mutable std::vector<Lock> locks;
    };

} // namespace WebDav
