# `cast://` Media Player Filesystem Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A `cast://` Meatloaf virtual filesystem that lists network media players and lets a C64 control them (play YouTube / URL / local file, pause, resume, stop, seek, ff, rew) and read status, with working Roku and Chromecast drivers and discovery-only stubs for Apple TV, Fire TV and Samsung Tizen.

**Architecture:** `CASTMSession` discovers devices (mDNS via `MDNSMSession`, SSDP via a new helper). `CASTMFile` lists them. `CASTMStream` alone parses PETSCII command lines and formats status lines, delegating to a `CastDriver` per device type (one file each). All protocol parsing (commands, status, SSDP, Roku XML, CastV2 frames, Chromecast JSON) lives in pure translation units with a native test suite; the networked parts are hardware-verified. Chromecast's TLS rides on `MeatSocket`/`TCPMSession`, extended with an esp-tls mode and a `TCPSMSession` subclass.

**Tech Stack:** C++17, ESP-IDF via PlatformIO, esp-tls/mbedTLS, `MeatHttpClient`, nlohmann json (`components/nlohmann`), Unity native tests.

**Spec:** `docs/superpowers/specs/2026-12-01-cast-filesystem-design.md` — read it before any task; this plan does not repeat its protocol detail.

## Global Constraints

- Every new `.cpp` is wrapped whole in `#ifndef DISABLE_CAST` (marker comment `// MEATLOAF-GATE`); `lib/` sources are plain objects, gating callers frees nothing.
- `castFS` is registered only inside the existing `#ifndef MIN_CONFIG` service section of `lib/meatloaf/meatloaf.cpp` (which is already inside `#ifndef MEATLOAF_FS`).
- No new FreeRTOS task. No `std::stoi`/`std::stof`/throwing nlohmann accessors (`-fno-exceptions`): use `strtol` with `*end` checks and check JSON types before `get<>`.
- `lib/meatloaf` files compiled natively must not include `device/iec`, `fnSystem.h`, `fnWiFi.h`, esp-tls or mdns headers.
- Commands arrive PETSCII → `mstr::toUTF8()` before parsing; status leaves via `mstr::toPETSCII2()`. Never case-fold URLs, ids or paths; only verbs and status words are case-insensitive / lowercase.
- Status line format exactly `<state>,<position>,<duration>,"<source>"\r`; states `idle|buffering|playing|paused|error`; position/duration whole seconds, empty when unknown.
- Listing type tags exactly `roku`, `ccast`, `atv`, `ftv`, `tizen`; header `cast devices`.
- Discovery cache 60 s; discovery window ~3 s total; every reply wait bounded at 3 s; `ff`/`rew` default 30 s.
- Local files: absolute paths only; refuse paths under `WWW_ROOT "/"` (`/.www/`) and `"/sd" WWW_ROOT "/"`; URL is `http://<meatloaf ip>/<per-segment percent-encoded path>`.
- Plain `tcp://` behaviour (modem, IRC) must not change.
- Builds must link on `fujiloaf-rev0`, `lolin-d32-pro`, `esp32-s3-devkitc-1`. If `fujiloaf-rev0` overflows, add `-D DISABLE_CAST` to that board's section of `platformio.ini.sample` (and local `platformio.ini`), do not trim other features.
- Before any `pio` build: `pgrep -f "[p]io run"` must be empty (the user runs builds too); use `PATH=~/.platformio/penv/bin:$PATH pio ...`; redirect full output to a file and grep it, never pipe through `tail`.
- After adding/removing source files, delete `.pio/build/<env>/CMakeCache.txt`.

## Review Focus

1. **A command split across several `write()` calls, or a line longer than one IEC chunk** (a long URL) — must assemble into one command; a line over 1024 bytes is an error, not a crash. → Task 1 `test_line_buffer_*`.
2. **Repeated status reads with no command in between, and a read before any command** — must never return 0 twice in a row (which latches EOS and kills the channel); each refill gets exactly one fresh line. → Task 2 `test_stream_read_alternates_line_then_zero`.
3. **A source or device name containing `"` or `,`** — status quoting must stay one `INPUT#` field (replace `"` with `'`); names with commas list correctly. → Task 1 `test_status_quote_in_source`.
4. **Player unreachable or vanished mid-session** — command returns an error line within ~3 s, never hangs the bus task. → Task 6/7 hardware step "unplug the player".
5. **Local path with spaces/specials, inside an image, inside the web root, or a directory** — percent-encoded when valid; refused with a message otherwise. → Task 1 `test_local_url_*`, Task 2 `test_stream_local_file_rejected`.

