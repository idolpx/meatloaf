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

#include "wifi_secrets.h"

#define KIND "wifi"

// The passwords in the list. Of two for one network the first wins.
static SecretMap passwords(const std::vector<WifiSecret> &nets)
{
    SecretMap out;
    for (const auto &net : nets)
        if (!net.passphrase->empty())
            out.emplace(net.ssid, *net.passphrase);
    return out;
}

WifiTake wifiSecretsTake(SecretsStore &store, std::vector<WifiSecret> &nets, const std::vector<WifiSecret> &flash)
{
    SecretMap stored;
    const bool readable = store.all(KIND, stored) != SecretRead::Error;

    const SecretMap typed = passwords(nets), old = passwords(flash);
    SecretMap known = typed;
    known.insert(stored.begin(), stored.end()); // keeps what was typed
    known.insert(old.begin(), old.end());
    for (auto &net : nets)
    {
        auto it = known.find(net.ssid);
        if (it != known.end())
            *net.passphrase = it->second;
    }

    if (!readable)
        return WifiTake::Failed;
    if (typed.empty() && old.empty())
        return WifiTake::Unchanged;
    return store.merge(KIND, known) ? WifiTake::Moved : WifiTake::Failed;
}

bool wifiSecretsPut(SecretsStore &store, const std::vector<WifiSecret> &nets, bool keep_unknown)
{
    SecretMap values = passwords(nets);
    if (keep_unknown)
    {
        SecretMap stored;
        if (store.all(KIND, stored) == SecretRead::Error)
            return false;
        for (const auto &net : nets)
        {
            auto it = stored.find(net.ssid);
            if (it != stored.end())
                values.insert(*it); // not over a password in the list
        }
    }
    return store.replace(KIND, values);
}
