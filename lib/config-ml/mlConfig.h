// Meatloaf - A Commodore 64/128 multi-device emulator
// https://github.com/idolpx/meatloaf
// Copyright(C) 2020 James Johnston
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

#include <array>
#include <cstdint>
#include <cstdlib>
#include <string>
// This build has no -DNDEBUG, so nlohmann's default JSON_ASSERT -> assert()
// pulls __PRETTY_FUNCTION__ strings into .flash.rodata. Keep the abort on a
// failed invariant, without the assert text.
#ifndef JSON_ASSERT
#define JSON_ASSERT(x) do { if (!(x)) std::abort(); } while (0)
#endif
#include <json.hpp>
#include <esp_heap_caps.h>

// All device JSON uses this one type (psram_json). Using nlohmann::json in
// other device code would instantiate a second copy of the parser, serializer
// and basic_json templates in the image.

// Maps a common IANA zone name (e.g. "America/New_York") to its POSIX TZ
// equivalent (e.g. "EST5EDT,M3.2.0,M11.1.0/2") - newlib has no IANA tzdata
// database, so setenv("TZ", ...)/tzset() only understand POSIX TZ strings.
// Returns nullptr if iana isn't a recognized name (caller should then pass
// the original string through as-is, e.g. in case it's already POSIX format).
const char *iana_to_posix_tz(const std::string &iana);

// Routes every JSON node allocation (map entries, array slots, string objects)
// to PSRAM instead of internal DRAM. Falls back to internal RAM on boards
// without SPIRAM so the type is safe to use everywhere.
template<typename T>
struct PsramAllocator {
    using value_type = T;
    PsramAllocator() noexcept = default;
    template<typename U> PsramAllocator(const PsramAllocator<U>&) noexcept {}
    T* allocate(std::size_t n) {
        void* p = heap_caps_malloc(n * sizeof(T), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!p) p = heap_caps_malloc(n * sizeof(T), MALLOC_CAP_8BIT);
        if (!p) abort(); // -fno-exceptions: can't throw, OOM is unrecoverable
        return static_cast<T*>(p);
    }
    void deallocate(T* p, std::size_t) noexcept { free(p); }
    template<typename U> bool operator==(const PsramAllocator<U>&) const noexcept { return true; }
    template<typename U> bool operator!=(const PsramAllocator<U>&) const noexcept { return false; }
};

using psram_json = nlohmann::basic_json<
    std::map,
    std::vector,
    std::string,
    bool,
    std::int64_t,
    std::uint64_t,
    double,
    PsramAllocator
>;

class FileSystem;

// MeatloafConfig — JSON-based replacement for fnConfig.
//
// Loads config.json and devices.json from SYSTEM_DIR on the SD card and merges
// them into a single in-memory nlohmann::json tree.  The two files are kept
// separate on disk because each is deliberately kept under 4 KB.
//
// On-disk split:
//   config.json  — everything except iec.devices
//   devices.json — { "iec": { "devices": { ... } } }
//
// Usage:
//   mlConfig.load();                       // call after fnSDFAT.start()
//   mlConfig.data()["general"]["devicename"] = "new name";
//   mlConfig.save();                       // only writes config.json

class MeatloafConfig {
public:
    // Load and merge both JSON files.  Returns true if config.json was read;
    // a missing devices.json is non-fatal (devices section stays empty).
    bool load();

    // Write only the file(s) whose data changed since the last load/save.
    // Dirtiness is detected automatically by hashing the current data and
    // comparing against the hash captured at the last load/save.
    void save();

    // Direct access to the merged JSON tree.
    // Mutate through data() then call save(); changed files are detected by hash.
    psram_json&       data()       { return _data; }
    const psram_json& data() const { return _data; }

    // Convenience: access common sections directly.
    // Returns a null JSON value if the key is absent (safe to read, not to write).
    const psram_json& operator[](const char *key) const {
        static const psram_json null_json;
        return _data.contains(key) ? _data.at(key) : null_json;
    }

    // Query unsaved-change state (computed by hashing the current data).
    bool is_dirty()         const { return is_config_dirty() || is_devices_dirty(); }
    bool is_config_dirty()  const { return _json_hash(_extract_config())  != _config_hash; }
    bool is_devices_dirty() const { return _json_hash(_extract_devices()) != _devices_hash; }

private:
    psram_json _data;                            // merged in-memory state (PSRAM-allocated)
    std::array<uint8_t, 16> _config_hash  = {}; // MD5 of config.json at last load/save
    std::array<uint8_t, 16> _devices_hash = {}; // MD5 of devices.json at last load/save

    psram_json _extract_config() const;
    psram_json _extract_devices() const;
    static std::array<uint8_t, 16> _json_hash(const psram_json &j);
    bool _read_json(const char *path, psram_json &out, FileSystem &fs);
    bool _write_json(const char *path, const psram_json &j, FileSystem &fs);
};

extern MeatloafConfig mlConfig;

// Read one field out of a config node that may be ANY shape.
//
// A stale or hand-edited devices.json can hold a number, a string or null
// where the code expects an object, and ESP-IDF builds -fno-exceptions -- so
// every nlohmann type error is an abort() that reboots the device rather than
// a throw anything can catch. `value()` raises type_error.306 when the node is
// not an object and type_error.302 when the named field will not convert, so
// BOTH have to be ruled out before the call rather than handled after it.
// A devices.json written by an older firmware is enough to brick a boot:
// PS2KeyboardDevice::start() runs from main_setup() before the console exists.
//
// `contains()` alone is not sufficient, and is what every call site had: it
// answers false for a non-object, which covers the container, but says nothing
// about the type of the field it found.
inline int json_int(const psram_json &node, const char *key, int fallback)
{
    if (!node.is_object() || !node.contains(key))
        return fallback;

    const psram_json &v = node.at(key);
    if (v.is_number_integer())
        return v.get<int>();
    // `"enabled": true` is the likeliest hand-edit of a 0/1 flag, and reading
    // it as the fallback would mean the opposite of what was written.
    if (v.is_boolean())
        return v.get<bool>() ? 1 : 0;
    return fallback;
}

inline std::string json_str(const psram_json &node, const char *key, const char *fallback = "")
{
    if (!node.is_object() || !node.contains(key))
        return fallback;

    const psram_json &v = node.at(key);
    return v.is_string() ? v.get<std::string>() : std::string(fallback);
}

// The write-side counterpart: fetch a child node to write into, guaranteeing
// it is an object.
//
// The non-const `operator[]` auto-creates only through a null -- on a number
// or a string it is type_error.305, which is the same abort(). So a node left
// behind by an older firmware has to be REPLACED rather than indexed into,
// and a config that aborts the boot would otherwise also abort the first
// save. Chain it for a nested path:
//   json_object_at(json_object_at(mlConfig.data(), "devices"), "led_strip")
inline psram_json &json_object_at(psram_json &parent, const char *key)
{
    if (!parent.is_object())
        parent = psram_json::object();

    psram_json &child = parent[key];
    if (!child.is_object())
        child = psram_json::object();

    return child;
}
