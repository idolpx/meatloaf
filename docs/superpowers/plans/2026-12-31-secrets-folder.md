# Protected Secrets Folder Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Move every stored secret to `/.sys/secrets/` on internal flash and protect that folder by rule, without anyone re-entering a password or re-pairing a TV.

**Architecture:** `private_files.*` protects the folder plus the five old names. `SecretsStore` keeps name/value text in one JSON file per kind. Files move right after flash is mounted; Wi-Fi and Roku passwords are taken out where `config.ini` and `config.json` are loaded.

**Tech Stack:** C++17, ESP-IDF through PlatformIO, nlohmann (`psram_json`), LittleFS, Unity native tests.

**Spec:** `docs/superpowers/specs/2026-12-31-ai-filesystem-and-secrets-design.md`, Part 1. The second plan, `2026-12-31-ai-filesystem.md`, depends on this one.

## Global Constraints

- The folder is `/.sys/secrets` on **internal flash only**, never SD.
- A password is removed from its old place only after it was written to the new one.
- A secrets file that exists but cannot be read or parsed is an error and is never replaced.
- Deleting a secrets file on the console stays allowed: that is how a secret is reset.
- No secret value in any log line.
- The firmware is built `-fno-exceptions`: parse with `psram_json::parse(text, nullptr, false)`, never `value()`; dump with `error_handler_t::replace`.
- New source files start with the GPL header from `AGENTS.md`; files under `test/` need none.
- Commits, code and docs name no AI tool as author.
- Native run: `cp platformio.ini.sample platformio.ini` once (gitignored), then `pio test -e native -f native/<suite>`.

## Review Focus

1. `config.ini` on a card from another board, with a password in it: it wins over the stored one, is saved, and disappears from flash and card. (Task 4)
2. `wifi.json` cannot be read for a moment and something saves the config: the stored passwords must survive. (Task 4)
3. Power lost between any two steps of a move: the next boot finishes it and nothing is lost. (Task 3)
4. An SSID or password with quotes, backslashes or bytes that are not UTF-8: it comes back unchanged. (Task 2)
5. A folder renamed or copied over `/.sys` that contains a `secrets` folder: refused. (Task 1)

---

### Task 1: Protect the folder by rule

**Files:**
- Modify: `lib/utils/private_files.h`, `lib/utils/private_files.cpp`
- Test: `test/native/test_webdav_util/test_webdav_util.cpp`

**Interfaces:**
- Produces: `#define SECRETS_DIR "/.sys/secrets"` in `private_files.h`. All existing function signatures are unchanged. `PRIVATE_KEY_FILES[5]` keeps the five old names, commented as files from older firmware.

- [ ] **Step 1: Write the failing tests** in the existing private-path tests.

```cpp
// must be private
"/.sys/secrets", "/.sys/secrets/", "/.sys/secrets/ai.json", "/.sys/secrets/ssh/id_rsa",
"/.sys/secrets/anything.new", "/.sys/secrets/*", "/.sys/x/../secrets/ai.json",
"//.sys//secrets//wifi.json", "\\.sys\\secrets\\wifi.json", "/.sys/:secrets/ai.json",
"/.sys/secrets/:ai.json", "/.sys/secrets?x", "/.sys/secrets/ai.json#y", "/sd/../.sys/secrets/ai.json"
// must not be private
"/.sys/secretsx", "/.sys/secret", "/sd/.sys/secrets/ai.json", "/secrets/ai.json",
"/.sys/ssh/known_hosts", "/.sys/secrets/../config.json"
```

  `test_folder_holds_secrets`: with `/.sys/secrets` present and none of the five old files, `folderHoldsPrivateKey("/.sys")` and `("/")` are true and `("/sd")` is false.
  `test_folder_move_plants_secrets`: `x/secrets/ai.json` renamed `x` to `/.sys` is refused; `y/.sys/secrets/ai.json` renamed `y` to `/` is refused; a folder without them is allowed.
  `test_fopen_refuses_secrets`: `fopenUnlessPrivate("/.sys/secrets/ai.json", "r")` returns null with `errno == EACCES`.
