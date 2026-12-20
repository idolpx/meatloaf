# cast:// AirPlay (stage 1) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Play and control a link on an AirPlay 1 receiver (Apple TV 2nd/3rd gen, no pairing) through `cast://`, and show each AirPlay receiver's model.

**Architecture:** A pure protocol unit (`cast_airplay_proto`) builds requests and parses responses and is tested natively; an `AirPlayMSession` keeps ONE TCP connection per receiver (AirPlay 1 receivers stop playback when the connection that sent `/play` closes) and holds itself while media plays; `AirPlayDriver` maps the cast verbs onto it. Discovery keeps the `model` TXT value and the console `ls` prints it.

**Tech Stack:** C++17, ESP-IDF 5.5 / PlatformIO, `TCPMSession`/`MeatSocket`, SessionBroker, Unity native tests (`test_cast`).

**Spec:** `docs/superpowers/specs/2026-12-07-cast-airplay-design.md`

## Global Constraints

- Every request carries `User-Agent: MediaControl/1.0` and `X-Apple-Session-ID: <uuid>`, one UUID per session.
- Bounds: 3 s per reply, 5 s per command, `play` 9 s. Deadlines are absolute `esp_timer` milliseconds; a loop tests the deadline at its top.
- Error strings, exactly: `airplay pairing not supported yet` (401, 403, 470); `this airplay receiver cannot play links` (404 or 501 answering `/play`); `youtube not supported on airplay`; `not supported` (volume, next, prev); any other HTTP failure `airplay http <code>`.
- Every socket use is under the session's recursive mutex; `keep_alive()` takes it with a zero wait and returns true when busy.
- New `.cpp` files carry the `// MEATLOAF-GATE` + `#if !defined(DISABLE_CAST) && !defined(MIN_CONFIG)` wrapper.
- Removing `cast_appletv.cpp` needs `.pio/build/<env>/CMakeCache.txt` deleted before the next build.
- Never stage `include/version.h`. No AI attribution in commits.
- Build with `PATH=~/.platformio/penv/bin:$PATH pio`, check `pgrep -fl "[p]io run"` first, redirect output to a file.

## Review Focus

1. A link the receiver cannot decode (1080p on a 2nd gen): status must leave `buffering`/`playing` and report idle or an error once the receiver gives up, never sit on `playing` forever. Pinned by `test_airplay_info_failed_load_is_idle` (Task 2).
2. The receiver closed the idle HTTP connection between two commands: the next command reconnects once and succeeds. Hardware check in Task 4.
3. A live radio stream (duration 0 or `inf`): status shows an empty duration and `seek +30` does not clamp to 0. Pinned by `test_airplay_info_live_stream` and `test_airplay_seek_target` (Task 2).
4. A response arriving in pieces (headers in one read, body in the next): the parser waits for the whole body. Pinned by `test_airplay_response_incomplete` (Task 2).
5. Receiver unplugged mid-session: the next command errors within its 5 s budget. Hardware check in Task 4.

---

### Task 1: Receiver model in discovery and console `ls`

**Files:**
- Modify: `lib/meatloaf/service/cast/cast_driver.h` (`CastDevice`)
- Modify: `lib/meatloaf/service/cast/cast_command.cpp` (`castDedupeByIp`)
- Modify: `lib/meatloaf/service/cast.cpp` (mDNS loop, `getNextFileInDir`)
- Modify: `lib/meatloaf/meatloaf.h` (MFile, beside `media_dir`)
- Modify: `lib/console/Commands/VFSCommands.cpp:336` (`ls` entry line)
- Test: `test/native/test_cast/test_cast.cpp`

**Interfaces:**
- Produces: `std::string CastDevice::model;` (empty unless the receiver announced one); `std::string MFile::note;` (free text the console `ls` prints after the name; empty for every other filesystem).

- [ ] **Step 1: Write the failing test** `test_dedupe_keeps_model_from_airplay_entry`: two devices with ip `192.168.1.153`, first `{name "roku ultra", type Roku}`, second `{name "Roku Ultra", type AppleTV, model "4670X"}`; after `castDedupeByIp` one entry remains, type Roku, model `"4670X"`. A second case: kept entry already has model `"A"`, other has `"B"` → stays `"A"`.
- [ ] **Step 2: Run** `pio test -e native -f native/test_cast` → compile error (no `model` member).
- [ ] **Step 3: Implement**: add `model` to `CastDevice`; in `castDedupeByIp` a kept entry with empty `model` takes the dropped one's (same rule names already follow). In the mDNS loop, `_airplay` answers set `d.model = mdnsTxt(r, "model")`. Add `MFile::note`. `getNextFileInDir` sets `f->note = d.model`. `ls` prints `  <note>` after the quoted name when `note` is non-empty.
- [ ] **Step 4: Run** `test_cast` → all pass.
- [ ] **Step 5: Commit** `feat(cast): keep the AirPlay model and show it in console ls`.

