# cast:// Fire TV over ADB Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Replace the Fire TV stub with a driver that plays YouTube links, local files and streams and controls playback over ADB (TCP 5555).

**Architecture:** A pure, natively tested layer (`cast_adb.h/.cpp`) encodes and decodes ADB messages, builds the Android public-key blob, builds shell commands and parses their output. A firmware layer holds the RSA key on internal flash (`cast_adb_key.h/.cpp`, mbedTLS) and an ADB session + driver (`cast_firetv.h/.cpp`) modelled on `ChromecastMSession`/`ChromecastDriver`.

**Tech Stack:** C++17, ESP-IDF 5.5 (mbedTLS, lwIP), Unity native tests (`pio test -e native -f native/test_cast`).

**Spec:** `docs/superpowers/specs/2026-12-05-cast-firetv-adb-design.md`

## Global Constraints

- Every new `.cpp` is wrapped whole in `#if !defined(DISABLE_CAST) && !defined(MIN_CONFIG)` with `// MEATLOAF-GATE`.
- Pure files (`cast_adb.*`) include no `esp_*`, `fnSystem.h`, mbedTLS or `device/iec` headers; they are added to `test/native/test_cast/engine_sources.cpp`. Static helpers need unique names (one translation unit).
- ADB port is always 5555. Session scheme `adb`, key `adb://<ip>:5555`.
- Bounds: 3 s per reply, 5 s per command, `play` 9 s. Pending authorisation is given up after 60 s.
- Key: RSA-2048, e = 65537, PEM at `/.sys/adbkey` on `fsFlash` ALWAYS (never `fnSDFAT`). Unparseable file -> log and regenerate. Generation never runs on the calling task.
- Error texts (exact, lowercase): `allow debugging on the tv`, `generating adb key, try again`, `seek not supported`, `fire tv can only step volume`, `no response`, `shell refused`.
- ESP-IDF is `-fno-exceptions`: no `std::stoi`; `malloc` + NULL checks for large buffers.
- Commit with no AI attribution. Never stage `include/version.h`.
- Builds: check `pgrep -fl "[p]io run"` first; `PATH=~/.platformio/penv/bin:$PATH pio run -e fujiloaf-rev0`; redirect output to a file, never pipe through `tail`.

## Review Focus

1. A TV that went to sleep or dropped the socket mid-session: the next command reconnects once within its bound instead of failing forever. (Task 5 test step: documented hardware check; logic pinned by `FireTvMSession::ensure()` reconnect path.)
2. Several media sessions in `dumpsys media_session` (YouTube in the background, VLC playing): status reports the ACTIVE one. (Task 3: `test_adb_media_session_picks_active`.)
3. A URL containing `'`, spaces or `&`: one shell argument, no injection. (Task 3: `test_adb_shell_quote`.)
4. The TV closing the shell stream at once (`CLSE` after `OPEN`): error `shell refused`, not a hang. (Task 1: `test_adb_take_message_*` covers framing; Task 5 maps an immediate `CLSE` to `shell refused`.)
5. A corrupt `/.sys/adbkey`: replaced, one new prompt, no crash. (Task 4 hardware check.)

---

### Task 1: ADB message codec

**Files:**
- Create: `lib/meatloaf/service/cast/cast_adb.h`, `lib/meatloaf/service/cast/cast_adb.cpp`
- Modify: `test/native/test_cast/engine_sources.cpp` (include `cast_adb.cpp`), `test/native/test_cast/test_cast.cpp`

**Interfaces:**
- Produces:
  - constants `ADB_CNXN 0x4e584e43`, `ADB_AUTH 0x48545541`, `ADB_OPEN 0x4e45504f`, `ADB_OKAY 0x59414b4f`, `ADB_WRTE 0x45545257`, `ADB_CLSE 0x45534c43`, `ADB_VERSION 0x01000001`, `ADB_MAXDATA 4096`, `ADB_AUTH_TOKEN 1`, `ADB_AUTH_SIGNATURE 2`, `ADB_AUTH_RSAPUBLICKEY 3`
  - `struct AdbMessage { uint32_t command, arg0, arg1; std::string data; };`
  - `std::string adbEncode(const AdbMessage &m);` — 24-byte LE header (`command, arg0, arg1, len, checksum = sum of data bytes, magic = command ^ 0xFFFFFFFF`) + data
  - `enum class AdbTake { Need, Message, Bad };`
  - `AdbTake adbTakeMessage(std::string &buf, AdbMessage &out, uint32_t max_data);` — consumes one whole message from the front of `buf`; `Bad` on wrong magic or length > `max_data`
  - `AdbMessage adbConnectMessage();` — CNXN, arg0 `ADB_VERSION`, arg1 `ADB_MAXDATA`, data `"host::meatloaf\0"` (NUL included)