- [ ] **Step 2:** Run `pio test -e native -f native/test_webdav_util`. Expected: the new cases fail.
- [ ] **Step 3: Implement.** `isKeyPath()` also accepts `SECRETS_DIR` itself and any path starting with `SECRETS_DIR "/"`. `folderHoldsPrivateKey()` and `folderMovePlantsPrivateKey()` treat `SECRETS_DIR` as one more entry beside the five names (`stat()` succeeds on a folder). Update the header comment.
- [ ] **Step 4:** Run the suite again. Expected: PASS.
- [ ] **Step 5:** Commit: `secrets: protect everything in /.sys/secrets`.

### Task 2: The secrets store

**Files:**
- Create: `lib/utils/secrets.h`, `lib/utils/secrets.cpp`
- Test: `test/native/test_secrets/engine_sources.cpp`, `test/native/test_secrets/test_secrets.cpp`

**Interfaces:**
- Consumes: `SECRETS_DIR`.
- Produces:

```cpp
enum class SecretRead { Ok, Missing, Error };
using SecretMap = std::map<std::string, std::string>;
class SecretsStore {
public:
    explicit SecretsStore(std::string dir);
    SecretRead all(const std::string &kind, SecretMap &out);             // Missing: no file, out empty
    SecretRead get(const std::string &kind, const std::string &name, std::string &value); // Missing: no file or no name
    bool set(const std::string &kind, const std::string &name, const std::string &value);
    bool merge(const std::string &kind, const SecretMap &values);        // set several in one write
    bool remove(const std::string &kind, const std::string &name);       // true when it is gone
    bool replace(const std::string &kind, const SecretMap &values);      // exactly these remain
};
SecretsStore &secrets();   // the one at SECRETS_DIR
```

`kind` is the file name without `.json`: `wifi`, `roku`, `ai`.

- [ ] **Step 1: Write the failing tests** against a scratch folder.
  - `test_missing_file`: `all` and `get` answer `Missing`.
  - `test_set_get_remove`: set two names; both read back; remove one; it is `Missing`, the other stays.
  - `test_values_survive`: names and values `he"llo\\x`, `caf\xc3\xa9`, `\xff\xfe\x01`, and a 64-character password read back byte for byte.
  - `test_damaged_file_is_error_and_kept`: file content `{bad`; `get` answers `Error`; `set`, `merge`, `replace` and `remove` return false; the file still holds `{bad`.
  - `test_wrong_shape_is_error`: content `[1]` answers `Error`; `{"a":1,"b":"x"}` answers `Ok` with only `b`.
  - `test_failed_write_keeps_old`: with a folder in place of `<kind>.json.tmp`, `set` returns false and the old value reads back.
  - `test_replace`: only the given names remain. `test_no_change_no_write`: setting the same value leaves the file's modification time alone.
- [ ] **Step 2:** Run `pio test -e native -f native/test_secrets`. Expected: build fails, `secrets.h` missing.
- [ ] **Step 3: Implement.** Plain `fopen()`. A `std::recursive_mutex` member around every method. Only `ENOENT` is `Missing`; a short read or files over 32 KB are `Error`. Write `<kind>.json.tmp`, check `fwrite` and `fclose`, then `rename()`. Bytes that are not valid UTF-8 cannot be JSON text: store such a name or value as `"hex:"` plus hex digits, and store a real text starting with `hex:` the same way. Never log a value.
- [ ] **Step 4:** Run the suite. Expected: PASS.
- [ ] **Step 5:** Commit: `secrets: add a store for name/value secrets`.

### Task 3: Move the key files on boot

**Files:**
- Create: `lib/utils/secrets_move.h`, `lib/utils/secrets_move.cpp`
- Modify: `src/main.cpp` (after `fsFlash.start()`, about line 278), `lib/meatloaf/service/cast/cast_airplay2_store.cpp:39-43`, `cast_adb.h:64`, `cast_adb_key.cpp:46`, `lib/meatloaf/network/sftp.cpp:85`, `lib/network-protocol/SSH.cpp:89`
- Test: `test/native/test_secrets/test_secrets.cpp`

**Interfaces:**
- Produces: `bool secretsMoveFiles(const std::string &sys_dir);` creates `<sys_dir>/secrets` and `<sys_dir>/secrets/ssh`, moves files, returns false when any move failed.
- New paths: `/.sys/secrets/airplay.json` (`.tmp`, `.bak`), `/.sys/secrets/adbkey` (`.tmp`), libssh folder `/.sys/secrets/ssh`.

