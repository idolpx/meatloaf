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

#include <string>
#include <vector>

#include "secrets.h"

struct WifiSecret { std::string ssid; std::string *passphrase; };
enum class WifiTake { Unchanged, Moved, Failed };

// Load: a password in the list is stored; an empty one is filled in from the store.
// Of two for one network the first in the list wins.
// Moved: rewrite config.ini. Failed: the store could not be read or written, so a
// password in the file stays there and an empty one may only be unknown.
// flash: the list in the config.ini on flash, when nets is from the one on SD. Its
// passwords count last. Moved: they are stored too. Failed: that file must stay as it is.
WifiTake wifiSecretsTake(SecretsStore &store, std::vector<WifiSecret> &nets, const std::vector<WifiSecret> &flash = {});

// Save: the store holds exactly these networks. False: config.ini must carry the passwords.
// keep_unknown: a network with an empty password keeps the one the store has for it.
bool wifiSecretsPut(SecretsStore &store, const std::vector<WifiSecret> &nets, bool keep_unknown);