---

### Task 1: Pure core — types, command parser, status formatter, media resolution, naming

**Files:**
- Create: `lib/meatloaf/service/cast/cast_driver.h`
- Create: `lib/meatloaf/service/cast/cast_command.h`, `lib/meatloaf/service/cast/cast_command.cpp`
- Create: `test/native/test_cast/test_cast.cpp`, `test/native/test_cast/engine_sources.cpp`
- Modify: `platformio.ini.sample` `[env:native]` build_flags: add `-I lib/meatloaf/service/cast` (and the same in local `platformio.ini` if present; diff the section)

**Interfaces:**
- Produces (`cast_driver.h`):
  - `enum class CastType { Roku, Chromecast, AppleTV, FireTV, Tizen };` `const char* castTypeTag(CastType);`
  - `struct CastDevice { std::string name; CastType type; std::string ip; uint16_t port = 0; std::string id; };`
  - `enum class CastState { Idle, Buffering, Playing, Paused, Error };`
  - `struct CastStatus { CastState state = CastState::Idle; int32_t position = -1; int32_t duration = -1; std::string source; std::string error; };` (-1 = unknown)
  - `struct CastMedia { enum Kind { YouTube, Url } kind = Url; std::string value; std::string content_type; bool audio = false; };`
  - `struct CastResult { bool ok = true; std::string error; static CastResult Ok(); static CastResult Fail(const std::string&); };`
  - `class CastDriver { public: virtual ~CastDriver() = default; virtual CastResult play(const CastMedia&) = 0; virtual CastResult pause() = 0; virtual CastResult resume() = 0; virtual CastResult stop() = 0; virtual CastResult seekTo(int32_t sec) = 0; virtual CastResult seekBy(int32_t sec) = 0; virtual CastResult fastForward(int32_t sec) = 0; virtual CastResult rewind(int32_t sec) = 0; virtual CastResult status(CastStatus&) = 0; };`
  - `class UnsupportedCastDriver : public CastDriver` — every command returns `Fail("not supported")`; `status()` sets `state=Error, error="not supported"` and returns Ok.
- Produces (`cast_command.h`):
  - `enum class CastVerb { Play, Pause, Resume, Stop, Seek, FastForward, Rewind };`
  - `struct CastCommand { CastVerb verb; std::string arg; int32_t seconds = 0; bool relative = false; };`
  - `bool castParseCommand(const std::string& line, CastCommand& out, std::string& err);` (UTF-8 input, verb case-insensitive, arg case preserved, trailing CR/LF/space trimmed)
  - `bool castYouTubeId(const std::string& link, std::string& id);` (`youtube.com/watch?v=`, `youtu.be/`, `youtube.com/shorts/`, with or without scheme/`www.`/`m.`; id stops at `&`, `?`, `#`, `/`)
  - `std::string castContentType(const std::string& path, bool& audio);` (by extension: mp3 audio/mpeg, m4a audio/mp4, aac audio/aac, ogg audio/ogg, flac audio/flac, wav audio/wav, mp4/m4v video/mp4, webm video/webm, mkv video/x-matroska, m3u8 application/x-mpegURL; unknown → `video/mp4`, audio=false)
  - `bool castLocalUrl(const std::string& path, const std::string& ip, const std::vector<std::string>& web_roots, std::string& url, std::string& err);`
  - `bool castResolveMedia(const std::string& arg, const std::string& ip, const std::vector<std::string>& web_roots, const std::function<bool(const std::string&)>& local_file_ok, CastMedia& out, std::string& err);` (YouTube link → YouTube; `http://`/`https://` → Url; leading `/` → local via `castLocalUrl` + `local_file_ok`; else err `"unsupported link"`)
  - `std::string castFormatStatus(const CastStatus&);` (UTF-8, ends `\r`)
  - `class CastLineBuffer { public: static const size_t MAX = 1024; void feed(const uint8_t* p, size_t n); bool next(std::string& line, bool& overflow); void clear(); };` (splits on CR or LF, drops empty lines)
  - `void castAssignNames(std::vector<CastDevice>& devs);` (merge same ip+type keeping first; lowercase names; empty name → ip; duplicate names get ` 2`, ` 3` … in input order)
  - `bool castNameMatches(const std::string& name, const std::string& pattern);` (case-insensitive, CBM `*`/`?` wildcards; pass a COPY to `mstr::compareFilename`, which overwrites its pattern)