- [ ] **Step 1: Write the failing tests**, each on a scratch `sys_dir`.
  - `test_move_all`: the five old files, `ssh/id_rsa` and `ssh/known_hosts` end up under `secrets/` with their contents; the old ones are gone; `ssh/` still exists.
  - `test_move_twice`: a second call returns true and changes nothing.
  - `test_existing_key_file_wins`: `secrets/adbkey` = `new`, `adbkey` = `old`: `new` stays, and the old file stays where it is.
  - `test_dropped_ssh_key_replaces`: `ssh/id_rsa` replaces `secrets/ssh/id_rsa`; `ssh/known_hosts` does not replace an existing one and is removed.
  - `test_move_resumes`: for every n, a folder where the first n files were already moved ends the same as `test_move_all`.
  - `test_nothing_to_move`: an empty `sys_dir` returns true and the folders exist.
- [ ] **Step 2:** Run `pio test -e native -f native/test_secrets`. Expected: FAIL, function missing.
- [ ] **Step 3: Implement** with `stat()`, `rename()`, `opendir()`. Read the whole folder listing before renaming. Skip subfolders.
- [ ] **Step 4: Wire it up.** Call `secretsMoveFiles(SYSTEM_DIR)` in `main.cpp` directly after the flash folders are created, log one line on failure, and change the paths listed above. The stores create `SECRETS_DIR` instead of `/.sys` before writing.
- [ ] **Step 5:** Run `test_secrets`, `test_webdav_util`, `test_cast`, `test_cast_hap`. Expected: PASS (`test_webdav_util` maps names from `ADB_KEY_PATH`; adjust its scratch helper).
- [ ] **Step 6:** Commit: `secrets: move the AirPlay, ADB and SSH keys to /.sys/secrets`.

### Task 4: Wi-Fi passwords

**Files:**
- Create: `lib/config/wifi_secrets.h`, `lib/config/wifi_secrets.cpp`
- Modify: `lib/config/fnConfig.h`, `fnc_load.cpp`, `fnc_save.cpp`, `fnc_wifi.cpp`, `fnc_general.cpp`
- Test: `test/native/test_secrets/test_wifi_secrets.cpp`

**Interfaces:**
- Consumes: `SecretsStore`.
- Produces:

```cpp
struct WifiSecret { std::string ssid; std::string *passphrase; };
enum class WifiTake { Unchanged, Moved, Failed };
// Load: a password in the list is stored; an empty one is filled in from the store.
// Moved: rewrite config.ini. Failed: a password could not be stored, keep it in the file.
WifiTake wifiSecretsTake(SecretsStore &store, std::vector<WifiSecret> &nets);
// Save: the store holds exactly these networks. False: config.ini must carry the passwords.
bool wifiSecretsPut(SecretsStore &store, const std::vector<WifiSecret> &nets);
```

- [ ] **Step 1: Write the failing tests.**
  - `test_take_moves_typed_password`: list `home`/`pw1`, empty store: `Moved`, store has it, list still holds `pw1`.
  - `test_take_fills_from_store`: list `home`/`""`, store `pw1`: `Unchanged`, list now `pw1`.
  - `test_typed_password_wins`: list `new`, store `old`: `Moved`, store `new`.
  - `test_current_and_stored_same_ssid`: current typed `new`, stored slot `old` for one SSID: the current one wins, both list entries become `new`.
  - `test_open_network`: no password anywhere: `Unchanged`, stays empty, nothing stored.
  - `test_take_store_error`: damaged `wifi.json`, typed password: `Failed`, list unchanged.
  - `test_put_drops_removed_networks`: store `a`, `b`; put `a`: only `a` remains.
  - `test_put_after_read_error_keeps_store`: damaged file, put `a`/`""`: returns false, file bytes unchanged.
- [ ] **Step 2:** Run `pio test -e native -f native/test_secrets`. Expected: FAIL.
- [ ] **Step 3: Implement** both functions.
- [ ] **Step 4: Use them in `fnConfig`.**
  - In memory passwords are always clear text. After the sections are read: when `encrypt_passphrase` is on, decrypt `_wifi.passphrase` once (stored networks are already clear text), set the option to 0 and count it as a change. The getters and `store_wifi_passphrase()` stop converting. `store_general_encrypt_passphrase()` and its getter have no callers left: remove them.
  - `load()`: call `wifiSecretsTake()` on the current network and all enabled stored ones, current first. When the result is `Moved`, or the option was on, set `_dirty` and call `save()` as the last thing `load()` does, after its SD-to-flash copy. Give `load()` one exit for this, so its early `return`s in the copy block do not skip it.
  - `save()`: call `wifiSecretsPut()` first. True: write `passphrase=` empty. False: write the passwords, as today. Write `encrypt_passphrase=0`.
  - When `fnconfig_on_spifs` is 0, `save()` writes only SD: after a move, also rewrite an existing flash `config.ini`.
  - Remove the commented-out debug lines that print a passphrase (`fnConfig.h:169`, `fnWiFi.cpp:299`).
