# WebSocket Client and Sonos `clip` Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A real `ws://`/`wss://` client filesystem for Meatloaf, and a `clip <link> [volume]` cast command that plays an alert over a Sonos speaker's current playback.

**Architecture:** A pure RFC 6455 layer (`ws_proto`) does SHA-1/base64, the upgrade handshake and frames; `WSMSession` puts it on `MeatSocket` (TCP or TLS); `WSMStream` turns messages into C64 lines through a small `WSTransport` interface so it is testable with a fake; the Sonos driver uses `WSMSession` directly for `loadAudioClip`.

**Tech Stack:** C++ (ESP-IDF, `-fno-exceptions`), PlatformIO, Unity native tests, nlohmann JSON (non-throwing parse).

**Spec:** `docs/superpowers/specs/2026-12-09-websocket-client-and-sonos-clip-design.md`

## Global Constraints

- Every new source file starts with the project's GPL v3 header (year 2026), before `#pragma once`.
- Pure files (`ws_proto.*`, `ws_stream.*`, `cast_sonos_ws.*`) include no `esp_*`, `fnSystem.h`, `mbedtls`, FreeRTOS or `device/iec` headers.
- No exceptions: nlohmann only via `json::parse(s, nullptr, false)` + `is_discarded()`, and type checks before every `get<>`; no `std::stoi`.
- `ws.cpp`, `ws_proto.cpp`, `ws_stream.cpp` are wrapped whole in `#if !defined(DISABLE_WS) && !defined(MIN_CONFIG) // MEATLOAF-GATE` (the native suite defines neither).
- Client frames are always masked; `WS_MESSAGE_MAX` = 16384; `WS_READ_WAIT_MS` = 1000; handshake bound `WS_HANDSHAKE_MS` = 5000.
- Sonos: URL `wss://<ip>:1443/websocket/api`, header `X-Sonos-Api-Key: 123e4567-e89b-12d3-a456-426655440000`, subprotocol `v1.api.smartspeaker.audio`, clip `name` `Meatloaf`, `appId` `cc.meatloaf`, whole clip bound `SONOS_CLIP_MS` = 6000.
- Never stage `include/version.h`. Commit only what each task lists. No AI attribution in commit messages.
- Builds: check `pgrep -fl "[p]io run"` first and never run two; use `PATH=~/.platformio/penv/bin:$PATH pio`; redirect output to a file, never pipe into `tail`. Stop any serial capture before flashing; the user's own `pio device monitor` may hold the port — ask, do not kill it.

## Review Focus

1. A server that sends its first frame in the same TCP read as the `101` reply — that frame must reach the reader, not be dropped (Task 1 test `test_handshake_leaves_trailing_frame`, Task 3 feeds the leftover into the receive buffer).
2. A long message read through small `read()` calls — no 0 may come back in the middle of a line, or the channel latches EOS (Task 2 test `test_stream_long_message_partial_reads`).
3. The server closing while a C64 polls with `INPUT#` — the channel must end (EOS), never hang or loop on empty lines (Task 2 test `test_stream_server_close_ends_channel`).
4. A pretty-printed JSON message (CR/LF inside) — one message stays one line (Task 2 test `test_channel_line_drops_inner_cr`).
5. `clip x 150` and `clip` with a link only — the volume rule must not eat part of a link or accept an out-of-range level (Task 4 tests `test_parse_clip_*`).

---

### Task 1: Pure WebSocket protocol layer

**Files:**
- Create: `lib/meatloaf/network/ws/ws_proto.h`, `lib/meatloaf/network/ws_proto.cpp`
- Create: `test/native/test_ws/test_ws.cpp`, `test/native/test_ws/engine_sources.cpp` (includes `../../../lib/meatloaf/network/ws_proto.cpp`; Task 2 adds more)

