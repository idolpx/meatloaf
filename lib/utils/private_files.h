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

#pragma once

#include <cstdio>
#include <string>

// Secrets live in this folder on internal flash. Nothing the web server, the
// console or the C64 can reach reads, writes, copies or renames anything in it;
// only the modules that own the files do, with plain fopen(). The console and
// the C64 may delete them, which is how a secret is reset. config.json and the
// rest of /.sys stay reachable.
#define SECRETS_DIR "/.sys/secrets"

// Private key files where older firmware kept them, protected the same way.
extern const char *const PRIVATE_KEY_FILES[5];

// True when path names a secret in any spelling MFile would open: give
// it the percent-DECODED path. Repeated and back slashes, "." and "..", a
// trailing slash, a "?query" or "#fragment" (also read as part of a name, as fopen() does) and CBM's "/:" are resolved.
// A path below one counts (a decoder filesystem can open a file as a folder), and
// a "*" in a name in /.sys counts too, since FlashMFile resolves it to the
// first match. Case matters, as it does on LittleFS.
bool isPrivateKeyPath(const std::string &path);

// True when path is a folder the secrets live in or below ("/" or "/.sys").
bool isPrivateKeyFolder(const std::string &path);

// True when removing or moving the folder at path would take a secret with it.
bool folderHoldsPrivateKey(const std::string &path);

// True when renaming the folder at from to to would put a file or folder from it
// where a secret lives ("/x" holding "secrets", renamed to "/.sys").
bool folderMovePlantsPrivateKey(const std::string &from, const std::string &to);

// fopen(), refusing a secret with EACCES.
FILE *fopenUnlessPrivate(const char *path, const char *mode);
