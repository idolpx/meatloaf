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

// MEATLOAF-GATE
#if !defined(DISABLE_CAST) && !defined(DISABLE_AIRPLAY2) && !defined(MIN_CONFIG)

#include "cast_airplay2_store.h"
#include "cast_driver.h"
#include "cast_hap_crypto.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
// This build has no -DNDEBUG, so nlohmann's default JSON_ASSERT -> assert()
// pulls __PRETTY_FUNCTION__ strings into .flash.rodata. Keep the abort on a
// failed invariant, without the assert text.
#ifndef JSON_ASSERT
#define JSON_ASSERT(x) do { if (!(x)) std::abort(); } while (0)
#endif
#include <json.hpp>

#ifndef TEST_NATIVE
#include <sys/stat.h>
#include "../../../../include/debug.h"
#include "fsFlash.h"
#endif

#define AP2_STORE_DIR "/.sys"
#define AP2_STORE_PATH "/.sys/airplay.json"
#define AP2_STORE_TMP "/.sys/airplay.json.tmp"
#define AP2_STORE_MAX 8192

static std::string hexOf(const uint8_t *p, size_t n)
{
    static const char *d = "0123456789abcdef";
    std::string s;
    for (size_t i = 0; i < n; i++) { s += d[p[i] >> 4]; s += d[p[i] & 15]; }
    return s;
}

static bool unhex32(const std::string &s, uint8_t out[32])
{
    if (s.size() != 64) return false;
    for (size_t i = 0; i < 32; i++)
    {
        int v[2];
        for (int k = 0; k < 2; k++)
        {
            char c = s[i * 2 + k];
            if (c >= '0' && c <= '9') v[k] = c - '0';
            else if (c >= 'a' && c <= 'f') v[k] = c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') v[k] = c - 'A' + 10;
            else return false;
        }
        out[i] = (uint8_t)(v[0] << 4 | v[1]);
    }
    return true;
}

// Reads obj[key] only when it is a string.
static bool strField(const nlohmann::json &obj, const char *key, std::string &out)
{
    if (!obj.is_object()) return false;
    auto it = obj.find(key);
    if (it == obj.end() || !it->is_string()) return false;
    out = it->get<std::string>();
    return true;
}

bool airplay2StoreParse(const std::string &text, Airplay2Store &out)
{
    out = Airplay2Store();
    nlohmann::json j = nlohmann::json::parse(text, nullptr, false);
    if (j.is_discarded() || !j.is_object()) return false;

    auto me = j.find("me");
    if (me != j.end())
    {
        std::string seed;
        if (!me->is_object() || !strField(*me, "id", out.me.id) || out.me.id.empty() ||
            !strField(*me, "seed", seed) || !unhex32(seed, out.me.seed))
        {
            out = Airplay2Store();
            return false;
        }
        hapEd25519Public(out.me.seed, out.me.pk);
        out.have_me = true;
    }
    auto tvs = j.find("tvs");
    if (tvs != j.end())
    {
        if (!tvs->is_object()) { out = Airplay2Store(); return false; }
        for (auto it = tvs->begin(); it != tvs->end(); ++it)
        {
            HapPeer p;
            std::string pk;
            if (!strField(it.value(), "id", p.id) || !strField(it.value(), "pk", pk) || !unhex32(pk, p.pk))
                continue; // a damaged TV entry is dropped, the others stay
            out.tvs[it.key()] = p;
        }
    }
    return true;
}

std::string airplay2StoreDump(const Airplay2Store &s)
{
    nlohmann::json j = nlohmann::json::object();
    if (s.have_me)
        j["me"] = {{"id", s.me.id}, {"seed", hexOf(s.me.seed, 32)}};
    nlohmann::json tvs = nlohmann::json::object();
    for (const auto &kv : s.tvs)
        tvs[kv.first] = {{"id", kv.second.id}, {"pk", hexOf(kv.second.pk, 32)}};
    j["tvs"] = tvs;
    // replace, not strict: ids come off the network and a strict dump aborts under -fno-exceptions
    return j.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
}

void airplay2StoreEnsureIdentity(Airplay2Store &s)
{
    if (s.have_me) return;
    uint8_t r[16];
    hapRandom(s.me.seed, 32);
    hapRandom(r, 16);
    r[6] = (uint8_t)((r[6] & 0x0F) | 0x40); // UUID version 4
    r[8] = (uint8_t)((r[8] & 0x3F) | 0x80);
    std::string h = hexOf(r, 16);
    s.me.id = h.substr(0, 8) + "-" + h.substr(8, 4) + "-" + h.substr(12, 4) + "-" + h.substr(16, 4) + "-" + h.substr(20);
    for (auto &c : s.me.id)
        if (c >= 'a' && c <= 'f') c = (char)(c - 'a' + 'A');
    hapEd25519Public(s.me.seed, s.me.pk);
    s.have_me = true;
}

Airplay2Load airplay2StoreOpenFailed(int err)
{
    return castKeyFileMissing(err) ? Airplay2Load::Missing : Airplay2Load::Retry;
}

#ifndef TEST_NATIVE

Airplay2Load airplay2StoreLoad(Airplay2Store &out)
{
    out = Airplay2Store();
    if (!fsFlash.running()) return Airplay2Load::Retry;
    errno = 0;
    FILE *f = fopen(AP2_STORE_PATH, "r"); // not fsFlash, which refuses key files (private_files.h)
    if (!f)
    {
        int err = errno;
        if (err != ENOENT) Debug_printv("airplay2: cannot open %s errno[%d]", AP2_STORE_PATH, err);
        return airplay2StoreOpenFailed(err);
    }
    struct stat st;
    if (fstat(fileno(f), &st) != 0)
    {
        fclose(f);
        return Airplay2Load::Retry;
    }
    // a file over AP2_STORE_MAX is cut short, fails to parse and so reads as Missing
    char *buf = (char *)malloc(AP2_STORE_MAX + 1);
    if (!buf)
    {
        fclose(f);
        return Airplay2Load::Retry;
    }
    size_t want = (size_t)st.st_size < AP2_STORE_MAX ? (size_t)st.st_size : AP2_STORE_MAX;
    size_t n = fread(buf, 1, AP2_STORE_MAX, f);
    bool failed = ferror(f) || n < want;
    fclose(f);
    if (failed)
    {
        free(buf);
        return Airplay2Load::Retry;
    }
    std::string text(buf, n);
    free(buf);
    if (!airplay2StoreParse(text, out))
    {
        Debug_printv("airplay2: %s unreadable", AP2_STORE_PATH);
        return Airplay2Load::Missing;
    }
    return Airplay2Load::Ok;
}

bool airplay2StoreSave(const Airplay2Store &s)
{
    if (!fsFlash.running()) return false;
    std::string text = airplay2StoreDump(s);
    fsFlash.create_path(AP2_STORE_DIR);
    // Write beside the file and rename over it (littlefs rename replaces atomically), so a power
    // cut or a full flash leaves the old pairings intact.
    FILE *f = fopen(AP2_STORE_TMP, "w");
    if (!f) return false;
    bool ok = fwrite(text.data(), 1, text.size(), f) == text.size();
    ok = fflush(f) == 0 && ok;
    ok = fclose(f) == 0 && ok;
    if (ok) ok = ::rename(AP2_STORE_TMP, AP2_STORE_PATH) == 0;
    if (!ok) fsFlash.remove(AP2_STORE_TMP);
    return ok;
}

#endif // TEST_NATIVE

#endif