- [ ] **Step 1: Write the failing tests** in `test/native/test_cast/test_cast.cpp` (Unity, same layout as `test/native/test_modem_at/test_modem_at.cpp`; `engine_sources.cpp` `#include`s `../../../lib/meatloaf/service/cast/cast_command.cpp` plus the `lib/utils` sources the string helpers need — copy the pattern from `test/native/test_console_dos/engine_sources.cpp`):
  - `test_parse_play_keeps_case`: `"PLAY https://youtu.be/dQw4w9WgXcQ"` → verb Play, arg `https://youtu.be/dQw4w9WgXcQ`.
  - `test_parse_seek_forms`: `"seek 90"` → seconds 90 relative false; `"seek +30"` → 30 true; `"seek -15"` → -15 true; `"seek x"` → false with err.
  - `test_parse_ff_rew_default`: `"ff"` → FastForward 30; `"rew 10"` → Rewind 10.
  - `test_parse_unknown_verb`: `"volume 5"` → false, err non-empty.
  - `test_youtube_id_forms`: `https://www.youtube.com/watch?v=dQw4w9WgXcQ&t=10`, `youtu.be/dQw4w9WgXcQ?si=x`, `https://m.youtube.com/shorts/dQw4w9WgXcQ` → `dQw4w9WgXcQ`; `https://example.com/a.mp4` → false.
  - `test_local_url_encodes_segments`: `/sd/my music/a#b.mp3`, ip `192.168.1.20` → `http://192.168.1.20/sd/my%20music/a%23b.mp3`.
  - `test_local_url_refuses_web_root`: `/.www/x.mp3` and `/sd/.www/x.mp3` with roots `{"/.www/","/sd/.www/"}` → false, err non-empty.
  - `test_resolve_local_missing`: `local_file_ok` returns false → false, err `"file not found"`.
  - `test_status_full`: `{Playing,42,212,"youtube:dQw4w9WgXcQ"}` → `playing,42,212,"youtube:dQw4w9WgXcQ"\r`.
  - `test_status_unknown_fields_empty`: `{Paused,10,-1,"http://x/a.mp3"}` → `paused,10,,"http://x/a.mp3"\r`; default → `idle,,,""\r`.
  - `test_status_error_uses_message`: `{Error,-1,-1,"", "not supported"}` → `error,,,"not supported"\r`.
  - `test_status_quote_in_source`: source `a"b` → `idle,,,"a'b"\r`.
  - `test_line_buffer_split_writes`: feed `"pla"`, `"y http://a/b"`, `"\r"` → one line `play http://a/b`.
  - `test_line_buffer_overflow`: feed 1100 bytes then `\r` → `next` returns true with `overflow=true`; buffer usable after.
  - `test_assign_names_merge_dedupe`: two `Roku` at same ip → one; two named `TV` at different ips → `tv`, `tv 2`; empty name → ip.
  - `test_name_matches_wildcard`: `castNameMatches("living room tv","LIVING*")` true; `("tv 2","tv")` false.

- [ ] **Step 2: Run to verify they fail**
Run: `PATH=~/.platformio/penv/bin:$PATH pio test -e native -f native/test_cast > /tmp/claude-cast-t1.log 2>&1; grep -E "FAIL|error|PASSED|Tests" /tmp/claude-cast-t1.log | head`
Expected: build errors (headers/functions missing).

- [ ] **Step 3: Implement** `cast_driver.h` and `cast_command.h/.cpp` per the Interfaces block. Whole `.cpp` inside `#ifndef DISABLE_CAST`. Percent-encode with RFC 3986 unreserved set + `/` kept between segments (do not use `mstr::urlEncode` unless it matches that).

- [ ] **Step 4: Run to verify they pass**
Same command. Expected: all `test_cast` cases PASS, 0 ignored.

- [ ] **Step 5: Commit**
```bash
git add lib/meatloaf/service/cast/cast_driver.h lib/meatloaf/service/cast/cast_command.* test/native/test_cast platformio.ini.sample
git commit -m "feat(cast): command parser, status formatter and media resolution"
```

---

### Task 2: `CASTMStream` — command/status channel over a driver

**Files:**
- Create: `lib/meatloaf/service/cast/cast_stream.h`, `lib/meatloaf/service/cast/cast_stream.cpp`
- Test: `test/native/test_cast/test_cast.cpp` (add cases), `engine_sources.cpp` (add `cast_stream.cpp`)