- [ ] **Step 5:** Run `test_secrets`; build `lolin-d32-pro`. Expected: PASS, links.
- [ ] **Step 6:** Commit: `secrets: keep Wi-Fi passwords out of config.ini`.

### Task 5: Roku passwords

**Files:**
- Modify: `lib/config-ml/mlConfig.h`, `mlConfig.cpp`, `lib/meatloaf/service/cast/cast_roku.cpp:281-325`, `cast_roku.h`
- Create: `lib/config-ml/config_secrets.h`, `config_secrets.cpp`
- Test: `test/native/test_secrets/test_config_secrets.cpp`

**Interfaces:**
- Produces: `bool configTakeRokuPasswords(psram_json &root, SecretsStore &store);` stores each `cast.roku.<serial>.dev_password`, then erases that field and any object it leaves empty. True when `root` changed.

- [ ] **Step 1: Write the failing tests:** two serials move and the rest of `cast` (such as `last_device`) stays; a failed store leaves `root` unchanged and returns false; `cast`, `roku` or a serial that is a number or string is left alone without a crash; a second call returns false.
- [ ] **Step 2:** Run `test_secrets`. Expected: FAIL.
- [ ] **Step 3: Implement** and call it in `MeatloafConfig::load()` after `_config_hash` is taken, saving when it returns true. When SD supplied the config, also read the flash `config.json`, and rewrite it if the function changes it. If both hold a password for one serial, SD wins: process flash first.
- [ ] **Step 4:** `RokuDriver::savedPassword()` and `savePassword()` use `secrets().get/set/remove("roku", serial)`. Drop `s_pw_mutex`; the store locks itself.
- [ ] **Step 5:** Run `test_secrets` and `test_cast`; build `fujiloaf-rev0`. Expected: PASS, links.
- [ ] **Step 6:** Commit: `secrets: keep Roku passwords out of config.json`.

### Task 6: Documentation and proof on a running board image

**Files:**
- Create: `docs/secrets.md`
- Modify: `docs/cast-firetv.md:25,31`, `docs/cast-appletv.md:67-74`, `docs/cast-roku.md` (password), `docs/plans/2026-12-26-fnconfig-deprecation.md` (passwords now live in the secrets folder), `AGENTS.md` (lines on private key files, ADB key, AirPlay store, `secret.json`, Roku password), `lib/meatloaf/AGENTS.md:531`

- [ ] **Step 1:** Write `docs/secrets.md`: the table from the spec, how to reset each secret, typing a Wi-Fi password into `config.ini`, dropping an SSH key into `/.sys/ssh`, what an SD card no longer carries, going back to older firmware.
- [ ] **Step 2:** Update the other files. Check: `grep -rnE "\.sys/(adbkey|airplay\.json)" --include=*.md . | grep -v superpowers` lists only text about older firmware.
- [ ] **Step 3: Emulator** (skill `esp32-emulator`): boot an image whose flash holds the five old files, `ssh/id_rsa`, `config.ini` with a current and a stored network, and `config.json` with a Roku password. Check: everything is under `/.sys/secrets`; `config.ini` and `config.json` hold no password; `GET`, `PROPFIND`, `PUT`, `DELETE`, `MOVE` and `COPY` on `/.sys/secrets/wifi.json` answer 403; `cat` of it on the console is refused; a second boot moves nothing.
- [ ] **Step 4:** Run the whole native suite once and compare failures with `main`. Build `fujiloaf-rev0`, `lolin-d32-pro`, `esp32-s3-devkitc-1`; note `.flash.text` before and after.
- [ ] **Step 5:** Commit: `docs: describe the secrets folder`. Open the pull request with the SD card change in its first paragraph.
- [ ] **Step 6: On a real board (Jaime):** Wi-Fi connects after the update, a paired Apple TV or Fire TV still plays.
