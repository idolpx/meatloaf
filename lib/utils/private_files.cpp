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

#include "private_files.h"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <sys/stat.h>
#include <vector>

const char *const PRIVATE_KEY_FILES[5] = {"/.sys/airplay.json", "/.sys/airplay.json.tmp", "/.sys/airplay.json.bak",
                                          "/.sys/adbkey", "/.sys/adbkey.tmp"};

// The path MFile and the filesystem end up with, always absolute. MFile stops at a "?" or "#"
// (url); for fopen() they are ordinary characters of a name.
static std::string resolvedPath(const std::string &path, bool url)
{
    std::vector<std::string> segs;
    std::string seg;
    size_t end = url ? std::min(path.find_first_of("?#"), path.size()) : path.size();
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

// p is entry, or lies below it.
static bool isAtOrBelow(const std::string &p, const char *entry)
{
    return p == entry || p.compare(0, strlen(entry) + 1, std::string(entry) + "/") == 0;
}

static bool isKeyPath(const std::string &p)
{
    if (isAtOrBelow(p, SECRETS_DIR))
        return true;
    for (const char *key : PRIVATE_KEY_FILES)
        if (isAtOrBelow(p, key))
            return true;
    return p.compare(0, 6, "/.sys/") == 0 && p.find('/', 6) == std::string::npos &&
           p.find('*', 6) != std::string::npos;
}

bool isPrivateKeyPath(const std::string &path)
{
    return isKeyPath(resolvedPath(path, true)) || isKeyPath(resolvedPath(path, false));
}

bool isPrivateKeyFolder(const std::string &path)
{
    for (bool url : {true, false})
    {
        std::string p = resolvedPath(path, url);
        if (p == "/" || p == "/.sys")
            return true;
    }
    return false;
}

bool folderHoldsPrivateKey(const std::string &path)
{
    struct stat st;
    if (isPrivateKeyFolder(path))
    {
        if (stat(SECRETS_DIR, &st) == 0)
            return true;
        for (const char *key : PRIVATE_KEY_FILES)
            if (stat(key, &st) == 0)
                return true;
    }
    return false;
}

bool folderMovePlantsPrivateKey(const std::string &from, const std::string &to)
{
    struct stat st;
    for (bool url : {true, false})
    {
        std::string dest = resolvedPath(to, url);
        if (dest != "/")
            dest += '/';
        auto plants = [&](const char *entry) {
            return strncmp(entry, dest.c_str(), dest.size()) == 0 &&
                   stat((from + "/" + (entry + dest.size())).c_str(), &st) == 0;
        };
        if (plants(SECRETS_DIR))
            return true;
        for (const char *key : PRIVATE_KEY_FILES)
            if (plants(key))
                return true;
    }
    return false;
}

FILE *fopenUnlessPrivate(const char *path, const char *mode)
{
    if (isPrivateKeyPath(path))
    {
        errno = EACCES;
        return nullptr;
    }
    return fopen(path, mode);
}