- [ ] **Step 1: Write the failing tests** in `test_cast.cpp` and add them to `main`'s `RUN_TEST` list:
  - `test_adb_encode_header`: `adbEncode({ADB_OPEN, 1, 0, std::string("shell:x\0", 8)})` is 32 bytes; bytes 0-3 `4F 50 45 4E`; bytes 12-15 = 8; bytes 16-19 = sum of the 8 data bytes; bytes 20-23 = `~ADB_OPEN` LE.
  - `test_adb_take_message_whole_and_split`: encode two messages, concatenate; feed the first 10 bytes -> `Need`, buf unchanged; feed all -> `Message` twice with the right fields, buf empty after.
  - `test_adb_take_message_bad`: a header whose magic is wrong -> `Bad`; a header with length 5000 and `max_data` 4096 -> `Bad`.
  - `test_adb_connect_message`: command `ADB_CNXN`, arg0 `0x01000001`, arg1 4096, data `"host::meatloaf"` plus one NUL (15 bytes).
- [ ] **Step 2: Run** `PATH=~/.platformio/penv/bin:$PATH pio test -e native -f native/test_cast > /tmp/t.log 2>&1; grep -E "test_adb|FAIL|Error" /tmp/t.log` — expect a compile error (`cast_adb.h` missing).
- [ ] **Step 3: Implement** the interfaces above in `cast_adb.h/.cpp`.
- [ ] **Step 4: Run** the same command — expect all `test_adb_*` PASS and the suite still green.
- [ ] **Step 5: Commit** `feat(cast): ADB message codec`.

### Task 2: Android public-key blob

**Files:**
- Modify: `cast_adb.h/.cpp`, `test_cast.cpp`
- Create: `test/native/test_cast/fixtures/adbkey_fixture.h` (generated, see Step 1)

**Interfaces:**
- Produces:
  - `uint32_t adbN0Inv(uint32_t n0);` — `-(n0^-1) mod 2^32` (Newton iteration on the odd word)
  - `std::string adbPublicKeyBlob(const uint32_t n[64], const uint32_t rr[64], uint32_t e, const std::string &name);` — base64 of the 524-byte LE struct `{64, n0inv, n[64], rr[64], e}` (words little-endian, word 0 least significant), then `" " + name + "\0"`. `n0inv` is computed inside from `n[0]`.
  - `std::string adbBase64(const std::string &bytes);`

