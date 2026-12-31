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

#include "secrets_move.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <dirent.h>
#include <sys/stat.h>
#include <vector>

// Error: it could not be looked at, so it is not known to be missing.
enum class Found { Yes, No, Error };

static Found look(const std::string &path, struct stat &st)
{
    if (stat(path.c_str(), &st) == 0)
        return Found::Yes;
    return errno == ENOENT ? Found::No : Found::Error;
}

static bool moveFile(const std::string &from, const std::string &to)
{
    return ::rename(from.c_str(), to.c_str()) == 0;
}

// The files of one store, the store itself first. When it is in both places the
// new one wins and all the old ones stay.
static bool moveStore(const std::string &from, const std::string &to, const std::vector<std::string> &names)
{
    bool ok = true;
    for (const auto &name : names)
    {
        struct stat st;
        const Found old = look(from + name, st), now = look(to + name, st);
        const bool first = name == names[0];
        if (old == Found::Error || now == Found::Error)
        {
            if (first)
                return false;
            ok = false;
        }
        else if (old == Found::Yes && now == Found::No)
            ok = moveFile(from + name, to + name) && ok;
        else if (old == Found::Yes && first)
        {
            printf("%s%s is not used, a newer one is in %s\r\n", from.c_str(), name.c_str(), to.c_str());
            return true;
        }
    }
    return ok;
}

static bool moveSshFile(const std::string &from, const std::string &to, const std::string &name)
{
    const std::string src = from + name, dst = to + name;
    struct stat st;
    if (look(src, st) != Found::Yes)
        return false;
    // an empty file is what a power cut during an upload leaves
    if (!S_ISREG(st.st_mode) || st.st_size == 0)
        return true;

    const Found now = look(dst, st);
    if (now == Found::Error)
        return false;
    if (now == Found::Yes)
    {
        if (name == "known_hosts")
            return ::remove(src.c_str()) == 0;
        // libssh offers <key>.pub first and makes a missing one again. The old one
        // goes before the new key comes, so a power cut cannot leave the two together.
        if (::remove((dst + ".pub").c_str()) != 0 && errno != ENOENT)
            return false;
    }
    return moveFile(src, dst);
}

// A key replaces one of the same name; known_hosts does not.
static bool moveSsh(const std::string &from, const std::string &to)
{
    DIR *d = opendir(from.c_str());
    if (!d)
        return errno == ENOENT;
    std::vector<std::string> names;
    errno = 0;
    while (struct dirent *e = readdir(d))
    {
        if (e->d_name[0] != '.') // also ._id_rsa and .DS_Store
            names.push_back(e->d_name);
        errno = 0;
    }
    bool ok = errno == 0;
    closedir(d);

    // <key> before <key>.pub: moving a key removes the .pub beside it
    std::sort(names.begin(), names.end());
    for (const auto &name : names)
        ok = moveSshFile(from, to, name) && ok;
    return ok;
}

bool secretsMoveFiles(const std::string &sys_dir)
{
    const std::string from = sys_dir + "/", to = from + "secrets/";
    for (const std::string &dir : {from + "secrets", to + "ssh"})
        if (mkdir(dir.c_str(), 0775) != 0 && errno != EEXIST)
            return false;

    bool ok = moveStore(from, to, {"airplay.json", "airplay.json.tmp", "airplay.json.bak"});
    ok = moveStore(from, to, {"adbkey", "adbkey.tmp"}) && ok;
    return moveSsh(from + "ssh/", to + "ssh/") && ok;
}