### Task 2: AirPlay protocol unit (pure)

**Files:**
- Create: `lib/meatloaf/service/cast/cast_airplay_proto.h`, `cast_airplay_proto.cpp`
- Modify: `test/native/test_cast/engine_sources.cpp` (include the new .cpp), `test/native/test_cast/test_cast.cpp`

**Interfaces:**
- Produces:
  - `std::string airplayRequest(const std::string &method, const std::string &path, const std::string &session_id, const std::string &body = "", const std::string &content_type = "")` - full HTTP/1.1 request text: request line, `User-Agent: MediaControl/1.0`, `X-Apple-Session-ID`, `Content-Type` when given, `Content-Length` always, blank line, body.
  - `std::string airplayPlayBody(const std::string &url)` - `"Content-Location: " + url + "\nStart-Position: 0\n"`.
  - `bool airplayParseResponse(const std::string &buf, int &code, std::string &body, size_t &consumed)` - false until status line, headers and `Content-Length` bytes of body are all in `buf` (no `Content-Length` = empty body); `consumed` = bytes used.
  - `bool airplayParseScrub(const std::string &body, double &duration, double &position)`.
  - `bool airplayParsePlaybackInfo(const std::string &plist, CastStatus &st)` - fills state, position, duration (whole seconds, -1 unknown); false on a body that is not a plist.
  - `int32_t airplaySeekTarget(double position, double duration, int32_t delta)` - `position + delta`, not below 0, not above duration when duration > 0.
  - `std::string airplayHttpError(int code, const std::string &path)` - the Global Constraints strings.

- [ ] **Step 1: Write the failing tests**:
  - `test_airplay_request_play`: `airplayRequest("POST","/play","S1",airplayPlayBody("http://h/a.mp4"),"text/parameters")` starts with `"POST /play HTTP/1.1\r\n"`, contains `"X-Apple-Session-ID: S1\r\n"`, `"User-Agent: MediaControl/1.0\r\n"`, `"Content-Type: text/parameters\r\n"`, `"Content-Length: 51\r\n"` and ends with `"\r\n\r\nContent-Location: http://h/a.mp4\nStart-Position: 0\n"`.
  - `test_airplay_request_no_body`: `airplayRequest("POST","/stop","S1")` contains `"Content-Length: 0\r\n"`, no `Content-Type`.
  - `test_airplay_response_complete`: `"HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nhello"` + `"HTTP/1.1"` → true, code 200, body `hello`, consumed 43; `"HTTP/1.1 404 Not Found\r\n\r\n"` → true, 404, empty body.
  - `test_airplay_response_incomplete`: the 200 response cut after `"hel"` → false; cut inside the headers → false.
  - `test_airplay_scrub`: `"duration: 596.458333\nposition: 12.250000\n"` → 596.458333 / 12.25; `""` → false.
  - `test_airplay_info_playing`: plist dict with `duration` real 596.458, `position` real 12.7, `rate` real 1, `readyToPlay` true → Playing, 12, 596.
  - `test_airplay_info_paused`: rate `<integer>0</integer>`, readyToPlay true, duration 596 → Paused.
  - `test_airplay_info_buffering`: duration 596, rate 0, `playbackBufferEmpty` true, readyToPlay false → Buffering.
  - `test_airplay_info_idle`: `<dict/>` and `<dict></dict>` → Idle, -1, -1.
  - `test_airplay_info_failed_load_is_idle`: dict with `readyToPlay` false and no `duration` → Idle.
  - `test_airplay_info_live_stream`: duration `<real>0</real>` (and a second case `<string>inf</string>`), rate 1, position 30 → Playing, position 30, duration -1.
  - `test_airplay_info_not_plist`: `"garbage"` → false.
  - `test_airplay_seek_target`: (12, 596, +30) → 42; (590, 596, +30) → 596; (10, 596, -30) → 0; (30, 0, +30) → 60; (30, -1, -60) → 0.
  - `test_airplay_http_error`: (401,"/play") and (470,"/rate?value=1.000000") → `airplay pairing not supported yet`; (404,"/play") and (501,"/play") → `this airplay receiver cannot play links`; (404,"/scrub") → `airplay http 404`; (500,"/play") → `airplay http 500`.
- [ ] **Step 2: Run** `test_cast` → compile/link failure (functions missing).
- [ ] **Step 3: Implement** the six functions in `cast_airplay_proto.cpp`. The plist reader is a key scan: for each `<key>name</key>`, read the next element (`<real>`, `<integer>`, `<string>`, `<true/>`, `<false/>`); no general plist library.
- [ ] **Step 4: Run** `test_cast` → all pass.
- [ ] **Step 5: Commit** `feat(cast): AirPlay 1 request building and response parsing`.

