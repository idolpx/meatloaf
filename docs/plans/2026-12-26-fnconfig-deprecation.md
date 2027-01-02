fnConfig → mlConfig Deprecation Plan

**Important**: `.config` files (JSON format) are a separate feature from `fnConfig`. This plan deprecates `fnConfig` — the **INI-style** config format (`.ini` files) — and replaces it with `mlConfig`. JSON config files (`config.json`, `devices.json`) are already in use and will continue to be used.

## Overview

Deprecate `fnConfig` (INI-based config) and replace with `mlConfig` (JSON-based config). The migration must be transparent to users.

### Key Constraints

- **Subset migration**: Only actively used fnConfig features need migration
- **JSON only**: JSON config files (`config.json`, `devices.json`) are the target format; no migration of `.config` files is needed
- **No tool needed**: Users will manually recreate configs if needed
- **Acceptable breaking changes**: Some structure changes allowed if they improve clarity
- **Transparent**: Users see no warning; fnConfig removed as soon as replacements exist

---

## Current State

### fnConfig (`lib/config/fnConfig.*`)
- INI-style format with sections: `[general]`, `[wifi]`, `[wifi_stored]`, `[bt]`, `[network]`, `[host]`, `[mount]`, `[printer]`, `[tape]`, `[modem]`, `[cassette]`, `[cpm]`, `[phonebook]`, `[device_enable]`, `[boip]`, `[serial]`, `[bos]`, `[rs232]`
- ~58 public methods for getters/setters
- Loads from `CONFIG_FILENAME` (`/.sys/config.ini`) on SD or flash
- Stores config in `_dirty` flag, writes back on change

### mlConfig (`lib/config-ml/mlConfig.*`)
- JSON format split across two files:
  - `config.json` — everything except `devices`
  - `devices.json` — `{"devices": {"iec": {...}, "userport": {...}, ...}}`
- Both files ≤4KB for flash wear leveling
- Uses `psram_json` (nlohmann::json with PSRAM allocator)
- Auto-detects dirtiness via MD5 hash; writes only changed files

---

## Mapping Strategy

### Direct fnConfig → mlConfig Field Mapping

| fnConfig Section | mlConfig Key | Notes |
|------------------|--------------|-------|
| `_general.devicename` | `preferences.devicename` | ✓ Direct |
| `_general.timezone` | `preferences.timezone` | ✓ Direct |
| `_general.rotation_sounds` | `preferences.rotationsounds` | ✓ Direct |
| `_general.config_enabled` | `settings.enabled` | ✓ Direct |
| `_general.boot_mode` | `preferences.boot_mode` | ⚠️ New field; fnConfig had 0/1 only |
| `_general.fnconfig_spifs` | *(removed)* | Deprecated; SPI flash config no longer needed |
| `_general.status_wait_enabled` | `settings.status_wait` | ⚠️ Rename for clarity |
| `_general.encrypt_passphrase` | *(removed)* | Retired; always written as 0 |
| `_general.printer_enabled` | `devices.printer.enabled` | ⚠️ Move under devices section |
| `_wifi.ssid` | `wifi.active.ssid` | ✓ Direct |
| `_wifi.passphrase` | *(not in `config.json`)* | Passwords stay in `/.sys/secrets/wifi.json`, by network name (see `docs/secrets.md`) |
| `_wifi_stored` | `wifi.known[]` | Names only; the passwords stay in `/.sys/secrets/wifi.json` |
| `_bt.*` | *(removed)* | Bluetooth deprecated; use BLE or remove entirely |
| `_network.*` | `network.*` | ✓ Direct (udpstream_host, udpstream_port, udpstream_servermode) |
| `_host_slots[num]` | `devices.hosts[num]` | ⚠️ Move under devices; rename `host` → `hosts` |
| `_mount_slots[num]` | `devices.mounts[num]` | ⚠️ Move under devices; rename `mount` → `mounts` |
| `_printer_slots[num]` | `devices.printer_slots[num]` | ⚠️ Move under devices |
| `_tape_slots[num]` | `devices.tape_slots[num]` | ⚠️ Move under devices |
| `_modem.*` | `devices.modem.*` | ⚠️ Move under devices |
| `_cassette.*` | `devices.cassette.*` | ✓ Direct |
| `_cpm.*` | `devices.cpm.*` | ✓ Direct |
| `_phonebook_slots[num]` | `devices.phonebook[num]` | ⚠️ Move under devices |
| `_denable.*` | `devices.iec.devices[id].enabled` | ✓ Direct (via `iecDrive::persistConfig`) |
| `_boip.*` | `devices.boip.*` | ⚠️ Move under devices |
| `_serial.*` | *(removed)* | Serial config deprecated |
| `_bos.*` | *(removed)* | Bus Over Serial deprecated |
| `_rs232.*` | *(removed)* | RS232 config deprecated |

---

## Implementation Tasks

### Phase 1: mlConfig Coverage (Current)

**Goal**: Ensure `mlConfig` can load and store all actively used fnConfig settings.

#### Tasks