**Interfaces:**
- Produces (all in `ws_proto.h`):
  - `std::string wsSha1(const std::string &data)` — 20 raw bytes.
  - `std::string wsBase64(const std::string &raw)` — standard alphabet, `=` padding.
  - `std::string wsAcceptKey(const std::string &key_b64)` — base64(SHA-1(key + `258EAFA5-E914-47DA-95CA-C5AB0DC85B11`)).
  - `std::string wsHandshakeRequest(const std::string &host, uint16_t port, bool tls, const std::string &path, const std::string &key_b64, const std::string &protocol, const std::vector<std::pair<std::string, std::string>> &headers)` — `GET <path> HTTP/1.1`, `Host` (port omitted when 80 for ws / 443 for wss), `Upgrade: websocket`, `Connection: Upgrade`, `Sec-WebSocket-Key`, `Sec-WebSocket-Version: 13`, `Sec-WebSocket-Protocol` only when non-empty, then each extra header, CRLF line ends, blank line.
  - `enum class WSHandshake { NeedMore, Ok, Error };`
    `WSHandshake wsParseHandshakeResponse(const std::string &buf, const std::string &expected_accept, const std::string &protocol, size_t &consumed, std::string &err)` — needs the full header block; status must be 101 (else err `websocket refused: http <code>`); `Upgrade` must contain `websocket` and `Connection` must contain the token `upgrade` (case-insensitive); accept must match (err `websocket bad accept`); when `protocol` is non-empty the reply's `Sec-WebSocket-Protocol` must equal it (err `websocket protocol refused`). `consumed` = header length including the blank line.
  - `enum WSOpcode : uint8_t { WS_CONT = 0, WS_TEXT = 1, WS_BINARY = 2, WS_CLOSE = 8, WS_PING = 9, WS_PONG = 10 };`
  - `std::string wsEncodeFrame(uint8_t opcode, const std::string &payload, const uint8_t mask[4], bool fin = true)`
  - `struct WSFrame { uint8_t opcode = 0; bool fin = true; std::string payload; };`
    `enum class WSTake { NeedMore, Frame, Error };`
    `WSTake wsTakeFrame(std::string &buf, WSFrame &f, std::string &err)` — removes the frame's bytes from `buf` on `Frame`; `Error` for a masked frame, any RSV bit, an unknown opcode, a control frame with length > 125 or FIN clear, a 64-bit length with the top bit set, or a payload over `WS_MESSAGE_MAX`.
  - `class WSMessageAssembler { public: enum Result { None, Message, Error }; Result add(const WSFrame &f, std::string &msg, bool &binary, std::string &err); void reset(); };` — data frames only (caller handles control frames); continuation without a start, a new TEXT/BINARY while one is open, or a total over `WS_MESSAGE_MAX` are `Error`.
  - `std::string wsClosePayload(uint16_t code, const std::string &reason)`; `int wsCloseCode(const std::string &payload)` (-1 when shorter than 2 bytes).