### Task 3: AirPlay session and driver

**Files:**
- Create: `lib/meatloaf/service/cast/cast_airplay.h`, `cast_airplay.cpp`
- Delete: `lib/meatloaf/service/cast/cast_appletv.cpp` (its `makeAppleTvDriver()` moves to `cast_airplay.cpp`)
- Modify: `lib/meatloaf/service/cast/cast_drivers.h` (protocol notes: replace the Apple TV paragraph)

**Interfaces:**
- Consumes: Task 2 functions; `CastDevice::model` (Task 1); `TCPMSession`, `SessionBroker::obtain<T>()`, `MSession::hold()/unhold()`.
- Produces: `class AirPlayMSession : public TCPMSession` (scheme `airplay`, key `airplay://<ip>:<port>`) with
  `bool lock(uint32_t wait_ms); void unlock();`
  `bool request(const std::string &method, const std::string &path, const std::string &body, const std::string &content_type, int &code, std::string &resp, std::string &err, int64_t deadline_ms);` - one reconnect when the connection is found dead before any reply byte;
  `void playing(bool on);` - hold on true (once), unhold on false;
  `bool keep_alive() override;` - when held, `GET /playback-info`; an idle answer calls `playing(false)`.
  `class AirPlayDriver : public CastDriver` and `std::shared_ptr<CastDriver> makeAppleTvDriver(const CastDevice &)`.

- [ ] **Step 1: Implement `AirPlayMSession`** after `FireTvMSession` (recursive mutex, `lost_` flag, deadline loops). The session ID is a random UUID made once in the constructor. `connect()` logs `airplay <ip>: <name> model <model>`; the driver passes name and model in with `setLabel(name, model)` right after `obtain`. Keep-alive interval 4 s.
- [ ] **Step 2: Implement `AirPlayDriver`**: `play` refuses `CastMedia::YouTube`, sends `POST /play` with `airplayPlayBody`, then polls `/playback-info` every 500 ms until a duration appears or the 9 s budget ends (either is Ok), then `playing(true)`. `pause`/`resume` → `/rate?value=0.000000` / `1.000000`; `stop` → `/stop` then `playing(false)`; `seekTo(n)` → `POST /scrub?position=<n>.000000`; `seekBy`/`fastForward`/`rewind` → `GET /scrub`, `airplaySeekTarget`, `POST /scrub`. `status` → `/playback-info`; an idle answer calls `playing(false)`; source = last link played. Volume, next, prev: base-class `not supported`. Non-2xx answers → `airplayHttpError`.
- [ ] **Step 3: Delete `cast_appletv.cpp`**, delete `.pio/build/fujiloaf-rev0/CMakeCache.txt`, build `fujiloaf-rev0` → SUCCESS; record `.flash.text` and IRAM from `xtensa-esp32-elf-size -A`.
- [ ] **Step 4: Run** `test_cast` → all pass (nothing natively compiled changed, proves the unit still links).
- [ ] **Step 5: Commit** `feat(cast): AirPlay 1 driver (Apple TV 2/3, no pairing)`.

### Task 4: Hardware verification and docs

**Files:**
- Modify: `AGENTS.md` (cast section: AirPlay driver, model, hardware results), `lib/meatloaf/AGENTS.md` (cast file map)
- Create (once an Apple TV answers): `test/native/test_cast/fixtures/airplay_playback_info_*.plist` captured from the device, plus a `test_cast` case parsing each.

- [ ] **Step 1: Flash fujiloaf-rev0** (stop any serial capture first) and run `ls cast://` on the console → the Rokus and the LG list with their models (`4670X`, `3820R2`, `OLED55B6EUA.DUSQDJR`).
- [ ] **Step 2: With the Apple TV on the network** (AirPlay on, device verification off), from the console then a C64: play the 720p mp4 (`https://test-videos.co.uk/vids/bigbuckbunny/mp4/h264/720/Big_Buck_Bunny_720_10s_1MB.mp4`), the 1080p mp4 (must end in idle/error on a 2nd gen, never hang), the SLAY Radio stream; `pause`, `resume`, `seek 60`, `seek -10`, `ff 30`, `rew 20`, `stop`, each confirmed in the next status; a YouTube link → `youtube not supported on airplay`; `OPEN 2,8,2,"cast://<name>#<mp4>"` then `CLOSE 2` → still playing 30 s later; wait 60 s idle between two commands → second still works (Review Focus 2); unplug the Apple TV network mid-play → next command errors within 5 s (Review Focus 5).
- [ ] **Step 3: Capture** `/playback-info` bodies (playing, paused, idle) from the serial log into fixtures and add a `test_cast` case for each; run `test_cast` → all pass.
- [ ] **Step 4: Document** results and any protocol surprises in `AGENTS.md`; commit `docs(cast): AirPlay driver hardware results`.
