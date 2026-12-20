# WebSocket client (`ws://`, `wss://`) and Sonos `clip`

Date: 2026-12-09. Status: approved in conversation (client only; one message per line; a long
message is delivered whole).

## Intent

A C64 program wants to sound an alert or notification on a speaker without stopping the music
that is playing there. Sonos speakers can do exactly that: an *audio clip* ducks the current
playback, plays the clip on top and restores it. That feature is only reachable through the
speaker's local control API, which is a WebSocket API. Meatloaf has no WebSocket client, so this
work builds a real one, as a filesystem like the other network schemes, and then uses it for the
Sonos clip.

Two deliverables:

1. **`ws://` and `wss://` as a Meatloaf filesystem** (`lib/meatloaf/network/ws.h`,
   replacing the dead Arduino code there): `WSMFileSystem`, `WSMFile`, `WSMSession`, `WSMStream`.
   A C64 can `OPEN 2,8,2,"wss://host/path"`, `PRINT#` messages and `INPUT#` replies.
2. **`clip <link> [volume]`** on a `cast://` channel, implemented for Sonos on top of
   `WSMSession`. Every other player answers `not supported`.

## Goals

- A correct RFC 6455 client: HTTP/1.1 upgrade with `Sec-WebSocket-Accept` checked, masked client
  frames, 7/16/64-bit payload lengths, fragmented messages reassembled, ping answered with pong,
  close answered and honoured.
- Works over plain TCP and TLS (`wss://`), with every wait bounded, since commands run on the IEC
  task.
- Extra request headers and a subprotocol can be supplied by Meatloaf code (Sonos needs both).
  *Builder's call, recorded:* a C64 program cannot set them yet; nothing needs it.
- The protocol code (frames, handshake, accept key) is pure and natively tested, like CastV2.
- Sonos `clip` plays a link over the current playback and reports the speaker's error if it
  refuses.

## Non-goals

- No WebSocket **server** (the old `ws.h` server mode is dropped).
- No `clip` on Chromecast, Roku, Fire TV or Apple TV (decided: Sonos only for now; those players
  cannot overlay, and a pause/play/resume swap is not wanted).
- No permessage-deflate or other extensions; none are requested in the handshake.
- No following of HTTP redirects during the upgrade.

## Anti-goals

- A clip must never stop, replace or lose what the speaker was playing.
- A dead or silent server must never hold the IEC task: no unbounded connect, handshake, read or
  write.
- A channel must never end just because no message has arrived yet (the read/EOS trap that
  `cast://` documents).

## Constraints

- ESP-IDF, `-fno-exceptions`: no throwing parsers on network input; nlohmann JSON only through the
  non-throwing `parse(..., nullptr, false)` form.
- Build on `MeatSocket` / `TCPMSession` (`network/tcp.h`): its TLS mode does not verify the peer,
  which Sonos's self-signed certificate on port 1443 needs.
- Pure files have no `esp_*`, `fnSystem.h`, `mbedtls` or `device/iec` includes, so the native
  suites can build them. The native environment has no mbedtls, so SHA-1 and base64 for the
  accept key are implemented in the pure file (small and well known; tested against RFC 6455's
  example).
- New source files carry the GPL v3 header.
- Flash: `lolin-d32-pro` had about 1.9 KB of `iram0_2_seg` headroom when last measured. If the
  client does not fit there, gate it with `DISABLE_WS` (whole-file `MEATLOAF-GATE`) on that board.

## Approaches considered

1. **Own WebSocket client on `MeatSocket`** (chosen). Small, every timeout under our control,
   testable natively, reuses the TLS path the Chromecast driver already proved.
2. **Espressif `esp_websocket_client`.** Less code, but a new external dependency with its own
   task, harder to bound from a C64 command, and more flash on boards near the limit.
3. **Pause, play, resume over Sonos UPnP.** Rejected: it interrupts the music.

## Design

