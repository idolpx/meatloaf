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

#include <map>
#include <mutex>
#include <string>

enum class SecretRead { Ok, Missing, Error };
using SecretMap = std::map<std::string, std::string>;

// Name/value secrets, one JSON file per kind ("wifi", "roku", "ai") in one
// folder. A file that exists but cannot be read is an Error and is left alone.
class SecretsStore
{
public:
    explicit SecretsStore(std::string dir) : _dir(std::move(dir)) {}

    SecretRead all(const std::string &kind, SecretMap &out);             // Missing: no file, out empty
    SecretRead get(const std::string &kind, const std::string &name, std::string &value); // Missing: no file or no name
    bool set(const std::string &kind, const std::string &name, const std::string &value);
    bool merge(const std::string &kind, const SecretMap &values);        // set several in one write
    bool remove(const std::string &kind, const std::string &name);       // true when it is gone
    bool replace(const std::string &kind, const SecretMap &values);      // exactly these remain

private:
    std::string path(const std::string &kind) const { return _dir + "/" + kind + ".json"; }
    bool write(const std::string &kind, const SecretMap &values);

    std::string _dir;
    std::recursive_mutex _mutex;
};

SecretsStore &secrets();   // the one at SECRETS_DIR
