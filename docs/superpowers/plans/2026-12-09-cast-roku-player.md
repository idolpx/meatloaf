# cast:// Roku Meatloaf Player and images on every player — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Non-YouTube links play on a Roku through Meatloaf's own channel ("Meatloaf Player"), which Meatloaf installs itself, and every player that can show a picture shows image links.

**Architecture:** A small SceneGraph channel (Video / Audio / Poster nodes) is compiled into the firmware as a byte array. The Roku driver checks Developer Mode and the installed version, uploads the channel to the Roku's developer installer when needed, launches it with the link, and drives it with ECP input events (which also gives Roku seeking). Link type (video / audio / image / unknown) comes from one extension table in `cast_command.cpp`; each driver acts on it.

**Tech Stack:** ESP-IDF C++ (`esp_http_client`), BrightScript / SceneGraph, Unity native tests (`test_cast`), Python 3 for the channel build script.

**Spec:** `docs/superpowers/specs/2026-12-09-cast-roku-player-design.md`

## Global Constraints

- Every new source file starts with the GPL v3 header from AGENTS.md (`//` in C++, `#` in Python, `'` in BrightScript, `<!-- -->` in XML); generated files (the zip byte array header) need none.
- All cast code stays inside `#if !defined(DISABLE_CAST) && !defined(MIN_CONFIG) // MEATLOAF-GATE`.
- Pure (no ESP-IDF) helpers go in `*_xml.cpp` / `cast_command.cpp` / `*_proto.cpp` and are natively tested in `test/native/test_cast`; HTTP stays in the driver `.cpp`.
- ESP-IDF is `-fno-exceptions`: no `std::stoi`/`std::stof`, no throwing nlohmann calls (use `json_str()`/`json_object_at()`).
- Every Roku request has an absolute deadline; `ROKU_HTTP_TIMEOUT_MS` (3000) per request as today.
- Exact status texts (spec): `roku: turn on developer mode, password meatloaf`, `roku developer password rejected: install <password>`, `roku player install failed`, `not supported for images`, `airplay shows jpeg images only`, `sonos cannot show images`.
- Default developer password: `meatloaf`; developer user name: `rokudev`.
- Password config key: `config.json` → `cast.roku.<serial>.dev_password`; written only after a successful install with a non-default password; removed by a successful install with `meatloaf`.
- Channel id on the Roku: `dev`; channel name: `Meatloaf Player`; launch/input parameters `u`, `t` (`v`/`a`/`i`), `seek`, `cmd` (`pause`/`resume`/`stop`).
- Never send the Developer Mode key sequence.
- Native test command: `PATH=~/.platformio/penv/bin:$PATH pio test -e native -f native/test_cast` (redirect to a file; never pipe into `tail`).
- Firmware build: check `pgrep -fl "[p]io run"` first; `PATH=~/.platformio/penv/bin:$PATH pio run -e fujiloaf-rev0` redirected to a file.
- Never stage `include/version.h`. No AI attribution in commits.

## Review Focus

1. A password with spaces, mixed case or `&`/`=` (`install My Pass&1`, `#c=install%20My%20Pass`) must reach the installer exactly as typed — pinned in Task 2.
2. A link with its own query string (`https://x/v.mp4?a=1&b=2`) must survive as ONE `u` parameter — pinned in Task 4.
3. A Roku whose `dev` slot holds someone else's sideloaded channel must get Meatloaf Player reinstalled, not driven — pinned in Task 4.
4. An install that answers 200 with a failure message in the body (`Install Failure: ...`) must be an error, and `Identical to previous version` a success — pinned in Task 4.
5. Uppercase extensions and query strings (`HTTPS://x/Tree.JPG?w=1`) must still be images — pinned in Task 1.

---

### Task 1: Media kind (video / audio / image / unknown) and the drivers that only need the type

**Files:**
- Modify: `lib/meatloaf/service/cast/cast_driver.h` (CastMedia)
- Modify: `lib/meatloaf/service/cast/cast_command.h`, `cast_command.cpp` (`castContentType`, `castResolveMedia`)
- Modify: `lib/meatloaf/service/cast/cast_sonos_xml.cpp` (`sonosPlayUri`)
- Test: `test/native/test_cast/test_cast.cpp`