**Interfaces:**
- Consumes: Task 1 types and functions.
- Produces:
  `class CASTMStream : public MStream { public: CASTMStream(std::string url, std::shared_ptr<CastDriver> driver, std::string meatloaf_ip, std::vector<std::string> web_roots, std::function<bool(const std::string&)> local_file_ok); bool open(std::ios_base::openmode) override; void close() override; bool isOpen() override; uint32_t read(uint8_t*, uint32_t) override; uint32_t write(const uint8_t*, uint32_t) override; bool seek(uint32_t) override /*false*/; uint32_t size() override /*0*/; uint32_t available() override; uint32_t position() override; bool eos() override /*false while open*/; bool isNetwork() override /*true*/; };`

Behaviour (spec "Status" and "How reads interact"): `write()` converts with `mstr::toUTF8`, feeds `CastLineBuffer`, executes each complete line (overflow → pending error `"line too long"`), discards any partially delivered status line, returns `size`. Executing: parse → resolve media for Play → call driver; a failure stores a pending error. `read()`: if a line is fully delivered → clear flag, return 0; else if no line pending → build one (pending error first, as `CastStatus{Error,...,error}` then cleared; otherwise `driver->status()`), converted with `mstr::toPETSCII2`; copy out as much as fits.

- [ ] **Step 1: Write failing tests** using a `FakeDriver : CastDriver` in the test file that records calls and returns scripted status/results:
  - `test_stream_write_dispatches_play_youtube`: write PETSCII of `play https://youtu.be/dQw4w9WgXcQ\r` (build it with `mstr::toPETSCII2`) → fake saw `play` with kind YouTube, value `dQw4w9WgXcQ`.
  - `test_stream_read_alternates_line_then_zero`: fake status Playing 5/100 → `read(buf,512)` returns the PETSCII line length; next `read` returns 0; next returns a line again; fake `status()` called exactly twice.
  - `test_stream_error_line_once`: fake `pause()` fails `"boom"` → write `pause\r`; first line is PETSCII of `error,,,"boom"\r`, (0), next line is live status.
  - `test_stream_write_discards_partial_line`: `read(buf,3)` (partial), then write `stop\r`, then read → a complete fresh line starting at its first byte.
  - `test_stream_local_file_rejected`: `local_file_ok` false; write `play /sd/x.d64/song.mp3\r` → next line `error,,,"file not found"\r`; fake `play` not called.
  - `test_stream_unsupported_driver`: `UnsupportedCastDriver`; write `pause\r` → error line `not supported`.

- [ ] **Step 2: Run, verify fail** (same command as Task 1). Expected: missing `CASTMStream`.
- [ ] **Step 3: Implement `cast_stream.h/.cpp`** per Interfaces/Behaviour. No ESP includes.
- [ ] **Step 4: Run, verify pass.** Expected: all `test_cast` PASS.
- [ ] **Step 5: Commit** `feat(cast): CASTMStream command/status channel`.

---

### Task 3: Pure protocol parsers — SSDP, Roku XML, CastV2 frames, Chromecast JSON

**Files:**
- Create: `lib/meatloaf/service/cast/cast_ssdp.h/.cpp` (pure part; socket search added in Task 5 under `#ifndef TEST_NATIVE`)
- Create: `lib/meatloaf/service/cast/cast_roku_xml.h/.cpp`
- Create: `lib/meatloaf/service/cast/cast_v2.h/.cpp`
- Create: `lib/meatloaf/service/cast/cast_chromecast_json.h/.cpp`
- Create: `test/native/test_cast/fixtures/` (captured bytes as C arrays in a header `fixtures.h`)
- Test: `test/native/test_cast/test_cast.cpp`, `engine_sources.cpp`

**Interfaces:**
- `struct SsdpResponse { std::string st, usn, location, server, ip; uint16_t port = 0; };`
  `std::string ssdpSearchRequest(const std::string& st, int mx);` `bool ssdpParseResponse(const std::string& msg, SsdpResponse& out);` (headers case-insensitive; ip/port from LOCATION) `std::string ssdpFriendlyName(const std::string& description_xml);`
- `bool rokuParseMediaPlayer(const std::string& xml, CastStatus& out);` (`<player state="play|pause|buffer|close|stop|startup|none">`, `<position>12345 ms</position>`, `<duration>…</duration>`; play→Playing, pause→Paused, buffer/startup→Buffering, close/stop/none→Idle; ms→ whole seconds, floor)
  `std::string rokuParseDeviceName(const std::string& xml);` (`user-device-name`, else `friendly-device-name`, else `""`)