- [ ] **Step 1: Write the failing tests** in `test_ws.cpp` (Unity `RUN_TEST` main like `test_cast.cpp`):
  - `test_sha1_vectors`: `wsBase64(wsSha1(""))` == `"2jmj7l5rSw0yVb/vlWAYkK/YBwk="`, `wsBase64(wsSha1("abc"))` == `"qZk+NkcGgWq6PiVxeFDCbJzQ2J0="`.
  - `test_base64_padding`: `"f"`→`"Zg=="`, `"fo"`→`"Zm8="`, `"foo"`→`"Zm9v"`.
  - `test_accept_key_rfc6455`: `wsAcceptKey("dGhlIHNhbXBsZSBub25jZQ==")` == `"s3pPLMBiTxaQ9kYGzzhZRbK+xOo="`.
  - `test_handshake_request`: for host `192.168.1.5`, port 1443, tls, path `/websocket/api`, protocol `v1.api.smartspeaker.audio`, header `X-Sonos-Api-Key: k`: starts with `"GET /websocket/api HTTP/1.1\r\n"`, contains `"Host: 192.168.1.5:1443\r\n"`, `"Sec-WebSocket-Version: 13\r\n"`, `"Sec-WebSocket-Protocol: v1.api.smartspeaker.audio\r\n"`, `"X-Sonos-Api-Key: k\r\n"`, ends with `"\r\n\r\n"`; for `ws` port 80 the Host line is `"Host: example.com\r\n"` and there is no `Sec-WebSocket-Protocol`.
  - `test_handshake_ok`, `test_handshake_need_more` (header block incomplete), `test_handshake_refused_404` (err `websocket refused: http 404`), `test_handshake_bad_accept`, `test_handshake_protocol_refused`, `test_handshake_headers_case_insensitive` (`upgrade: WebSocket`, `connection: keep-alive, Upgrade`).
  - `test_handshake_leaves_trailing_frame`: reply + `"\x81\x02hi"` → `Ok`, `consumed` == reply length (the frame bytes remain after it).
  - `test_encode_masked_small`: `wsEncodeFrame(WS_TEXT, "Hi", {1,2,3,4})` == bytes `81 82 01 02 03 04 49 6B` (`'H'^1`, `'i'^2`).
  - `test_encode_lengths`: payload 126 bytes → byte1 `0xFE`, then `00 7E`; 65536 bytes → byte1 `0xFF`, then 8-byte length `00..01 00 00`.
  - `test_take_frame_split`: an unmasked server text frame fed one byte at a time returns `NeedMore` until the last byte, then `Frame` with the payload and an empty buffer.
  - `test_take_frame_16_and_64_bit`, `test_take_frame_rejects_masked`, `test_take_frame_rejects_rsv`, `test_take_frame_rejects_big_control`, `test_take_frame_rejects_oversize` (length `WS_MESSAGE_MAX + 1`).
  - `test_assemble_fragments`: TEXT fin=0 `"ab"`, CONT fin=0 `"cd"`, CONT fin=1 `"e"` → `None, None, Message "abcde"`, binary false.
  - `test_assemble_errors`: CONT first → `Error`; TEXT fin=0 then TEXT → `Error`.
  - `test_close_payload`: `wsClosePayload(1000, "bye")` == `"\x03\xE8bye"`; `wsCloseCode` of it == 1000; of `""` == -1.

- [ ] **Step 2: Run to verify they fail**
  Run: `PATH=~/.platformio/penv/bin:$PATH pio test -e native -f native/test_ws > <scratch>/ws1.log 2>&1; grep -E "error:|Tests|FAIL" <scratch>/ws1.log`
  Expected: compile errors (`ws_proto.h` not found).

- [ ] **Step 3: Implement `ws_proto.h/.cpp`** with the signatures above. SHA-1 is the standard FIPS 180-1 routine (80 rounds, big-endian length).

- [ ] **Step 4: Run to verify they pass** — same command; Expected: all `test_ws` cases succeed.

- [ ] **Step 5: Commit**
  `git add lib/meatloaf/network/ws/ws_proto.h lib/meatloaf/network/ws_proto.cpp test/native/test_ws/` then `git commit -m "feat(ws): RFC 6455 protocol layer (handshake, frames) with native tests"`

---

### Task 2: `WSMStream` and the transport interface

**Files:**
- Create: `lib/meatloaf/network/ws_stream.h`, `lib/meatloaf/network/ws_stream.cpp`
- Modify: `lib/meatloaf/meatloaf.h` (add `virtual bool discardsReadAheadOnWrite() { return true; }` to `MStream`, next to `isNetwork()`)
- Modify: `lib/device/iec/drive.cpp:1997-2004` (only clear when `s->discardsReadAheadOnWrite()`)
- Modify: `test/native/test_ws/engine_sources.cpp` (add the `punycode.cpp` / `U8Char.cpp` / `string_utils.cpp` / `native_stubs.cpp` includes exactly as `test_cast/engine_sources.cpp` does, then `ws_stream.cpp`), `test/native/test_ws/test_ws.cpp`

**Interfaces:**
- Consumes: Task 1's `WS_MESSAGE_MAX`.
- Produces (in `ws_stream.h`):
  - ```cpp
    class WSTransport {
    public:
        enum class Rx { Message, Timeout, Closed };
        virtual ~WSTransport() = default;
        virtual bool sendText(const std::string &utf8) = 0;
        virtual Rx receive(std::string &msg, bool &binary, uint32_t timeout_ms) = 0;
        virtual bool connected() = 0;
        virtual void close() = 0;   // close frame (best effort), disconnect, release any broker hold
    };
    ```
  - `std::string wsChannelLine(const std::string &msg, bool binary)` — text: CR bytes removed, `mstr::toPETSCII2`, then `"\r"`; binary: raw bytes + `"\r"`.
  - `class WSMStream : public MStream` — `WSMStream(std::string url, std::shared_ptr<WSTransport> t)`; `open()` true when `t->connected()`; `isNetwork()` true; `seek()` false; `size()` 0; `eos()` returns the closed flag; `discardsReadAheadOnWrite()` false.
  - `#define WS_READ_WAIT_MS 1000`, `#define WS_LINE_MAX 1024`.
