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

// The AirPlay 2 pairing store: our own long-term identity and, per Apple TV, the key it gave us
// at pairing. Kept as JSON on INTERNAL flash at /.sys/secrets/airplay.json (never the SD card: a new
// identity would mean pairing every TV again).
// {"me":{"id":"<uuid>","seed":"<64 hex>"},"tvs":{"<deviceid>":{"id":"<tv pairing id>","pk":"<64 hex>"}}}
// MEATLOAF-GATE
#if !defined(DISABLE_CAST) && !defined(DISABLE_AIRPLAY2) && !defined(MIN_CONFIG)
#pragma once

#include "cast_hap.h"

#include <map>
#include <string>

struct Airplay2Store
{
    HapIdentity me;
    std::map<std::string, HapPeer> tvs;
    bool have_me = false;
};

// False when the text is unusable as a store (not JSON, wrong shape, a bad "me"). Never aborts.
// A damaged "tvs" entry is skipped; the others are kept.
bool airplay2StoreParse(const std::string &json, Airplay2Store &out);
std::string airplay2StoreDump(const Airplay2Store &s);

// Missing = absent; Damaged = unparsable or over 8 KB (a new identity may be made for both, and a
// save moves a damaged file aside first); Retry = flash not up, out of memory or a failed read,
// which must NOT lead to replacing a file that is fine.
enum class Airplay2Load { Ok, Missing, Damaged, Retry };
// What a failed open of the store means, from its errno: only ENOENT says there is no file.
Airplay2Load airplay2StoreOpenFailed(int err);
Airplay2Load airplay2StoreLoad(Airplay2Store &out);
bool airplay2StoreSave(const Airplay2Store &s);

// Reads the store at path.
Airplay2Load airplay2StoreReadFile(const char *path, Airplay2Store &out);
// Writes s to tmp and renames tmp over path. A damaged file at path is renamed to bak first; when
// that fails, or path cannot be read, nothing is replaced. On failure tmp is removed.
bool airplay2StoreWriteFile(const char *path, const char *tmp, const char *bak, const Airplay2Store &s);
// Makes a fresh identity (random seed, UUID v4 id) when s has none. Cannot fail.
void airplay2StoreEnsureIdentity(Airplay2Store &s);

#endif