- `struct CastV2Message { std::string source, dest, ns, payload; };`
  `std::string castV2Encode(const CastV2Message&);` (4-byte BE length prefix + protobuf fields 1–6, payload_type STRING; field order 1..6)
  `bool castV2Decode(const uint8_t* body, size_t len, CastV2Message& out);` (body excludes prefix; skips unknown fields; false on truncation)
- `struct CcReceiver { std::string app_id, transport_id, session_id; bool idle = true; };`
  `bool ccParseReceiverStatus(const std::string& json, CcReceiver& out);`
  `bool ccParseMediaStatus(const std::string& json, CastStatus& out, int32_t& media_session_id);` (`playerState` PLAYING/PAUSED/BUFFERING/IDLE; `currentTime`, `media.duration` floored; `media.contentId` → source; YouTube receiver contentId → `youtube:<id>`; empty `status` array → Idle)
  `std::string ccMessageType(const std::string& json);`

- [ ] **Step 1: Generate the CastV2 reference bytes** with protoc (not with our encoder):
```bash
cd lib/meatloaf/service/cast && printf 'protocol_version: CASTV2_1_0\nsource_id: "sender-0"\ndestination_id: "receiver-0"\nnamespace: "urn:x-cast:com.google.cast.tp.connection"\npayload_type: STRING\npayload_utf8: "{\\"type\\":\\"CONNECT\\"}"\n' | protoc --encode=CastMessage cast_channel.proto | xxd -i
```
(add `syntax = "proto2";` to `cast_channel.proto` if protoc requires it). Paste the bytes into `fixtures.h` as `kConnectBody`. Also add Roku XML samples (media-player playing/paused/none, device-info) and Chromecast JSON samples (RECEIVER_STATUS with Default Media Receiver app, MEDIA_STATUS playing with duration, MEDIA_STATUS empty) — from the protocol docs referenced in the spec or real captures; note the source in a comment.

- [ ] **Step 2: Write failing tests**: `test_ssdp_request_format` (contains `M-SEARCH * HTTP/1.1\r\n`, `ST: roku:ecp\r\n`, `MX: 2\r\n`, ends `\r\n\r\n`); `test_ssdp_parse_roku_response` (lowercase `location:` header → ip `192.168.1.50` port 8060, st `roku:ecp`); `test_ssdp_friendly_name`; `test_roku_media_player_playing` (12345 ms → 12, duration 212000 ms → 212); `test_roku_media_player_none_idle` (empty fields -1); `test_roku_device_name_fallback`; `test_castv2_encode_matches_protoc` (`castV2Encode` minus 4 prefix bytes == `kConnectBody`, prefix == BE length); `test_castv2_decode_roundtrip_and_truncation` (decode `kConnectBody`; truncated by 1 → false); `test_cc_receiver_status_transport`; `test_cc_media_status_playing` (state, position, duration, source, session id); `test_cc_media_status_empty_is_idle`.
- [ ] **Step 3: Run, verify fail.**
- [ ] **Step 4: Implement** the four pure units. XML: small tag/attribute scanner, no library. JSON: nlohmann with `is_object()`/`is_string()`/`is_number()` checks, `json::parse(s, nullptr, false)` and `is_discarded()`.
- [ ] **Step 5: Run, verify pass.** Mutation check: swap two fields in `castV2Encode` → `test_castv2_encode_matches_protoc` fails; revert.
- [ ] **Step 6: Commit** `feat(cast): SSDP, Roku XML, CastV2 and Chromecast JSON parsers`.

---

### Task 4: TLS for `MeatSocket` and `TCPSMSession`

**Files:**
- Modify: `lib/meatloaf/network/tcp.h` (`MeatSocket`, `TCPMSession`), `lib/meatloaf/network/tcp.cpp` if bodies live there

**Interfaces:**
- Produces: `void MeatSocket::setTLS(bool on);` (call before `open`); in TLS mode `open(address, port, timeout_ms)` uses `esp_tls_init()` + `esp_tls_conn_new_sync()` with `esp_tls_cfg_t{ .timeout_ms = timeout_ms ? timeout_ms : 10000, .skip_common_name = true }`, no CA bundle; `read()` returns available bytes non-blocking (check `esp_tls_get_bytes_avail()` first, then poll the socket fd; `WANT_READ/WANT_WRITE` → `_MEAT_NO_DATA_AVAIL`-style "no data", same convention plain `read()` uses), returns 0 only for orderly close; `write()` loops on WANT_WRITE; `close()` → `esp_tls_conn_destroy()` (owns the fd; do not also `closesocket`); `isOpen()` true while the tls handle exists.
- `class TCPMSession` gains `virtual bool useTLS() const { return false; }` and its `connect()` calls `socket.setTLS(useTLS())`.
- `class TCPSMSession : public TCPMSession { public: using TCPMSession::TCPMSession; static std::string getScheme() { return "tcps"; } bool useTLS() const override { return true; } };`