### Protocol layer (pure): `lib/meatloaf/network/ws_proto.h/.cpp`

- `wsHandshakeRequest(host, port, path, key_b64, protocol, extra_headers)` builds the upgrade
  request (`Host` without the port when it is the default for the scheme).
- `wsAcceptKey(key_b64)` = base64(SHA-1(key + `258EAFA5-E914-47DA-95CA-C5AB0DC85B11`)).
- `wsParseHandshakeResponse(buf, expected_accept, consumed, err)`: complete-header detection,
  status 101, `Upgrade: websocket`, `Connection: upgrade` (case-insensitive, token list), the
  accept value, and the chosen subprotocol. Anything else is an error with a short reason
  (`websocket refused: http 404`, `websocket bad accept`). Bytes after the header are left in the
  buffer (a server may send a frame right after the 101).
- `wsEncodeFrame(opcode, payload, mask_key, fin)` — client frames are always masked.
- `wsTakeFrame(buf, frame, err)` — decodes one complete frame from the front of a buffer or
  reports "need more"; rejects masked server frames, reserved bits, unknown opcodes, control
  frames over 125 bytes or fragmented, and payloads over a limit (`WS_MESSAGE_MAX`, 16 KB).
- `WSMessageAssembler` — joins continuation frames into one message; a new data frame while one
  is open, or a message over the limit, is a protocol error.
- `wsCloseFrame(code, reason)` and parsing of the close code from a close payload.

### Session: `WSMSession : TCPMSession` (`ws.h/.cpp`)

- Constructed from a `ws://` or `wss://` URL; `useTLS()` follows the scheme; default ports 80/443.
- `setHeaders(...)` / `setProtocol(...)` before `connect()`.
- `connect()`: TCP/TLS connect bounded by `connect_timeout_ms`, then the handshake within a
  deadline (default 5 s), with a random key from `esp_random()`.
- `send(text or binary, deadline)`, `receive(message, deadline)` — the latter answers pings,
  answers a close and marks the session closed, and returns one whole message or times out.
- A recursive mutex around every socket use (the broker task may call `disconnect()`).
- **One connection per open.** *Builder's call, recorded:* a WebSocket conversation is per
  connection, so two opens of the same URL must not share one (they would steal each other's
  messages, and one `close()` would end the other). Each `WSMStream` registers its own session
  with `SessionBroker::add()` under a unique key (`ws(s)://host:port/path#<n>`) and holds it
  (`hold()`) while open; the Sonos clip uses a session it never registers. Broker keep-alive is
  disabled (`keep_alive_interval = 0`): pings from the server are answered whenever the stream
  reads.

### File and filesystem

- `WSMFileSystem` handles `ws:` and `wss:` (scheme match, case-insensitive), registered in
  `MFSOwner::availableFS` in the network section (not under `MIN_CONFIG`).
- `WSMFile`: not a directory, no listing, `exists()` true, `getSourceStream()` returns a
  `WSMStream`.

### Stream on a C64 channel: `WSMStream`

- **Write:** bytes go through a line buffer (same idea as `CastLineBuffer`); each CR-terminated
  line is sent as **one text message**, converted PETSCII → UTF-8 first. A line over 1024 bytes
  is dropped and reported in the log.
- **Read:** each received text message is delivered UTF-8 → PETSCII **whole, followed by a CR**
  (decided). A CR inside a message is dropped, so the only CR is the message's end; line feeds are
  kept. A message of up to 88 characters fits `INPUT#`; a longer one is read with a `GET#` loop up
  to the CR (`INPUT#` would stop with `?STRING TOO LONG`). Binary messages are delivered raw,
  followed by a CR.
- **A `PRINT#` must not lose received data.** `iecDrive::write()` calls `clearReadBuffer()` on any
  read/write stream after a write, which suits `cast://` (its status is rebuilt) but would cut the
  head off a real message. *Builder's call, recorded:* `MStream` gains a virtual (default: clear,
  as now) that `WSMStream` overrides to keep the read-ahead, and `drive.cpp` asks it.
