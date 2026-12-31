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

#include <cerrno>
#include <cstdio>
#include <dirent.h>
#include <sys/stat.h>
#include <vector>

// A file that cannot be looked at is not missing, so nothing is moved over it.
static bool missing(const std::string &path)
{
    struct stat st;
    return stat(path.c_str(), &st) != 0 && errno == ENOENT;
}

static bool moveFile(const std::string &from, const std::string &to)
{
    return ::rename(from.c_str(), to.c_str()) == 0;
}

// The files of one store, the store itself first. When it is in both places the
// new one wins and all the old ones stay.
static bool moveStore(const std::string &from, const std::string &to, const std::vector<std::string> &names)
{
    if (!missing(from + names[0]) && !missing(to + names[0]))
        return true;
    bool ok = true;
    for (const auto &name : names)
        if (!missing(from + name) && missing(to + name))
            ok = moveFile(from + name, to + name) && ok;
    return ok;
}

// A key replaces one of the same name; known_hosts does not.
static bool moveSsh(const std::string &from, const std::string &to)
{
    DIR *d = opendir(from.c_str());
    if (!d)
        return errno == ENOENT;
    std::vector<std::string> names;
    while (struct dirent *e = readdir(d))
        names.push_back(e->d_name);
    closedir(d);

    bool ok = true;
    for (const auto &name : names)
    {
        const std::string src = from + name, dst = to + name;
        struct stat st;
        // an empty file is what a power cut during an upload leaves
        if (stat(src.c_str(), &st) != 0 || !S_ISREG(st.st_mode) || st.st_size == 0)
            continue;
        if (name == "known_hosts" && !missing(dst))
            ok = stat(dst.c_str(), &st) == 0 && ::remove(src.c_str()) == 0 && ok;
        else
            ok = moveFile(src, dst) && ok;
    }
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