**Interfaces:**
- Produces: `enum class CastKind { Unknown, Video, Audio, Image };` in `cast_driver.h`; `CastMedia` gains `CastKind media = CastKind::Unknown;` (`audio` stays and equals `media == CastKind::Audio`).
- Produces: `std::string castContentType(const std::string &path, CastKind &kind);` — replaces the `bool &audio` form; an unknown extension returns `"video/mp4"` with `kind = CastKind::Unknown` (today's default type kept for the other drivers).

- [ ] **Step 1: Write the failing tests**

```cpp
void test_content_type_images()
{
    CastKind k;
    TEST_ASSERT_EQUAL_STRING("image/jpeg", castContentType("/a/tree.jpg", k).c_str());
    TEST_ASSERT_TRUE(k == CastKind::Image);
    TEST_ASSERT_EQUAL_STRING("image/jpeg", castContentType("/a/Tree.JPEG", k).c_str());
    TEST_ASSERT_EQUAL_STRING("image/png", castContentType("/a/b.png", k).c_str());
    TEST_ASSERT_EQUAL_STRING("image/gif", castContentType("/a/b.gif", k).c_str());
    TEST_ASSERT_EQUAL_STRING("image/bmp", castContentType("/a/b.bmp", k).c_str());
    TEST_ASSERT_EQUAL_STRING("image/webp", castContentType("/a/b.webp", k).c_str());
    TEST_ASSERT_EQUAL_STRING("audio/mpeg", castContentType("/a/b.mp3", k).c_str());
    TEST_ASSERT_TRUE(k == CastKind::Audio);
    TEST_ASSERT_EQUAL_STRING("video/mp4", castContentType("/a/b.mp4", k).c_str());
    TEST_ASSERT_TRUE(k == CastKind::Video);
    TEST_ASSERT_EQUAL_STRING("video/mp4", castContentType("/mp3-128", k).c_str());
    TEST_ASSERT_TRUE(k == CastKind::Unknown);
}

void test_resolve_media_image_with_query()
{
    CastMedia m; std::string err;
    TEST_ASSERT_TRUE(castResolveMedia("HTTPS://x.org/Tree.JPG?w=1", "1.2.3.4", {}, nullptr, m, err));
    TEST_ASSERT_TRUE(m.media == CastKind::Image);
    TEST_ASSERT_EQUAL_STRING("image/jpeg", m.content_type.c_str());
    TEST_ASSERT_FALSE(m.audio);
    TEST_ASSERT_TRUE(castResolveMedia("https://x.org/live/mp3-128", "1.2.3.4", {}, nullptr, m, err));
    TEST_ASSERT_TRUE(m.media == CastKind::Unknown);
}

void test_sonos_refuses_images()
{
    CastMedia m; m.value = "http://x/a.jpg"; m.media = CastKind::Image; m.content_type = "image/jpeg";
    std::string uri, err;
    TEST_ASSERT_FALSE(sonosPlayUri(m, uri, err));
    TEST_ASSERT_EQUAL_STRING("sonos cannot show images", err.c_str());
}

void test_firetv_image_is_typed()
{
    CastMedia m; m.value = "http://x/a.png"; m.media = CastKind::Image; m.content_type = "image/png";
    TEST_ASSERT_EQUAL_STRING("am start -a android.intent.action.VIEW -d 'http://x/a.png' -t 'image/png'",
                             adbPlayCommand(m, true).c_str());
}
```

Register all four with `RUN_TEST` in `main`. Update existing callers of the old `castContentType(path, bool&)` in the tests if any.

- [ ] **Step 2: Run — expect build failure (`CastKind` undeclared)**

Run: `PATH=~/.platformio/penv/bin:$PATH pio test -e native -f native/test_cast > /tmp/t1.log 2>&1; grep -E "error|FAIL|Tests" /tmp/t1.log | head`
Expected: compile error naming `CastKind`.

- [ ] **Step 3: Implement**

Add `CastKind` and the field; change the table in `castContentType()` to carry a `CastKind` per row and add the six image rows (`jpg`,`jpeg` → `image/jpeg`; `png`; `gif`; `bmp`; `webp`); set both `out.media` and `out.audio` in `castResolveMedia()` (both call sites). `sonosPlayUri()` fails with `sonos cannot show images` when `m.media == CastKind::Image`. `adbPlayCommand()` needs no change (test pins it).

- [ ] **Step 4: Run — expect all `test_cast` cases PASS**

Same command. Expected: `0 Failures`.

- [ ] **Step 5: Commit**

```bash
git add lib/meatloaf/service/cast/cast_driver.h lib/meatloaf/service/cast/cast_command.* lib/meatloaf/service/cast/cast_sonos_xml.cpp test/native/test_cast/test_cast.cpp
git commit -m "feat(cast): links know if they are video, audio, image or unknown"
```

---

### Task 2: The `install <password>` command

**Files:**
- Modify: `lib/meatloaf/service/cast/cast_command.h/.cpp` (`CastVerb`, `castParseCommand`)
- Modify: `lib/meatloaf/service/cast/cast_driver.h` (virtual)
- Modify: `lib/meatloaf/service/cast/cast_stream.cpp` (dispatch)
- Test: `test/native/test_cast/test_cast.cpp`

**Interfaces:**
- Produces: `CastVerb::Install`; `CastCommand::arg` holds the password exactly as typed (rest of the line after the verb, trimmed at both ends only).
- Produces: `virtual CastResult installPlayer(const std::string &password) { return CastResult::Fail("not supported"); }` on `CastDriver`.

- [ ] **Step 1: Write the failing tests**

```cpp
void test_parse_install_keeps_password()
{
    CastCommand c; std::string err;
    TEST_ASSERT_TRUE(castParseCommand("INSTALL My Pass&1=x", c, err));
    TEST_ASSERT_TRUE(c.verb == CastVerb::Install);
    TEST_ASSERT_EQUAL_STRING("My Pass&1=x", c.arg.c_str());
    TEST_ASSERT_FALSE(castParseCommand("install", c, err));
    TEST_ASSERT_EQUAL_STRING("install needs a password", err.c_str());
}

void test_open_target_install_is_decoded()
{
    CastOpenTarget t;
    castParseOpenTarget("roku ultra#c=install%20My%20Pass", t);
    CastCommand c; std::string err;
    TEST_ASSERT_TRUE(castParseCommand(t.control, c, err));
    TEST_ASSERT_EQUAL_STRING("My Pass", c.arg.c_str());
}

void test_stream_install_dispatch()
```

`test_stream_install_dispatch`: follow the pattern of `test_stream_next_prev_dispatch` (a fake driver recording calls): write `install secret\r`, assert the fake's `installPlayer` received `"secret"`; with the default `CastDriver` behaviour the status line carries `error,,,"not supported"`.

- [ ] **Step 2: Run — expect compile failure (`CastVerb::Install`)**
- [ ] **Step 3: Implement** — parse `install` (lower-cased verb only), empty argument → `install needs a password`; add the virtual; dispatch `case CastVerb::Install: r = driver_->installPlayer(c.arg); break;`.
- [ ] **Step 4: Run — expect PASS (`0 Failures`)**
- [ ] **Step 5: Commit** — `feat(cast): install <password> command`

---

### Task 3: The Meatloaf Player channel, its build script, the embedded zip and the help page

**Files:**
- Create: `tools/roku-player/manifest`, `tools/roku-player/source/main.brs`, `tools/roku-player/components/MainScene.xml`
- Create: `tools/roku-player/build.py`
- Create (generated, committed): `lib/meatloaf/service/cast/cast_roku_player_zip.h`
- Create: `docs/cast-roku.md` (help page)

**Interfaces:**
- Produces (generated header): `static const uint8_t ROKU_PLAYER_ZIP[] = {...};`, `static const size_t ROKU_PLAYER_ZIP_LEN`, `#define ROKU_PLAYER_VERSION "1.0.1"` (major.minor.build from the manifest — what `/query/apps` reports).

- [ ] **Step 1: Write the channel**

`manifest`: `title=Meatloaf Player`, `major_version=1`, `minor_version=0`, `build_version=1`, `ui_resolutions=fhd`.
Behaviour (spec "Decided" → Channel behaviour; the spike in the spec's Measured section is the reference):
- `main.brs` `Main(args)`: create the screen and `MainScene`, an `roInput` on the same port; hand `args` and every `roInputEvent.GetInfo()` to the scene field `cmd` after `resolveType()`.
- `resolveType(c)` in `main.brs` (render thread may not do network): when `c.u` is set and `c.t` is missing, ask the server for the Content-Type with `roUrlTransfer` (`ca-bundle` certificates, HEAD, then GET with `Range: bytes=0-0` if HEAD fails or has no type), 5 s bound; `image/*` → `i`, `audio/*` or `application/ogg` → `a`, else `v`.
- `MainScene.xml`: full-screen `Video` (1920×1080), `Audio`, full-screen `Poster` (`scaleToFit`); a new `u` stops all three first; `t=i` sets `Poster.uri`, `t=a` plays on `Audio`, else `Video` with `streamFormat` `hls` for `.m3u8`, `mp4` for `.mp4`; `seek` / `cmd` act on the current Video/Audio node and are ignored while an image shows.

- [ ] **Step 2: Write `build.py`** — zips `manifest`, `source/`, `components/` with fixed timestamps (deterministic bytes), writes the header above (no license header: generated). Usage: `python3 tools/roku-player/build.py`.

- [ ] **Step 3: Build and check**

Run: `python3 tools/roku-player/build.py && grep -c "0x" lib/meatloaf/service/cast/cast_roku_player_zip.h && python3 tools/roku-player/build.py && git status --short lib/meatloaf/service/cast/cast_roku_player_zip.h`
Expected: a count > 0, and after the second run the header is unchanged from the first (deterministic).

- [ ] **Step 4: Install by hand on the Roku Ultra (192.168.1.153, Developer Mode on, password `meatloaf`) and check all three kinds**

Run: `curl --digest -u rokudev:meatloaf -F mysubmit=Install -F archive=@<zip> http://192.168.1.153/plugin_install` (have `build.py` also leave the zip at `.pio/roku-player.zip`), then `launch/dev` with an mp4 (`t=v`), Radio Paradise `https://stream.radioparadise.com/mp3-128` with NO `t`, and `https://picsum.photos/id/1015/1280/720.jpg` with NO `t`.
Expected: `Install Success`; `/query/media-player` `state="play"` for the video and the stream; `/query/active-app` `dev` for the image, and the user confirms the picture shows.

- [ ] **Step 5: Write `docs/cast-roku.md`** — what it is, the Developer Mode steps exactly as in the spec's Goals, `install <password>` for a different password, the status messages.

- [ ] **Step 6: Commit** — `feat(cast): Meatloaf Player Roku channel, embedded in the firmware`

---

### Task 4: Roku pure helpers

**Files:**
- Modify: `lib/meatloaf/service/cast/cast_roku_xml.h/.cpp`
- Test: `test/native/test_cast/test_cast.cpp`

**Interfaces (all produced):**
- `bool rokuDeveloperEnabled(const std::string &device_info_xml);`
- `std::string rokuSerialNumber(const std::string &device_info_xml);` (`<serial-number>`; empty if absent)
- `std::string rokuPlayerVersion(const std::string &apps_xml);` — version of `<app id="dev" ...>Meatloaf Player</app>`; `""` when there is no `dev` app or its name differs.
- `bool rokuPlayerIsCurrent(const std::string &xml);` — true when `xml` (media-player OR active-app answer) names id `dev` and `Meatloaf Player`.
- `std::string rokuLaunchPath(const CastMedia &m);` — YouTube: today's `/launch/837?contentId=...&mediaType=movie`; Url: `/launch/dev?u=<rokuPercentEncode(link)>` plus `&t=v|a|i` from `m.media` (no `t` for `Unknown`). Replaces `rokuPlayPath()`; `/input/15985` disappears.
- `std::string rokuInputSeek(int32_t sec);` → `/input?seek=<sec>`; `std::string rokuInputCmd(const char *cmd);` → `/input?cmd=<cmd>`.
- `std::string rokuInstallBody(const std::string &boundary, const uint8_t *zip, size_t len);` — multipart: field `mysubmit` = `Install`, file field `archive` filename `meatloaf-player.zip`, `application/octet-stream`.
- `CastResult rokuInstallResult(int http_code, const std::string &body);` — 401 → `roku developer password rejected: install <password>`; 2xx with `Install Success` or `Identical to previous version` → Ok; anything else → `roku player install failed`.

- [ ] **Step 1: Write the failing tests** (fixtures are today's captured answers)

```cpp
static const char *DEVINFO_ON = "<device-info><serial-number>YJ000A596013</serial-number><developer-enabled>true</developer-enabled></device-info>";
static const char *APPS_OURS = "<apps><app id=\"12\" type=\"appl\" version=\"5.2.1\">Netflix</app><app id=\"dev\" type=\"appl\" version=\"1.0.1\">Meatloaf Player</app></apps>";
static const char *APPS_OTHER = "<apps><app id=\"dev\" type=\"appl\" version=\"2.0.0\">Some Dev Channel</app></apps>";
static const char *MP_OURS = "<player state=\"play\" error=\"false\"><plugin id=\"dev\" name=\"Meatloaf Player\" bandwidth=\"1 bps\" /><position>1054 ms</position><duration>7927959 ms</duration></player>";
static const char *ACTIVE_OURS = "<active-app><app id=\"dev\" type=\"appl\" version=\"1.0.1\" ui-location=\"dev\">Meatloaf Player</app></active-app>";

void test_roku_device_info()  // enabled true/false, serial "YJ000A596013", missing serial -> ""
void test_roku_player_version()
{
    TEST_ASSERT_EQUAL_STRING("1.0.1", rokuPlayerVersion(APPS_OURS).c_str());
    TEST_ASSERT_EQUAL_STRING("", rokuPlayerVersion(APPS_OTHER).c_str());
    TEST_ASSERT_EQUAL_STRING("", rokuPlayerVersion("<apps></apps>").c_str());
}
void test_roku_player_is_current()  // MP_OURS true, ACTIVE_OURS true, APPS_OTHER-style dev with other name false, plugin 837 false
void test_roku_launch_path()
{
    CastMedia m; m.value = "https://x/v.mp4?a=1&b=2"; m.media = CastKind::Video;
    TEST_ASSERT_EQUAL_STRING("/launch/dev?u=https%3A%2F%2Fx%2Fv.mp4%3Fa%3D1%26b%3D2&t=v", rokuLaunchPath(m).c_str());
    m.media = CastKind::Unknown; m.value = "https://s/mp3-128";
    TEST_ASSERT_EQUAL_STRING("/launch/dev?u=https%3A%2F%2Fs%2Fmp3-128", rokuLaunchPath(m).c_str());
    m.media = CastKind::Image; m.value = "http://p/a.jpg";
    TEST_ASSERT_EQUAL_STRING("/launch/dev?u=http%3A%2F%2Fp%2Fa.jpg&t=i", rokuLaunchPath(m).c_str());
    // YouTube unchanged: keep the existing rokuPlayPath YouTube assertion, pointed at rokuLaunchPath
}
void test_roku_input_paths()  // "/input?seek=600", "/input?cmd=pause"
void test_roku_install_body()  // contains `name="mysubmit"\r\n\r\nInstall`, `name="archive"; filename="meatloaf-player.zip"`, the zip bytes verbatim, ends with `--<boundary>--\r\n`
void test_roku_install_result()
{
    TEST_ASSERT_TRUE(rokuInstallResult(200, "...Install Success...").ok);
    TEST_ASSERT_TRUE(rokuInstallResult(200, "...Identical to previous version...").ok);
    CastResult r = rokuInstallResult(200, "Install Failure: Compilation Failed.");
    TEST_ASSERT_EQUAL_STRING("roku player install failed", r.error.c_str());
    r = rokuInstallResult(401, "");
    TEST_ASSERT_EQUAL_STRING("roku developer password rejected: install <password>", r.error.c_str());
}
```

(Commented test bodies above are one assertion per listed case, written out in full.) Remove/replace the tests that pinned `/input/15985`.

- [ ] **Step 2: Run — expect compile failure (new functions undeclared)**
- [ ] **Step 3: Implement** in `cast_roku_xml.cpp` (string scanning as the existing helpers do; `rokuPercentEncode` must encode everything outside unreserved `A-Za-z0-9-._~` — check it does, the `&`/`=`/`?` assertions pin it).
- [ ] **Step 4: Run — expect PASS**
- [ ] **Step 5: Commit** — `feat(cast): Roku helpers for Meatloaf Player (device info, apps, launch, input, install)`

---

### Task 5: Roku driver — install, play, controls, image status

**Files:**
- Modify: `lib/meatloaf/service/cast/cast_roku.h/.cpp`

**Interfaces:**
- Consumes: Task 1 `CastKind`; Task 2 `installPlayer`; Task 3 `ROKU_PLAYER_ZIP`, `ROKU_PLAYER_ZIP_LEN`, `ROKU_PLAYER_VERSION`; Task 4 helpers.
- Produces (private members of `RokuDriver`): `bool player_ready_ = false;` (device-info + apps verified for this driver), `bool last_image_ = false;`, `CastResult ensurePlayer(int64_t deadline_ms);`, `CastResult install(const std::string &password, int64_t deadline_ms);`, `std::string savedPassword(const std::string &serial);`, `void savePassword(const std::string &serial, const std::string &pw);`.

- [ ] **Step 1: Implement `install()`** — `POST http://<ip>/plugin_install` (port 80), `esp_http_client` with `auth_type = HTTP_AUTH_TYPE_DIGEST`, `username = "rokudev"`, the password, body from `rokuInstallBody()` set with `esp_http_client_set_post_field()` and sent with `esp_http_client_perform()` (it answers the 401 digest challenge itself); collect the response body (cap 4 KB) and return `rokuInstallResult()`. Log the elapsed ms (`Debug_printv("roku: install took %d ms", ...)`). Bound: `#define ROKU_INSTALL_MS 20000` (provisional; Task 8 sets it from the measurement).

- [ ] **Step 2: Implement `ensurePlayer()` and `play()`**
- YouTube: as today (launch 837), `last_image_ = false`.
- Url: if `!player_ready_`: GET `/query/device-info` → not enabled → `Fail("roku: turn on developer mode, password meatloaf")`; GET `/query/apps` → `rokuPlayerVersion() != ROKU_PLAYER_VERSION` → `install(savedPassword(serial) or "meatloaf")`; on Ok `player_ready_ = true`. Then POST `rokuLaunchPath(m)`. Any failure clears `player_ready_`. On success `last_image_ = (m.media == CastKind::Image)`, `last_source_ = m.value`, `last_plugin_ = "dev"`.
- Whole `play()` bound: `ROKU_HTTP_TIMEOUT_MS * 3 + ROKU_INSTALL_MS`.

- [ ] **Step 3: Implement `installPlayer(password)`** — GET device-info (developer mode off → same message as play; serial needed for saving), `install(password)` even if current; on Ok: password `meatloaf` → remove `cast.roku.<serial>` `dev_password`; else save it; `mlConfig.save()`; `player_ready_ = true`. Config access as `castSetLastDevice()` in `lib/meatloaf/service/cast.cpp` (`json_object_at`, `json_str`, a static mutex).

- [ ] **Step 4: Controls and status**
- `statusBy()`: after parsing media-player, if `rokuPlayerIsCurrent(xml)` the channel is ours (source = `last_source_` when set). If the state is Idle/close and `last_image_`, GET `/query/active-app`; `rokuPlayerIsCurrent()` → `state = Playing`, position/duration -1, source the link.
- `pause()`/`resume()`: when Meatloaf Player is current: image → `Fail("not supported for images")`, else POST `rokuInputCmd("pause"|"resume")`; otherwise today's key logic.
- `seekTo(s)`: player current (not image) → `rokuInputSeek(max(0,s))`; else `Fail("seek not supported")`. `seekBy(d)`, `fastForward(n)`, `rewind(n)`: player current → status position + delta → seek; else today's behaviour (`seek not supported`, `Fwd`/`Rev` keys).
- `stop()`: unchanged (Back, Home), also clears `last_image_`.

- [ ] **Step 5: Build** — `PATH=~/.platformio/penv/bin:$PATH pio run -e fujiloaf-rev0 > /tmp/b5.log 2>&1; grep -E "error:|SUCCESS|FAILED|region .* overflowed" /tmp/b5.log`
Expected: `SUCCESS`. Also run the native suite (Task 1 command): `0 Failures`.

- [ ] **Step 6: Commit** — `feat(cast): Roku plays links through Meatloaf Player, installs it, seeks`

---

### Task 6: Chromecast images

**Files:**
- Modify: `lib/meatloaf/service/cast/cast_chromecast.h/.cpp`

**Interfaces:**
- Consumes: `CastMedia::media` (Task 1).
- Produces: private `bool last_image_ = false;` in the Chromecast driver.

- [ ] **Step 1: Implement** — `play()` already LOADs `content_type`; for an image skip the 1.5 s decode-settle listen only if the image LOAD reply already says PLAYING (decide from the Task 8 capture; until then leave the flow unchanged). Set `last_image_` on a successful image play, clear it on any other play and on stop. `status()`: media status idle + `last_image_` + receiver still running the default media receiver (`CC1AD845`, from the receiver status the driver already reads) → `Playing`, no time, source the link. `pause`/`resume`/`seek*`/`ff`/`rew` with `last_image_` → `Fail("not supported for images")`.
- [ ] **Step 2: Build** (Task 5 Step 5 command) — Expected `SUCCESS`.
- [ ] **Step 3: Commit** — `feat(cast): Chromecast shows image links`

---

### Task 7: AirPlay photos, streamed through an MStream

The image is never saved to flash or SD and never held whole in RAM: Meatloaf opens the link as an
`MStream` and copies it to the Apple TV in chunks, inside one `PUT /photo`.

**Files:**
- Modify: `lib/meatloaf/service/cast/cast_airplay_proto.h/.cpp` (request head builder, JPEG check)
- Modify: `lib/meatloaf/service/cast/cast_airplay.h/.cpp` (streaming request, photo play)
- Test: `test/native/test_cast/test_cast.cpp`

**Interfaces:**
- Produces: `std::string airplayRequestHead(const std::string &method, const std::string &path, const std::string &session_id, size_t content_length, const std::string &content_type);` — the request line and headers up to and including the blank line; `airplayRequest()` becomes `airplayRequestHead(..., body.size(), ...) + body` (its existing tests must still pass unchanged).
- Produces: `bool airplayIsJpeg(const uint8_t *p, size_t n);` (true when `n >= 3` and the bytes start `FF D8 FF`).
- Produces: `bool AirPlayMSession::requestStream(const std::string &method, const std::string &path, const std::string &content_type, MStream &body, size_t length, const uint8_t *first, size_t first_len, int &code, std::string &resp, std::string &err, int64_t deadline_ms);` — sends the head, then `first`, then reads `body` in 4 KB chunks and writes them until `length` bytes went out, then receives the response. Same lock, reopen and `receive()` handling as `request()`, except: a reused connection found dead while sending the HEAD is reopened once (no body byte has been read yet beyond `first`); once any chunk after `first` has been read it is never retried. A short read before `length` → `err = "image read failed"`.
- Produces: `#define AIRPLAY_PHOTO_MS 15000` (whole photo send) in `cast_airplay.cpp`.

- [ ] **Step 1: Failing tests**

```cpp
void test_airplay_is_jpeg()
{
    const uint8_t jpg[] = {0xFF, 0xD8, 0xFF, 0xE0}, png[] = {0x89, 'P', 'N', 'G'};
    TEST_ASSERT_TRUE(airplayIsJpeg(jpg, 4));
    TEST_ASSERT_FALSE(airplayIsJpeg(png, 4));
    TEST_ASSERT_FALSE(airplayIsJpeg(jpg, 2));
}

void test_airplay_request_head()
{
    std::string h = airplayRequestHead("PUT", "/photo", "sid", 12345, "image/jpeg");
    TEST_ASSERT_EQUAL_STRING(airplayRequest("PUT", "/photo", "sid", std::string(12345, 'x'), "image/jpeg")
                                 .substr(0, h.size()).c_str(), h.c_str());
    TEST_ASSERT_TRUE(h.find("Content-Length: 12345\r\n") != std::string::npos);
    TEST_ASSERT_TRUE(h.size() >= 4 && h.compare(h.size() - 4, 4, "\r\n\r\n") == 0);
}
```
- [ ] **Step 2: Run — expect compile failure**
- [ ] **Step 3: Implement the pure parts** (`airplayRequestHead`, `airplayRequest` on top of it, `airplayIsJpeg`); run tests — PASS.
- [ ] **Step 4: Implement the photo play** in `AirPlayDriver::play()` for `m.media == CastKind::Image`:
  `std::unique_ptr<MFile> f(MFSOwner::File(m.value))`, `auto s = f->getSourceStream(std::ios_base::in)`; no stream or not open → `Fail("image not found")`; `length = s->size()`, 0 → `Fail("image size unknown")` (a chunked response with no Content-Length; nothing is buffered to work around it); read the first chunk (up to 4 KB); not JPEG → `Fail("airplay shows jpeg images only")`; then `sess_->requestStream("PUT", "/photo", "image/jpeg", *s, length, first, n, ...)` bounded by `AIRPLAY_PHOTO_MS`; a non-2xx answer goes through `airplayHttpError()` as other calls do.
  `last_image_` flag: status Idle + `last_image_` → `Playing`, no time, source the link; cleared by a non-image play and by stop; pause/resume/seek while set → `not supported for images`.
- [ ] **Step 5: Build — SUCCESS; native suite — 0 Failures**
- [ ] **Step 6: Commit** — `feat(cast): AirPlay shows jpeg image links, streamed through an MStream`

---

### Task 8: Hardware verification, bounds from measurements, documentation

**Files:**
- Modify: `lib/meatloaf/service/cast/cast_roku.cpp` (`ROKU_INSTALL_MS` from measurement), `cast_chromecast.cpp` if Step 4 shows it is needed
- Modify: `AGENTS.md` (cast section: Roku now plays through Meatloaf Player; images), `lib/meatloaf/AGENTS.md` (cast file map: new files)

- [ ] **Step 1: Flash** — stop the serial capture, `pio run -e fujiloaf-rev0 -t upload`, restart the capture with `MEATLOAF_CAPTURE_TS=1`.
- [ ] **Step 2: Roku Ultra (Developer Mode on).** First remove the spike channel's effect by letting `play` replace it (its version 1.0.2 differs). From the console (`use`/`open`/`write`/`read` on `cast://roku ultra`): `play <bitchute mp4>` → `install took N ms` logged, plays; `seek 600`, `ff 30`, `rew 30`, `pause`, `resume`, `stop`; `play https://stream.radioparadise.com/mp3-128` → playing; `play https://picsum.photos/id/1015/1280/720.jpg` → status `playing`, user confirms picture; `pause` → `not supported for images`; a second `play` (already installed) costs one request (no install line). Close and reopen the channel, `pause` still works. `install wrongpass` → password rejected; `install meatloaf` → ok.
Expected: each as stated. Set `ROKU_INSTALL_MS` to ≥ 2× the measured install time.
- [ ] **Step 3: Bedroom Roku (Developer Mode off)** — `play <mp4>` → `error,,,"roku: turn on developer mode, password meatloaf"`, and the TV shows nothing changed.
- [ ] **Step 4: Chromecast (onn. 4k streaming box)** — `play <jpg>`: picture shows (user confirms); capture the LOAD reply and media status in the log; status reads `playing`; `pause` → `not supported for images`. Adjust Task 6's settle handling if the reply shows the image as PLAYING.
- [ ] **Step 5: Apple TV 3** — `play <jpg>` shows the photo (log the image size and send time; check internal heap stays flat, `meminfo` before and after); `play <png>` → `airplay shows jpeg images only`; a large jpg (several MB) also shows.
- [ ] **Step 6: Fire TV (kitchen)** — `play <jpg>` shows the picture (in an image app or Silk).
- [ ] **Step 7: castmas regression** — on the C64, castmas plays a movie on the Roku Ultra and changes movies.
- [ ] **Step 8: Docs** — AGENTS.md entries with the measured install time and what was and was not hardware-verified; file map.
- [ ] **Step 9: Commit** — `docs(cast): Meatloaf Player and images, hardware-verified`; release the serial capture.