- **Waiting:** a read with nothing queued waits up to `WS_READ_WAIT_MS` (1 s) for a message. If
  none arrives it returns an **empty line (a lone CR)**, and the next read returns 0, so each
  channel refill is exactly one line and the channel never ends while the connection is up — the
  same alternation `cast://` uses. A program polling with `INPUT#` sees an empty string.
- **End:** when the server closes the connection or it drops, the stream reports end of stream
  (the C64 sees `ST=64`); writes then answer an error.
- `close()` sends a close frame (best effort, short bound) and releases the hold.

### Sonos `clip`

- `CastVerb::Clip`, parsed from `clip <link> [volume]`: the last token is the volume when it is a
  whole number 0-100 and a link precedes it. `clip` with no link is a syntax error.
- `CastDriver::clip(const CastMedia &, int32_t volume)` (volume -1 = the speaker's default);
  default answer `not supported`.
- The link is resolved exactly like `play` (`castResolveMedia`, so local paths are served by
  Meatloaf's web server). YouTube links and pictures are refused (`youtube not supported on sonos`,
  `sonos cannot show images`).
- `SonosDriver::clip()` within one deadline (`SONOS_CLIP_MS`, 6 s):
  1. `WSMSession` to `wss://<ip>:1443/websocket/api` with `X-Sonos-Api-Key:
     123e4567-e89b-12d3-a456-426655440000` and subprotocol `v1.api.smartspeaker.audio`.
  2. Household id: send `[{},{}]`; read `householdId` from the reply header.
  3. Player id: `[{"namespace":"groups:1","command":"getGroups","householdId":…},{}]`; take the
     player whose `websocketUrl` is this speaker's URL. If its `capabilities` lack `AUDIO_CLIP`,
     answer `this sonos cannot play clips`.
  4. `[{"namespace":"audioClip:1","command":"loadAudioClip","playerId":…},{"name":"Meatloaf",
     "appId":"cc.meatloaf","streamUrl":…,"volume":…}]` (volume only when given).
  5. Success = reply header `"success": true`; otherwise the reply's `errorCode`/`reason`
     (lowercased) becomes the error text.
  The player id is cached per driver; the connection is closed after the clip.
- Pure helpers for the messages and replies go in `cast_sonos_ws.h/.cpp` and are tested in
  `test_cast`.
- The status line is unchanged by a clip (the clip is not "what is playing").

## Testing

- New native suite `test/native/test_ws`: SHA-1/base64 against known vectors and RFC 6455's
  accept example, handshake request text, handshake response accept/refuse cases, frame encode
  (masking, 7/16/64-bit lengths) and decode (split buffers, every rejection), message assembly,
  close frames.
- `test_cast`: `clip` parsing (with and without volume, link with a trailing number that is not a
  volume), Sonos message builders and reply parsers using replies shaped like the sonos-websocket
  library's.
- Hardware: `wss://` against a public echo server and `ws://` against a local test server from a
  C64 and the console. **There is no Sonos on the test network**, so `clip` on a real speaker is
  unverified; that is stated wherever it is documented.

### Gating

`ws.cpp` and `ws_proto.cpp` are whole-file gated on `DISABLE_WS` (`MEATLOAF-GATE`) and not built
under `MIN_CONFIG`. With the client gated off, `SonosDriver::clip()` answers `not supported`.
The new files are `lib/meatloaf/network/ws.h/.cpp`; the web server's `lib/www/ws/ws.h/.cpp` is a
different module with the same file names, so includes use paths that cannot be confused.

## Left to the builder

File split inside `ws.cpp`, buffer sizes, the exact log lines, and how the line buffer is shared
with `cast://` (reuse `CastLineBuffer` or a small copy) are the builder's calls.