- [ ] **Step 1: Implement** per Interfaces. Plain-mode code paths untouched byte for byte (diff must show only additions in plain branches' surroundings).
- [ ] **Step 2: Build** `lolin-d32-pro` and `esp32-s3-devkitc-1` (check `pgrep` first). Expected: link OK, no new warnings in `tcp.h`.
- [ ] **Step 3: Native regression**: `pio test -e native -f native/test_modem_at` → 93/93 PASS (it compiles modem code that includes `tcp.h` only if applicable; if `tcp.h` is not in that suite, skip and note it).
- [ ] **Step 4: Hardware plain-TCP regression** on `lolin-d32-pro` (console over serial, pyserial with `dtr=rts=False`): `at` then `ATD"bbs.fozztexx.com:23"` → `CONNECT` + banner; `+++`, `ATH` → `NO CARRIER`/`OK`; `AT+SHELL`. TLS itself is verified in Task 7.
- [ ] **Step 5: Commit** `feat(tcp): optional esp-tls transport and TCPSMSession`.

---

### Task 5: Discovery, listing, filesystem registration and stub drivers

**Files:**
- Modify: `lib/meatloaf/service/cast.h` (replace link-only content; keep links as comments), Create `lib/meatloaf/service/cast.cpp`
- Modify: `lib/meatloaf/service/cast/cast_ssdp.cpp` (add `ssdpSearch`, `#ifndef TEST_NATIVE`)
- Replace content: `lib/meatloaf/service/cast/cast_appletv.cpp`, `cast_firetv.cpp`, `cast_tizenos.cpp` (stub factories); Create `cast_drivers.h` declaring all factories
- Modify: `lib/meatloaf/meatloaf.cpp` (include + `CASTMFileSystem castFS;` + list entry, both in `#ifndef MIN_CONFIG` and `#ifndef DISABLE_CAST`)

**Interfaces:**
- `void ssdpSearch(const std::vector<std::string>& sts, uint32_t timeout_ms, std::vector<SsdpResponse>& out);` (one UDP socket, send each M-SEARCH to 239.255.255.250:1900, collect until timeout with `SO_RCVTIMEO` re-armed against an absolute deadline, close socket on every path)
- `class CASTMSession : public MSession { public: CASTMSession(std::string host = "cast", uint16_t port = 0); static std::string getScheme() { return "cast"; } bool connect() override; void disconnect() override; bool keep_alive() override /*true*/; bool discover(bool force = false); std::vector<CastDevice> devices(); bool find(const std::string& pattern, CastDevice& out); };` keep-alive disabled in ctor; cache 60 s; `find` retries one forced discover on a miss.
- Discovery sources: `MDNSMSession` (`SessionBroker::obtain<MDNSMSession>("mdns",0)`) `discoverServices` for `_googlecast` (Chromecast; name TXT `fn`, id TXT `id`), `_airplay` (AppleTV), `_amzn-wplay` (FireTV); `ssdpSearch({"roku:ecp","urn:samsung.com:device:RemoteControlReceiver:1"}, …)`; Roku name via `GET http://<ip>:8060/query/device-info` → `rokuParseDeviceName`; Samsung name via LOCATION → `ssdpFriendlyName`. mDNS and SSDP within ~3 s total (run SSDP collection with the remaining budget after mDNS, or interleave — builder's call). Then `castAssignNames`.
- Factories (`cast_drivers.h`): `std::shared_ptr<CastDriver> makeRokuDriver(const CastDevice&);` `makeChromecastDriver`, `makeAppleTvDriver`, `makeFireTvDriver`, `makeTizenDriver`; `std::shared_ptr<CastDriver> castMakeDriver(const CastDevice&);` (switch on type). Until Tasks 6/7, Roku and Chromecast factories return `UnsupportedCastDriver` too.
- `class CASTMFile : public MFile` — root (`cast://` / `cast:///`): `isDirectory()` true, `rewindDirectory()` sets `media_header = "cast devices"`, `media_id = "{{id}} " + %02i count`, `getNextFileInDir()` returns `new CASTMFile("cast://" + name)` with `extension = castTypeTag(type)`, size 0; device path: `exists()` via `find`, `isDirectory()` false, `getSourceStream()` builds `CASTMStream(url, castMakeDriver(dev), fnSystem.get_ip4_address_str(), {WWW_ROOT "/", "/sd" WWW_ROOT "/"}, local_file_ok)` where `local_file_ok = [](p){ auto f = MFSOwner::File(p, true); bool ok = f && f->exists() && !f->isDirectory(); delete f; return ok; }`, opens it with the given mode, and returns it. `getDecodedStream(src)` returns `src`. `remove`/`rename` false.
- `class CASTMFileSystem : public MFileSystem { CASTMFileSystem(): MFileSystem("cast") { isRootFS = true; } bool handles(std::string name) /* starts with "cast:" case-insensitive */; MFile* getFile(std::string path) override; };`

- [ ] **Step 1: Implement** per Interfaces; delete the `#if 0` example bodies (protocol notes worth keeping go into header comments).
- [ ] **Step 2: Native suite still passes** (`pio test -e native -f native/test_cast`); `ssdpSearch` is excluded natively.
- [ ] **Step 3: Build** `lolin-d32-pro`, `esp32-s3-devkitc-1`, `fujiloaf-rev0` (delete each `CMakeCache.txt` first). Record `.flash.text` for `fujiloaf-rev0` via `xtensa-esp32-elf-size -A .pio/build/fujiloaf-rev0/firmware.elf` against a build at the plan's base commit; if overflow, apply the `DISABLE_CAST` rule from Global Constraints.
- [ ] **Step 4: Hardware** (`lolin-d32-pro`, players on the LAN): console `ls cast://` lists each Roku/Chromecast (and any Apple TV/Fire TV/Samsung) with its type tag within ~4 s; second `ls` within 60 s is instant; `open 2 cast://<name>` then `read 2` → `error,,,"not supported"`. From the C64: `LOAD"$CAST://",8` + `LIST` shows header `cast devices` and the entries.
- [ ] **Step 5: Commit** `feat(cast): discovery, listing and cast:// registration`.

---

### Task 6: Roku driver

**Files:**
- Create: `lib/meatloaf/service/cast/cast_roku.h`; Replace: `lib/meatloaf/service/cast/cast_roku.cpp`

**Interfaces:**
- Consumes: `rokuParseMediaPlayer`, `CastDriver`, `MeatHttpClient` (`GET`/`POST` + `read` loop; one client per request, `close()` after).
- Produces: `class RokuDriver : public CastDriver { public: explicit RokuDriver(CastDevice dev); … };` and `makeRokuDriver` returning it.

Mapping (spec "Roku driver"): YouTube `POST /launch/837?contentId=<id>&mediaType=movie`; Url `POST /input/15985?t=<a|v>&u=<urlEncode(url)>&k=(null)`; pause/resume: query `/query/media-player`, send `POST /keypress/Play` only if state differs; stop `keypress/Back` then `keypress/Home`; `fastForward`/`rewind` → `keypress/Fwd`/`Rev` (seconds ignored); `seekTo`/`seekBy` → `Fail("seek not supported")`; `status` → `GET /query/media-player` + `rokuParseMediaPlayer`, and `source` = last media this driver sent (Roku does not report it) only while state is not Idle. HTTP timeout 3 s; non-2xx → `Fail("roku http <code>")`; unreachable → `Fail("no response")`.

- [ ] **Step 1: Implement.**
- [ ] **Step 2: Build** `lolin-d32-pro`.
- [ ] **Step 3: Hardware**, console then C64 BASIC (`OPEN 2,8,2,"cast://<roku>"`, `PRINT#2,…`, `INPUT#2,S$`): `play https://youtu.be/dQw4w9WgXcQ` starts YouTube; `play` of an http mp4 URL and of `/sd/<file>.mp3` (web server woken lazily — confirm Roku fetches with Range in the serial log) both play; `pause`, `resume`, `ff`, `rew`, `stop` act; status shows `playing,<n>,<d>,"…"` with advancing position for the media-player channel; `seek 30` → `error,,,"seek not supported"`; unplug the Roku → next command answers an error within ~3 s and the bus stays responsive (`LOAD"$",8` on another drive works).
- [ ] **Step 4: Commit** `feat(cast): Roku ECP driver`.

---

### Task 7: Chromecast driver

**Files:**
- Create: `lib/meatloaf/service/cast/cast_chromecast.h`; Replace: `lib/meatloaf/service/cast/cast_chromecast.cpp`

**Interfaces:**
- Consumes: `TCPSMSession` (Task 4), `castV2Encode/Decode`, `ccParseReceiverStatus/MediaStatus`, `ccMessageType`.
- Produces:
  - `class ChromecastMSession : public TCPSMSession` — key from `SessionBroker::obtain<ChromecastMSession>(ip, 8009)`; `static std::string getScheme() { return "ccast"; }` (distinct broker key); `keep_alive_interval = 5000`; owns a FreeRTOS mutex (`xSemaphoreCreateMutex`), and EVERY socket use (send, receive, keep-alive) takes it. `bool send(const CastV2Message&); bool request(const CastV2Message& msg, const std::string& want_type, int32_t request_id, std::string& reply_json, uint32_t timeout_ms = 3000);` (reads frames until a reply with matching `requestId` and type, answering `PING` with `PONG` meanwhile; bounded by an absolute deadline); `bool keep_alive() override;` (under the mutex: send `PING`, drain/answer pending frames, reconnect lazily on failure → returns false so the broker can dispose).
  - `class ChromecastDriver : public CastDriver { public: explicit ChromecastDriver(CastDevice dev); … };` + `makeChromecastDriver`.

Flow (spec "Chromecast driver"): on first use `CONNECT` to `receiver-0`, `GET_STATUS`; Url/local: if running app ≠ `CC1AD845` `LAUNCH CC1AD845` and wait for RECEIVER_STATUS with its `transportId`; `CONNECT` to transport; `LOAD {media:{contentId, contentType, streamType:"BUFFERED"}, autoplay:true}`; store `mediaSessionId`. YouTube → `Fail("youtube not supported on chromecast yet")`. pause/resume/stop/seek: `PAUSE`/`PLAY`/`STOP`/`SEEK{currentTime}` on `urn:x-cast:com.google.cast.media` to the transport with the `mediaSessionId`; ff/rew = `seekBy(±n)` using the last known position; status: re-read RECEIVER_STATUS, join a running app's transport if not joined (media started by another sender), `GET_STATUS` on the media namespace → `ccParseMediaStatus`. No app / no media → Idle.

- [ ] **Step 1: Implement.**
- [ ] **Step 2: Build** `lolin-d32-pro` and `esp32-s3-devkitc-1`.
- [ ] **Step 3: Hardware**: console then C64 BASIC — `play` an http mp4 URL and a `/sd/…mp3` file both play; `pause`/`resume`/`seek 60`/`seek -10`/`ff`/`rew`/`stop` act; status position advances and duration matches the media; start a cast from a phone, then `INPUT#2` shows it and `pause` pauses it; `play https://youtu.be/…` → `error,,,"youtube not supported on chromecast yet"`; leave the channel open idle 2 minutes — still responsive (heartbeat), and `ps`/`meminfo` show no growth in internal heap; power off the Chromecast → error within ~3 s, bus responsive. Note internal free / largest block with a session open on `lolin-d32-pro`.
- [ ] **Step 4: Commit** `feat(cast): Chromecast CastV2 driver`.

---

### Task 8: Size check, documentation, full native run

**Files:**
- Modify: `AGENTS.md` (Important Notes entries for durable rules learned; a dated Recent Changes entry with measured sizes and what was/was not hardware-verified), `lib/meatloaf/AGENTS.md` (cast section: files, driver interface, read/0 alternation rule)
- Modify: `platformio.ini.sample` only if Task 5 required `DISABLE_CAST` for a board

- [ ] **Step 1: Full native suite**: `pio test -e native > /tmp/claude-cast-native.log 2>&1`; compare against baseline (the five pre-existing erroring suites; `test_hdd_read` may hang on macOS — run suites with `-f` if so). Expected: `test_cast` all PASS, no new failures elsewhere.
- [ ] **Step 2: Final builds** of the three boards; record Flash/RAM and `fujiloaf-rev0` `.flash.text`/IRAM free.
- [ ] **Step 3: Write the docs** (facts measured in Tasks 4–7 only; state plainly that Apple TV/Fire TV/Samsung are stubs and YouTube-on-Chromecast is phase 2).
- [ ] **Step 4: Commit** `docs(cast): AGENTS notes and measurements`.
