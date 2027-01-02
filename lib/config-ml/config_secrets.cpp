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
#include "config_secrets.h"

#ifndef TEST_NATIVE
#include "../../include/debug.h"
#else
#define Debug_printv(format, ...)
#endif

// The object under key, or nullptr when there is none.
static psram_json *object_at(psram_json &parent, const char *key)
{
    if (!parent.is_object()) return nullptr;
    auto it = parent.find(key);
    return it != parent.end() && it->is_object() ? &*it : nullptr;
}

bool configTakeRokuPasswords(psram_json &root, SecretsStore &store)
{
    psram_json *cast = object_at(root, "cast");
    if (!cast) return false;
    psram_json *roku = object_at(*cast, "roku");
    if (!roku) return false;

    SecretMap found; // serial to password, empty ones too
    for (auto it = roku->begin(); it != roku->end(); ++it)
    {
        if (!it->is_object()) continue;
        auto pw = it->find("dev_password");
        if (pw != it->end() && pw->is_string()) found[it.key()] = pw->get<std::string>();
    }
    if (found.empty()) return false;

    SecretMap keep;
    for (const auto &kv : found)
        if (!kv.second.empty()) keep.insert(kv);
    if (!keep.empty() && !store.merge("roku", keep))
    {
        Debug_printv("roku passwords stay in config.json");
        return false;
    }

    for (const auto &kv : found)
    {
        psram_json &node = (*roku)[kv.first];
        node.erase("dev_password");
        if (node.empty()) roku->erase(kv.first);
    }
    if (roku->empty()) cast->erase("roku");
    if (cast->empty()) root.erase("cast");
    return true;
}