- [ ] **Step 1: Generate the fixture.** With openssl and python on the Mac: `openssl genrsa -out /tmp/k.pem 2048`, extract modulus (`openssl rsa -in /tmp/k.pem -noout -modulus`), compute in python `n0inv = (-pow(n, -1, 2**32)) % 2**32` and `rr = pow(2, 4096, n)`, and write `adbkey_fixture.h` holding `ADB_FIX_N[64]`, `ADB_FIX_RR[64]` (uint32 LE word order) and `ADB_FIX_BLOB` = the expected full blob string for name `meatloaf@cast` (base64 of the struct + `" meatloaf@cast"` + NUL). Keep the python one-off in the commit message, not the repo. Do not reuse `~/.android/adbkey`.
- [ ] **Step 2: Write failing tests** `test_adb_n0inv` (`adbN0Inv(ADB_FIX_N[0])` equals the fixture's n0inv; `(uint32_t)(n0 * n0inv) == 0xFFFFFFFF`) and `test_adb_public_key_blob` (`adbPublicKeyBlob(ADB_FIX_N, ADB_FIX_RR, 65537, "meatloaf@cast") == std::string(ADB_FIX_BLOB, sizeof(ADB_FIX_BLOB))` — length includes the final NUL), `test_adb_base64` (`"Man"`->`"TWFu"`, `"Ma"`->`"TWE="`, `"M"`->`"TQ=="`).
- [ ] **Step 3: Run** — expect FAIL (undefined functions).
- [ ] **Step 4: Implement.**
- [ ] **Step 5: Run** — PASS.
- [ ] **Step 6: Commit** `feat(cast): ADB public key blob`.

### Task 3: Shell commands and their output

**Files:** Modify `cast_adb.h/.cpp`, `test_cast.cpp`

**Interfaces:**
- Consumes: `CastMedia`, `CastStatus`, `CastState` (`cast_driver.h`).
- Produces:
  - `std::string adbShellQuote(const std::string &s);` — `'...'`, each `'` becomes `'\''`
  - `std::string adbPlayCommand(const CastMedia &m, bool typed);` — YouTube: `am start -a android.intent.action.VIEW -d 'https://www.youtube.com/watch?v=<id>'`; Url with `typed`: `... -d '<url>' -t '<type>'` where type is `m.content_type` if non-empty else `video/*`; `typed == false`: same without `-t` (the Silk fallback)
  - `enum class AdbAmResult { Ok, NoActivity, Error };`
  - `AdbAmResult adbClassifyAmStart(const std::string &out, std::string &err);` — `NoActivity` when output contains `unable to resolve Intent`; `Error` when any line starts with `Error:` (err = rest of that line, trimmed, lowercased); else `Ok`
  - `std::string adbKeyCommand(int keycode, int repeat);` — `input keyevent K K ...` (repeat clamped 1..25)
  - keycodes `ADB_KEY_PLAY 126, ADB_KEY_PAUSE 127, ADB_KEY_STOP 86, ADB_KEY_FF 90, ADB_KEY_REW 89, ADB_KEY_NEXT 87, ADB_KEY_PREV 88, ADB_KEY_VOL_UP 24, ADB_KEY_VOL_DOWN 25, ADB_KEY_MUTE 164`
  - `bool adbParseMediaSession(const std::string &dumpsys, CastStatus &out);` — split into session blocks (a block starts at a line whose trimmed text is followed by `package=` on a later line; simplest: split on lines containing `package=`); use the first block with `active=true` whose `state=PlaybackState {state=N` has N in {2,3,6,7}, else false. Map 3 Playing, 2 Paused, 6 Buffering, 7 Error; `position=` ms -> seconds (`/1000`, -1 if absent or negative); `duration=` in the same block -> seconds else -1; `out.source` = the block's `package=` value. Parse numbers with `strtol`.
  - `bool adbSilkFocused(const std::string &dumpsys_window);` — true when the `mCurrentFocus=` line contains `com.amazon.cloud9`
- Sample text for the tests (as found on Fire OS 7; re-checked on hardware in Task 6):
  ```
  Sessions Stack - have 2 sessions:
    YouTube (userId=0)
      package=com.amazon.firetv.youtube
      active=false
      state=PlaybackState {state=2, position=5000, buffered position=0, speed=0.0, updated=1, actions=0, custom actions=[], active item id=-1, error=null}
    VLC (userId=0)
      package=org.videolan.vlc
      active=true
      state=PlaybackState {state=3, position=62000, buffered position=0, speed=1.0, updated=1, actions=0, custom actions=[], active item id=-1, error=null}
  ```
  and `  mCurrentFocus=Window{1a2b u0 com.amazon.cloud9/com.amazon.slate.SlateActivity}`.

- [ ] **Step 1: Write failing tests:**
  - `test_adb_shell_quote`: `adbShellQuote("a b")=="'a b'"`; `adbShellQuote("it's")=="'it'\\''s'"`; `adbShellQuote("x&y;z")=="'x&y;z'"`.
  - `test_adb_play_command`: YouTube id `dQw4w9WgXcQ` -> exact string above; Url `http://h/a.mp3` with content_type `audio/mpeg`, typed -> ends with `-d 'http://h/a.mp3' -t 'audio/mpeg'`; empty content_type typed -> `-t 'video/*'`; typed false -> no `-t`.
  - `test_adb_classify_am_start`: `"Starting: Intent { act=android.intent.action.VIEW dat=http://h/a.mp4 }"` -> Ok; `"Starting: Intent {...}\nError: Activity not started, unable to resolve Intent { act=... }"` -> NoActivity; `"Error: Bad component name: x"` -> Error with err `bad component name: x`.
  - `test_adb_key_command`: `(127,1)`->`"input keyevent 127"`; `(24,3)`->`"input keyevent 24 24 24"`; `(24,40)` has 25 codes; `(24,0)` has 1.
  - `test_adb_media_session_picks_active`: sample -> true, Playing, position 62, duration -1, source `org.videolan.vlc`.
  - `test_adb_media_session_none`: only the inactive YouTube block -> false; empty string -> false.
  - `test_adb_silk_focused`: sample line -> true; `mCurrentFocus=Window{1 u0 com.amazon.tv.launcher/...}` -> false.
- [ ] **Step 2: Run** — FAIL. **Step 3: Implement.** **Step 4: Run** — PASS.
- [ ] **Step 5: Commit** `feat(cast): ADB shell commands and output parsing`.

### Task 4: RSA key store

**Files:** Create `lib/meatloaf/service/cast/cast_adb_key.h`, `cast_adb_key.cpp` (firmware only, not in the native suite)

**Interfaces:**
- Consumes: `adbPublicKeyBlob()` (Task 2); `fsFlash` (`fsFlash.h`, `file_open`, `create_path`).
- Produces (all thread-safe; a static mutex guards the key):
  - `enum class AdbKeyState { Ready, Generating, Failed };`
  - `AdbKeyState adbKeyEnsure();` — loads `/.sys/adbkey` once; if missing or unparseable (log it) starts ONE background generation task and returns `Generating`; returns `Generating` while it runs, `Ready` after, `Failed` if generation failed (next call retries).
  - `bool adbKeySign(const std::string &token, std::string &sig);` — `mbedtls_rsa_pkcs1_sign(ctx, ctr_drbg, MBEDTLS_MD_SHA1, 20, token, out)`; false unless Ready and token is 20 bytes; sig 256 bytes.
  - `std::string adbKeyPublicBlob();` — computes `rr = 2^4096 mod n` with `mbedtls_mpi`, words of `n`/`rr` little-endian, calls `adbPublicKeyBlob(n, rr, 65537, "meatloaf@cast")`; cached after first call.
- Generation task: `xTaskCreatePinnedToCore` on core 0, priority 3, stack 6144 (log the high-water mark at the end and adjust); `mbedtls_rsa_gen_key(ctx, ctr_drbg_random, &drbg, 2048, 65537)`, write PEM with `mbedtls_pk_write_key_pem` to `/.sys/adbkey` via `fsFlash.create_path("/.sys")` + `file_open(..., "w")`; the task deletes itself. Key and DRBG contexts live on the heap. Confirm `MBEDTLS_RSA_C`, `MBEDTLS_GENPRIME`, `MBEDTLS_PK_WRITE_C`, `MBEDTLS_PEM_WRITE_C` are enabled (esp_config / sdkconfig); if one is not, stop and report.

- [ ] **Step 1: Implement** the interfaces.
- [ ] **Step 2: Build** `pio run -e fujiloaf-rev0 > /tmp/b.log 2>&1; grep -E "error|Error|overflow|RAM:|Flash:" /tmp/b.log` — expect a clean link (the functions are unused until Task 5; that is fine).
- [ ] **Step 3: Commit** `feat(cast): ADB RSA key on internal flash`.

### Task 5: ADB session and Fire TV driver

**Files:**
- Create: `lib/meatloaf/service/cast/cast_firetv.h`
- Modify: `lib/meatloaf/service/cast/cast_firetv.cpp` (replace the stub), `cast_drivers.h` (protocol note: replace the DIAL/lounge paragraph with the ADB summary)

**Interfaces:**
- Consumes: Task 1 codec, Task 3 builders/parsers, Task 4 key API; `TCPMSession`, `SessionBroker::obtain<T>(host, port, timeout_ms)`, `MSession::hold()/unhold()/acquireIO()/releaseIO()`, `castResolveMedia` is already applied by `CASTMStream` before `play()` (the driver receives a resolved `CastMedia`).
- Produces:
  - `class FireTvMSession : public TCPMSession` — `getScheme()` `"adb"`; constructor sets `key = "adb://" + host + ":5555"`; recursive mutex (`lock(ms)`/`unlock()`) around every socket use including `keep_alive()`/`disconnect()`; `keep_alive()` takes the mutex with 0 wait (busy -> true) and answers `true` while authorisation is pending or the connection is up, `false` when the socket is gone.
  - `enum class AdbAuth { Ready, Pending, KeyNotReady, Failed };`
  - `AdbAuth FireTvMSession::ensure(int64_t deadline_ms);` — connect if needed; send CNXN; on `AUTH TOKEN` sign and send SIGNATURE; on a second TOKEN send RSAPUBLICKEY and mark pending (start time); while pending, read any queued message and become Ready on CNXN; pending older than 60 s -> drop the socket and start over (new prompt); a dead socket -> reconnect once within the bound.
  - `bool FireTvMSession::shell(const std::string &cmd, std::string &out, int64_t deadline_ms, std::string &err);` — OPEN `"shell:" + cmd + "\0"` with a new local id, wait OKAY (an immediate CLSE -> err `shell refused`), collect WRTE payloads answering each with OKAY, until CLSE; answer CLSE; output capped at 8192 bytes; messages for other local ids are discarded.
  - `class FireTvDriver : public CastDriver` — `play`, `pause`, `resume`, `stop`, `fastForward`, `rewind`, `next`, `previous`, `stepVolume`, `setMuted` as in the spec's command table; `seekTo`/`seekBy` -> `seek not supported`; `setVolume` -> `fire tv can only step volume`; `status()` -> `dumpsys media_session` via `adbParseMediaSession`, else `dumpsys window` and `adbSilkFocused` -> Playing / source `browser`, else Idle. `play` for Url: typed `am start`; on `NoActivity` run the untyped one; `Error` -> fail with its text. Holds the session for its life (`hold()` / `unhold()` in the destructor, re-pointed when a new session object is obtained), the same as `ChromecastDriver::acquire()`.
  - Auth mapping in every command: `KeyNotReady` -> `generating adb key, try again`; `Pending` -> `allow debugging on the tv`; `Failed` -> `no response`.
  - `makeFireTvDriver(const CastDevice &dev)` returns `std::make_shared<FireTvDriver>(dev)`.

- [ ] **Step 1: Implement.**
- [ ] **Step 2: Build** as in Task 4; then `xtensa-esp32-elf-size -A .pio/build/fujiloaf-rev0/firmware.elf | grep -E "flash.text|iram0"` — `.flash.text` must be under 3,342,304; record both numbers. Also run the native suite (Task 1 command) — still green.
- [ ] **Step 3: Commit** `feat(cast): Fire TV driver over ADB`.

### Task 6: Docs and hardware verification

**Files:** Modify `AGENTS.md` (Important Notes cast bullet: Fire TV now ADB; December entry), `lib/meatloaf/AGENTS.md` (Cast section: files, Fire TV paragraph replacing "stubs" for Fire TV), `docs/superpowers/specs/2026-12-05-cast-firetv-adb-design.md` only if hardware contradicts it.

- [ ] **Step 1: Update docs** with what Tasks 1-5 built, measured flash/IRAM, and the native count.
- [ ] **Step 2: Flash** fujiloaf-rev0 (stop the serial capture first) and, on the console: `cast://firetv (livingroom)` open, `play` a YouTube link -> expect `generating adb key, try again` first boot, then `allow debugging on the tv`. **Blocked here until the user presses Allow** on the living room TV; record what was seen and stop.
- [ ] **Step 3 (after Allow):** YouTube link plays; `pause`/`resume`/`stop` act; status shows state/position; a flash file and a web mp4/mp3 (note whether VLC/Kodi or Silk played them and what status shows); `vol +2`, `mute`; reboot the board -> no new prompt (key persisted); power the TV off mid-session -> next command fails within 5 s then recovers when it is back. Correct the Task 3 sample text in the tests if the real `dumpsys` differs.
- [ ] **Step 4: Commit** `docs(cast): Fire TV over ADB` and release the serial capture.