- Read algorithm (the one place the plan fixes the body, because the EOS rule depends on it):
  ```
  read(buf, n):
    if !open or n == 0: return 0
    if line_active and line_pos == line.size: line_active = false; return 0
    if !line_active:
        if closed: return 0
        r = t->receive(msg, binary, WS_READ_WAIT_MS)
        Message -> line = wsChannelLine(msg, binary)
        Timeout -> line = "\r"
        Closed  -> closed = true; return 0
        line_pos = 0; line_active = true
    copy min(n, remaining); advance; return count
  ```
  `available()`: 0 when closed, else remaining line bytes, else 1 (a line is always coming).
- Write: bytes split on CR (LF ignored); each complete line `mstr::toUTF8` → `t->sendText`; a line over `WS_LINE_MAX` is dropped with a `Debug_printv`; returns `size` while connected, 0 when not. `close()` calls `t->close()` once.

- [ ] **Step 1: Write the failing tests** with a `FakeTransport` (queue of `{Rx, msg, binary}`, records sent lines):
  - `test_channel_line_text`: `wsChannelLine("hello", false)` == `mstr::toPETSCII2("hello") + "\r"`.
  - `test_channel_line_drops_inner_cr`: `"{\r\n \"a\": 1\r\n}"` → no `'\r'` before the final byte, the two `'\n'` kept.
  - `test_channel_line_binary_raw`: bytes `00 FF 0D` → `00 FF 0D 0D` (4 bytes: binary is raw, the inner CR is kept, then the line's CR).
  - `test_stream_message_then_zero`: queue Message `"hi"`; reads → line bytes, then 0, then (queue Timeout) `"\r"`, then 0.
  - `test_stream_timeout_gives_empty_line`: queue Timeout → first read returns 1 byte `'\r'`.
  - `test_stream_long_message_partial_reads`: a 300-byte message read with 64-byte buffers returns 64,64,64,64,45 (300 + CR) and only then 0.
  - `test_stream_server_close_ends_channel`: queue Closed → read returns 0, `eos()` true, a further read returns 0 without calling `receive` again.
  - `test_stream_write_lines`: write `"abc\rde"` then `"f\r"` → transport got `["abc", "def"]` (UTF-8 of the PETSCII input).
  - `test_stream_write_overlong_dropped`: a 1500-byte line then `"ok\r"` → only `"ok"` sent.
  - `test_stream_keeps_read_ahead`: `discardsReadAheadOnWrite()` is false.
- [ ] **Step 2: Run to verify they fail** — `pio test -e native -f native/test_ws` (to a log); Expected: compile errors for `ws_stream.h`.
- [ ] **Step 3: Implement `ws_stream.h/.cpp`, the `MStream` virtual and the `drive.cpp` condition** (`if( s != nullptr && (s->mode & rw) == rw && s->discardsReadAheadOnWrite() )`).
- [ ] **Step 4: Run to verify they pass** — Expected: all `test_ws` cases succeed; also run `pio test -e native -f native/test_cast` and confirm it still passes (it compiles `meatloaf.h`).
- [ ] **Step 5: Commit** — `git add lib/meatloaf/network/ws_stream.* lib/meatloaf/meatloaf.h lib/device/iec/drive.cpp test/native/test_ws/` ; message `feat(ws): WSMStream - one message per line, keeps read-ahead on PRINT#`.

---

### Task 3: `WSMSession`, `WSMFile`, `WSMFileSystem` and registration (device)

**Files:**
- Rewrite: `lib/meatloaf/network/ws.h`; Create: `lib/meatloaf/network/ws.cpp`
- Modify: `lib/meatloaf/meatloaf.cpp` (uncomment/replace the `ws.h` include at line ~180 and `WSMFileSystem wsFS;` at ~527; add `&wsFS,` in the network list near line ~649, all inside `#ifndef DISABLE_WS // MEATLOAF-GATE` under the existing `#ifndef MIN_CONFIG`)

**Interfaces:**
- Consumes: Task 1 (handshake, frames, assembler), Task 2 (`WSTransport`, `WSMStream`).
- Produces:
  - `class WSMSession : public TCPMSession, public WSTransport` — `WSMSession(const std::string &url)` parses scheme (`ws`/`wss`, case-insensitive), host, port (default 80/443), path+query (default `/`); sets `key` to `<scheme>://<host>:<port><path>#<n>` with a static counter; `keep_alive_interval = 0`; `bool useTLS() const override` per scheme; `void setProtocol(const std::string &)`; `void addHeader(const std::string &name, const std::string &value)`; `bool connect() override` = `TCPMSession::connect()` then the handshake within `WS_HANDSHAKE_MS` (key = base64 of 16 bytes from `esp_random()`), with leftover bytes kept as the start of the receive buffer; `bool sendText(...)`, `bool sendBinary(const std::string &)`; `Rx receive(...)` answers PING with PONG, replies to CLOSE with a close frame and returns `Closed`, ignores PONG; `void close() override` sends close 1000 (bound 500 ms), `disconnect()`, and `unhold()` if it holds; `bool keep_alive() override` returns `connected`. A recursive mutex wraps every socket use (pattern: `ChromecastMSession`). Socket reads are `MeatSocket::read` (non-blocking: `_MEAT_NO_DATA_AVAIL` = nothing yet, 0 = closed) polled with `vTaskDelay(pdMS_TO_TICKS(10))` until the deadline.
  - `class WSMFile : public MFile` — not a directory, `exists()` true, no listing; `getSourceStream()` creates a `WSMSession(url)`, connects (failure → `nullptr`), `SessionBroker::add(session->key, session)`, `session->hold()`, returns `make_shared<WSMStream>(url, session)`. `getDecodedStream(src)` returns `src`.
  - `class WSMFileSystem : public MFileSystem` — `MFileSystem("ws")`, `handles()` true for names starting `ws://` or `wss://` (case-insensitive).

- [ ] **Step 1: Build** — `PATH=~/.platformio/penv/bin:$PATH pio run -e fujiloaf-rev0 > <scratch>/ws3.log 2>&1`; Expected: SUCCESS. Record `.flash.text` from `xtensa-esp32-elf-size -A .pio/build/fujiloaf-rev0/firmware.elf` (window 3,342,304).
- [ ] **Step 2: Flash and verify on hardware** (console over TCP 23 on device 30, as `scratchpad/con.py` does; find a public echo server first, e.g. `wss://echo.websocket.org/` or `wss://ws.postman-echo.com/raw`, by testing it from the Mac):
  - `open 2 wss://<echo>` → `00, OK`; `write 2 hello0x0D`; `read 2` → the server's greeting (if any) or `hello` as one line ending in CR; a further read with nothing sent → a lone CR.
  - A message over 88 characters comes back whole.
  - `close 2` → the session disappears from the broker within a few seconds (log `Active sessions`).
  - `open 2 ws://192.168.1.162:<port>` against a local test server on the Mac (Python `websockets`), then stop the server → the next read ends the channel.
  - `open 2 wss://10.255.255.1/` (unreachable) fails within about 5 s.
  Expected: all as listed; record any deviation as a ruling.
- [ ] **Step 3: Commit** — `git add lib/meatloaf/network/ws.h lib/meatloaf/network/ws.cpp lib/meatloaf/meatloaf.cpp`; message `feat(ws): ws:// and wss:// filesystem (WSMSession, WSMFile, WSMFileSystem)`.

---

### Task 4: `clip` command and the Sonos message layer (pure)

**Files:**
- Modify: `lib/meatloaf/service/cast/cast_command.h/.cpp` (`CastVerb::Clip`), `lib/meatloaf/service/cast/cast_driver.h` (default `clip`), `lib/meatloaf/service/cast/cast_stream.cpp` (dispatch)
- Create: `lib/meatloaf/service/cast/cast_sonos_ws.h`, `lib/meatloaf/service/cast/cast_sonos_ws.cpp`
- Modify: `test/native/test_cast/test_cast.cpp`, `test/native/test_cast/engine_sources.cpp` (add `cast_sonos_ws.cpp`)

**Interfaces:**
- Produces:
  - `CastVerb::Clip`; `castParseCommand` sets `arg` = link and `level` = volume or -1. Rule: split on the last space; if the last token is all digits, it must be 0-100 (else `false`, err `bad volume`) and the rest (trimmed, non-empty) is the link; otherwise the whole argument is the link. No link → err `clip needs a link`. (Ruling against the spec's letter: the spec would treat `x 150` as a link with a space; refusing it with `bad volume` is what a person typing a volume expects. Record it in the ledger.)
  - `virtual CastResult clip(const CastMedia &, int32_t volume) { return CastResult::Fail("not supported"); }` on `CastDriver`.
  - `CASTMStream` handles `Clip` exactly like `Play` (resolve with `castResolveMedia`) then `driver_->clip(m, c.level)`.
  - In `cast_sonos_ws.h`: `#define SONOS_WS_API_KEY "123e4567-e89b-12d3-a456-426655440000"`, `#define SONOS_WS_PROTOCOL "v1.api.smartspeaker.audio"`, `std::string sonosWsUrl(const std::string &ip)` (`wss://<ip>:1443/websocket/api`), `std::string sonosWsHouseholdRequest()` (`[{},{}]`), `std::string sonosWsGroupsRequest(const std::string &household)`, `std::string sonosWsClipRequest(const std::string &player, const std::string &stream_url, int32_t volume)` (volume omitted when < 0), `bool sonosWsHouseholdId(const std::string &reply, std::string &id)` (header `householdId`), `bool sonosWsPlayerId(const std::string &reply, const std::string &ws_url, std::string &id, std::string &err)` (player whose `websocketUrl` == `ws_url`; missing → err `speaker not found`; no `AUDIO_CLIP` in `capabilities` → err `this sonos cannot play clips`), `bool sonosWsClipResult(const std::string &reply, std::string &err)` (header `success` true → true; else body `errorCode`/`reason` lowercased, preferring `reason`, default `clip failed`; unparseable → `bad response`).

- [ ] **Step 1: Write the failing tests** in `test_cast.cpp`:
  - `test_parse_clip_link_only`: `clip http://x/a.mp3` → `Clip`, arg `http://x/a.mp3`, level -1.
  - `test_parse_clip_with_volume`: `clip http://x/a.mp3 30` → level 30.
  - `test_parse_clip_volume_out_of_range`: `clip http://x/a.mp3 150` → false, err `bad volume`.
  - `test_parse_clip_needs_link`: `clip` and `clip 30` → false, err `clip needs a link`.
  - `test_stream_clip_default_not_supported`: `FakeDriver` without a `clip` override, write `clip http://x/a.mp3\r` → the next status line reads `error,,,"not supported"` (PETSCII), via the existing stream test helpers.
  - `test_sonos_ws_requests`: parse each builder's output with nlohmann: groups request header has `namespace` `groups:1`, `command` `getGroups`, `householdId`; clip request header `audioClip:1`/`loadAudioClip`/`playerId`, options `name` `Meatloaf`, `appId` `cc.meatloaf`, `streamUrl`, `volume` 30; with volume -1 there is no `volume` key.
  - `test_sonos_ws_household`: reply `[{"householdId":"Sonos_abc","success":false,"type":"globalError"},{"_objectType":"globalError","errorCode":"ERROR_MISSING_PARAMETERS"}]` → `Sonos_abc`.
  - `test_sonos_ws_player`: reply `[{"namespace":"groups:1","response":"getGroups","success":true},{"groups":[],"players":[{"id":"RINCON_1","websocketUrl":"wss://192.168.1.7:1443/websocket/api","capabilities":["PLAYBACK","AUDIO_CLIP"]},{"id":"RINCON_2","websocketUrl":"wss://192.168.1.8:1443/websocket/api","capabilities":["PLAYBACK"]}]}]` → `.7` gives `RINCON_1`; `.8` gives err `this sonos cannot play clips`; `.9` gives `speaker not found`.
  - `test_sonos_ws_clip_result`: success true → true; `[{"success":false},{"_objectType":"globalError","errorCode":"ERROR_INVALID_PARAMETER","reason":"Bad streamUrl"}]` → err `bad streamurl`; `garbage` → `bad response`.
  (Reply shapes follow Sonos's documented Control API and the sonos-websocket library; they are not captured from a speaker — say so in a comment above the fixtures.)
- [ ] **Step 2: Run to verify they fail** — `pio test -e native -f native/test_cast` (to a log); Expected: compile errors.
- [ ] **Step 3: Implement** the parse rule, the default `clip`, the dispatch and `cast_sonos_ws.*` (gated whole-file like the other cast sources).
- [ ] **Step 4: Run to verify they pass** — Expected: every `test_cast` case succeeds.
- [ ] **Step 5: Commit** — the files above; message `feat(cast): clip command and Sonos audioClip messages`.

---

### Task 5: `SonosDriver::clip`, docs, and the board builds

**Files:**
- Modify: `lib/meatloaf/service/cast/cast_sonos.h/.cpp`
- Modify: `docs/cast-sonos.md`, `AGENTS.md` (root, Important Notes + the December 2026 cast section), `lib/meatloaf/AGENTS.md` (cast section: `clip`; new short `ws://` section)

**Interfaces:**
- Consumes: Task 3 `WSMSession` (`setProtocol`, `addHeader`, `connect_timeout_ms`, `connect`, `sendText`, `receive`, `close`), Task 4 builders/parsers.
- Produces: `CastResult SonosDriver::clip(const CastMedia &m, int32_t volume) override` — refuses YouTube (`youtube not supported on sonos`) and images (`sonos cannot show images`); otherwise, within `SONOS_CLIP_MS`: session to `sonosWsUrl(dev_.ip)` (not registered with the broker), household id (cached), player id (cached), `loadAudioClip` with `m.value` as `streamUrl`, result via `sonosWsClipResult`; connection closed on every path; a connect, timeout or close without a reply → `no response`. With `DISABLE_WS` defined the override is compiled out, so the default `not supported` answers.

- [ ] **Step 1: Implement** `SonosDriver::clip`.
- [ ] **Step 2: Build three boards, one at a time** — `fujiloaf-rev0`, `esp32-s3-devkitc-1`, `lolin-d32-pro` (each to its own log). Expected: all SUCCESS. Record `.flash.text` and IRAM for the two ESP32 boards (`xtensa-esp32-elf-size -A`). If `lolin-d32-pro` overflows `iram0_2_seg`, add `-D DISABLE_WS` to its section in both `platformio.ini` and `platformio.ini.sample` with a comment giving the overflow, rebuild, and record it as a ruling.
- [ ] **Step 3: Verify on hardware** (fujiloaf-rev0): `clip <mp3 link>` on the Roku Ultra, the onn. box and the Apple TV answers `error,,,"not supported"` and does not disturb playback; on a Sonos it is unverified (no speaker on the network) — state that in the docs.
- [ ] **Step 4: Document** — `docs/cast-sonos.md`: a `clip <link> [volume]` section (plays over the current audio, S2 speakers with `AUDIO_CLIP`, the error texts, untested). Root `AGENTS.md`: an Important Notes bullet for `ws://` (one connection per OPEN, one message per line ending in CR with inner CRs dropped, empty line after 1 s, `discardsReadAheadOnWrite()`, `DISABLE_WS`), and a line in the cast section for `clip`. `lib/meatloaf/AGENTS.md`: the file map for `ws_proto`/`ws_stream`/`ws`, the native suite `test_ws`, and `clip` in the cast command list.
- [ ] **Step 5: Run both native suites** — `pio test -e native -f native/test_ws` and `-f native/test_cast`; Expected: all pass.
- [ ] **Step 6: Commit** — the files above (plus `platformio.ini.sample` if changed); message `feat(cast): Sonos clip over the local WebSocket API; docs`.