1. **Add missing fields to `config.json` schema**
   - [ ] `preferences.boot_mode` (uint8, default 0)
   - [ ] `settings.status_wait` (bool, default 1)
   - [ ] `devices.hosts[]` (array with `name`, `type`, `url`)
   - [ ] `devices.mounts[]` (array with `host_slot`, `path`, `mode`, `type`)
   - [ ] `devices.printer_slots[]` (array with `type`, `port`)
   - [ ] `devices.tape_slots[]` (array with `host_slot`, `url`)
   - [ ] `devices.modem.*` (all modem settings)
   - [ ] `devices.phonebook[]` (array with `phnumber`, `phhost`, `phport`)
   - [ ] `devices.boip.*` (all BOIP settings)

2. **Update `mlConfig::load()` to handle legacy config**
   - [ ] Read `config.json` (existing)
   - [ ] Read `devices.json` (existing)
   - [ ] If only `config.ini` exists, parse INI and convert to JSON
   - [ ] Write converted JSON to SD for next boot

3. **Add conversion helper (one-time use)**
   - [ ] `fnConfigToMlConfig()` function in `lib/config-ml/mlConfig.cpp`
   - [ ] Reads `config.ini`, converts to JSON structure
   - [ ] Writes `config.json` and `devices.json`
   - [ ] Runs once on first boot after migration

4. **Update device drivers to use mlConfig**
   - [ ] `iecDrive::persistConfig()` (already uses mlConfig)
   - [ ] `iecDrive::reloadConfig()` (already uses mlConfig)
   - [ ] `printerDevice::persistConfig()` (add if missing)
   - [ ] `cassetteDevice::persistConfig()` (add if missing)
   - [ ] `modemDevice::persistConfig()` (already uses mlConfig)

### Phase 2: Deprecate fnConfig (Post-Phase 1)

**Goal**: Remove fnConfig usage from codebase.

#### Tasks

1. **Remove fnConfig includes**
   - [ ] `src/main.cpp`
   - [ ] `lib/device/iec/meatloaf.h`
   - [ ] `lib/device/iec/drive.cpp`
   - [ ] `lib/device/iec/iec.cpp`
   - [ ] `lib/console/Commands/*.cpp`
   - [ ] All device drivers

2. **Remove fnConfig methods**
   - [ ] Delete `lib/config/fnConfig.*`
   - [ ] Delete `lib/config/fnc_*.cpp`
   - [ ] Remove `lib/config/CMakeLists.txt` entries

3. **Update build system**
   - [ ] Remove `fnConfig` from `CMakeLists.txt`
   - [ ] Remove `fnConfig` from `platformio.ini` includes
   - [ ] Update `AGENTS.md` references

4. **Update documentation**
   - [ ] Remove `fnConfig` from `docs/`
   - [ ] Update `docs/classes/` references
   - [ ] Update `docs/planned-features.md`

### Phase 3: Remove fnConfig Code (Post-Phase 2)

**Goal**: Delete fnConfig source files.

#### Tasks

1. **Delete source files**
   - [ ] `lib/config/fnConfig.h`
   - [ ] `lib/config/fnConfig.cpp`
   - [ ] `lib/config/fnc_*.cpp`

2. **Verify build**
   - [ ] Build all targets
   - [ ] Run `test/native` suite
   - [ ] Test on hardware (fujiloaf-rev0, freenove-s3)

---

## Testing Strategy

### Unit Tests

1. **mlConfig round-trip**
   ```cpp
   // Test: convert fnConfig → mlConfig → save → load → compare
   // 1. Load fnConfig from test/fixtures/config.ini
   // 2. Convert to mlConfig
   // 3. Save to config.json + devices.json
   // 4. Load mlConfig
   // 5. Assert all fields match original fnConfig
   ```

2. **Dirty detection**
   ```cpp
   // Test: mlConfig.save() writes only changed files
   // 1. Load config
   // 2. Record hash
   // 3. Modify config
   // 4. Call save()
   // 5. Assert only one file was written
   ```

### Hardware Tests

1. **Legacy config load**
   - [ ] Place `config.ini` on SD card
   - [ ] Boot device
   - [ ] Verify `config.json` and `devices.json` are created
   - [ ] Verify settings match original

2. **Dirty detection on flash**
   - [ ] Load config from flash
   - [ ] Modify setting
   - [ ] Reboot
   - [ ] Verify setting persisted

---

## Migration Timeline

| Phase | Duration | Risk |
|-------|----------|------|
| Phase 1: mlConfig Coverage | 1-2 days | Low |
| Phase 2: Deprecate fnConfig | 0.5 day | Medium |
| Phase 3: Remove fnConfig Code | 0.5 day | Medium |
| **Total** | **2-3 days** | |

---

## Rollback Plan

If issues arise during migration:

1. **Revert to fnConfig**
   - Restore deleted `lib/config/` files
   - Revert `CMakeLists.txt` and `platformio.ini` changes
   - Delete `config.json` and `devices.json` from SD

2. **Preserve user configs**
   - `config.json` and `devices.json` can coexist with `config.ini`
   - Keep `config.ini` until migration is verified

---

## References

- `lib/config-ml/mlConfig.h` — Current mlConfig implementation
- `lib/config-ml/mlConfig.cpp` — Current mlConfig implementation
- `lib/config/fnConfig.h` — fnConfig header
- `lib/config/fnc_load.cpp` — fnConfig load implementation
- `data/BUILD_IEC.16m/.sys/config.json` — Sample config.json
- `data/BUILD_IEC.16m/.sys/devices.json` — Sample devices.json
