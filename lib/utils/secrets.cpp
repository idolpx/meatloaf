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

#include "secrets.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <sys/stat.h>

#include "mlConfig.h"
#include "private_files.h"

#ifndef TEST_NATIVE
#include "../../include/debug.h"
#else
#define Debug_printv(format, ...)
#endif

#define SECRETS_MAX (32 * 1024)

// JSON text must be UTF-8. A name or value that is not is stored as "hex:...",
// and so is one that itself starts with "hex:".
static std::string encode(const std::string &s)
{
    psram_json j = s;
    psram_json back = psram_json::parse(j.dump(-1, ' ', false, psram_json::error_handler_t::replace), nullptr, false);
    if (back == j && s.rfind("hex:", 0) != 0)
        return s;
    static const char *digits = "0123456789abcdef";
    std::string out = "hex:";
    for (unsigned char c : s)
    {
        out += digits[c >> 4];
        out += digits[c & 15];
    }
    return out;
}

static int nibble(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// False when a "hex:" text is damaged.
static bool decode(const std::string &s, std::string &out)
{
    if (s.rfind("hex:", 0) != 0)
    {
        out = s;
        return true;
    }
    if (s.size() % 2) return false;
    out.clear();
    for (size_t i = 4; i < s.size(); i += 2)
    {
        int hi = nibble(s[i]), lo = nibble(s[i + 1]);
        if (hi < 0 || lo < 0) return false;
        out += (char)(hi << 4 | lo);
    }
    return true;
}

SecretRead SecretsStore::all(const std::string &kind, SecretMap &out)
{
    std::lock_guard<std::recursive_mutex> lock(_mutex);
    out.clear();
    const std::string file = path(kind);
    errno = 0;
    FILE *f = fopen(file.c_str(), "rb");
    if (!f)
    {
        if (errno == ENOENT) return SecretRead::Missing;
        Debug_printv("secrets: cannot open %s errno[%d]", file.c_str(), errno);
        return SecretRead::Error;
    }
    struct stat st;
    char *buf = nullptr;
    size_t size = 0;
    if (fstat(fileno(f), &st) == 0 && st.st_size <= SECRETS_MAX)
    {
        size = st.st_size;
        buf = (char *)malloc(size + 1);
    }
    bool ok = buf && fread(buf, 1, size, f) == size;
    fclose(f);
    psram_json j;
    if (ok) j = psram_json::parse(buf, buf + size, nullptr, false);
    free(buf);
    if (!ok || !j.is_object())
    {
        Debug_printv("secrets: %s unreadable", file.c_str());
        return SecretRead::Error;
    }
    for (auto it = j.begin(); it != j.end(); ++it)
    {
        std::string name, value;
        if (it->is_string() && decode(it.key(), name) && decode(it->get<std::string>(), value))
            out[name] = value;
    }
    return SecretRead::Ok;
}

SecretRead SecretsStore::get(const std::string &kind, const std::string &name, std::string &value)
{
    std::lock_guard<std::recursive_mutex> lock(_mutex);
    SecretMap values;
    SecretRead read = all(kind, values);
    if (read != SecretRead::Ok) return read;
    auto it = values.find(name);
    if (it == values.end()) return SecretRead::Missing;
    value = it->second;
    return SecretRead::Ok;
}

// Writes beside the file and renames over it, so a failure keeps the old one.
bool SecretsStore::write(const std::string &kind, const SecretMap &values)
{
    psram_json j = psram_json::object();
    for (const auto &kv : values)
        j[encode(kv.first)] = encode(kv.second);
    const std::string text = j.dump(-1, ' ', false, psram_json::error_handler_t::replace);
    if (text.size() > SECRETS_MAX) return false; // it could not be read back

    for (size_t i = _dir.find('/', 1);; i = _dir.find('/', i + 1))
    {
        mkdir(_dir.substr(0, i).c_str(), 0775); // usually there already
        if (i == std::string::npos) break;
    }

    const std::string file = path(kind), tmp = file + ".tmp";
    FILE *f = fopen(tmp.c_str(), "wb");
    bool ok = f != nullptr;
    if (f)
    {
        ok = fwrite(text.data(), 1, text.size(), f) == text.size();
        ok = fclose(f) == 0 && ok;
        ok = ok && ::rename(tmp.c_str(), file.c_str()) == 0;
        if (!ok) ::remove(tmp.c_str());
    }
    if (!ok) Debug_printv("secrets: cannot write %s", file.c_str());
    return ok;
}

bool SecretsStore::set(const std::string &kind, const std::string &name, const std::string &value)
{
    return merge(kind, {{name, value}});
}

bool SecretsStore::merge(const std::string &kind, const SecretMap &values)
{
    std::lock_guard<std::recursive_mutex> lock(_mutex);
    SecretMap old;
    if (all(kind, old) == SecretRead::Error) return false;
    SecretMap next = old;
    for (const auto &kv : values)
        next[kv.first] = kv.second;
    return next == old || write(kind, next);
}

bool SecretsStore::remove(const std::string &kind, const std::string &name)
{
    std::lock_guard<std::recursive_mutex> lock(_mutex);
    SecretMap values;
    if (all(kind, values) == SecretRead::Error) return false;
    return !values.erase(name) || write(kind, values);
}

bool SecretsStore::replace(const std::string &kind, const SecretMap &values)
{
    std::lock_guard<std::recursive_mutex> lock(_mutex);
    SecretMap old;
    if (all(kind, old) == SecretRead::Error) return false;
    return values == old || write(kind, values);
}

SecretsStore &secrets()
{
    static SecretsStore store(SECRETS_DIR);
    return store;
}
