# `cast://` — discovering and controlling network media players

Date: 2026-12-01. Status: design, approved approach A.

## Intent

A C64 program should be able to find the media players on the local network (Chromecast, Roku,
Apple TV, Fire TV, Samsung Tizen ...) and drive them through Meatloaf: play a YouTube link, an
internet audio/video URL, or a file stored on the Meatloaf itself; pause, resume, fast-forward,
rewind, stop; and read back what is playing, its play state, current position and duration.

It is a Meatloaf virtual filesystem like `mdns://` and `mqtt://`: a listing shows the discovered
players, and opening one gives a `CASTMStream` that takes commands on write and returns status on
read. A C64 program written against it works unchanged on every supported player.

## Goals

- `LOAD"$CAST://",8` (and console `ls cast://`) lists every discovered player with its type.
- `OPEN 2,8,2,"cast://<device name>"` opens a control channel.
- Commands (one per `PRINT#` line): play a YouTube link, play an http(s) URL, play a local file;
  pause, resume, stop, fast-forward, rewind, seek.
- Status (one line per `INPUT#`): state, position, duration, what is playing.
- Phase 1 drivers: **Roku** (all commands incl. YouTube) and **Chromecast** (all commands; direct
  URLs and local files — YouTube *loading* on Chromecast is phase 2).
- Every other type (Apple TV, Fire TV, Samsung Tizen) has its own driver file from the start,
  appears in listings when discovered, and answers "not supported" to commands.

## Non-goals

- Loading YouTube videos on Chromecast (phase 2, see the Chromecast driver).
- Apple TV, Fire TV and Samsung control (phase 2+; Apple TV needs HomeKit pairing — SRP, Ed25519,
  ChaCha20 — which is as much work as everything else here combined).
- Volume, app launching other than what playback needs, remote-control keypad emulation, queues
  and playlists.
- Playing files from inside a disk image, an archive or a network share (`/sd/x.zip/song.mp3`,
  `smb://...`). Only plain files on `/sd` and flash that the web server can serve as-is.
- Transcoding. What the player cannot decode, it cannot play.
- Meatloaf acting as a cast *receiver*.

## Anti-goals (would make this a failure even if it works)

- **Inventing status.** A field a player cannot report is left empty, never estimated. A C64
  program must be able to trust every number it reads.
- **Per-type behaviour leaking to the C64.** Command syntax and status format are identical on
  every player; differences are only in which fields are empty and which commands answer
  "not supported".
- **A new resident task or a broken board.** No new FreeRTOS task (task stacks are internal DRAM,
  see AGENTS.md); no flash-text overflow on the small-window ESP32 boards.
- **Two tasks on one socket unguarded** (the NFS `0x6400` lesson, AGENTS.md).

## Constraints

- ESP32 (non-S3) flash-text window: `fujiloaf-rev0` has ~100 KB free. The feature is behind a
  gate and must be measured (`xtensa-esp32-elf-size -A`) on that board.
- ESP-IDF is `-fno-exceptions`: no `std::stoi`, no throwing nlohmann accessors on device data
  (use `strtol`, check JSON types first, as the `json_int`/`json_str` rule in AGENTS.md).
- `lib/meatloaf` must stay free of `device/iec` includes (native test build).
- Names are UTF-8 internally; PETSCII only at the IEC boundary (AGENTS.md).
- A Chromecast control channel is a second long-lived TLS session; with PSRAM that is fine
  (`CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC=y`), without PSRAM it will likely fail — same as FTPS.

## Approaches considered

- **A. One `cast://` filesystem with a driver per device type — chosen.** `CASTMStream` alone
  parses commands and formats status; a `CastDriver` interface per type does the protocol work.
  One command language, one status format, a new type is one file.
- B. One scheme per type (`roku://`, `chromecast://`) plus an aggregating `cast://` listing.
  Rejected: command parsing and status formatting would be duplicated per type and drift; C64
  programs would have to know the device kind.
- C. Control through `mdns://`. Rejected: needs special cases in a shared MFile, and SSDP-only
  devices (Roku) are not in it.

## Design

### Files

```
lib/meatloaf/service/cast.h / cast.cpp          CASTMFileSystem, CASTMFile, CASTMStream, CASTMSession
lib/meatloaf/service/cast/cast_driver.h         CastDriver interface, CastStatus, CastDevice
lib/meatloaf/service/cast/cast_command.h/.cpp   command parser + status formatter (pure, native-tested)
lib/meatloaf/service/cast/cast_ssdp.h/.cpp      SSDP M-SEARCH + response parsing
lib/meatloaf/service/cast/cast_roku.cpp/.h      Roku ECP driver           (phase 1)
lib/meatloaf/service/cast/cast_chromecast.cpp/.h CastV2 driver            (phase 1)
lib/meatloaf/service/cast/cast_appletv.cpp/.h   stub: discovery only      (phase 2)
lib/meatloaf/service/cast/cast_firetv.cpp/.h    stub: discovery only
lib/meatloaf/service/cast/cast_tizenos.cpp/.h   stub: discovery only
```

The existing `#if 0` example apps in those files are replaced; their protocol notes (endpoints,
app ids, message shapes) are the starting reference. `cast_channel.proto` stays as documentation of
the hand-encoded message.

### Classes

- **`CASTMSession`** (`SessionBroker::obtain<CASTMSession>("cast", 0)`, keep-alive off):
  discovery and the device registry. Runs discovery on first listing or on a lookup miss, caches
  the result for 60 s (my call). Discovery sources:
  - mDNS via the existing `MDNSMSession::discoverServices()` for `_googlecast._tcp` (Chromecast,
    name from TXT `fn`), `_airplay._tcp` (Apple TV), and whatever the Tizen/Fire TV stubs need.
  - SSDP `M-SEARCH` (`cast_ssdp`) for `roku:ecp` and `urn:dial-multiscreen-org:service:dial:1`
    (Fire TV, Samsung). Roku's friendly name comes from `GET :8060/query/device-info`
    (`user-device-name`, falling back to `friendly-device-name`).
  - mDNS and SSDP run within one bounded window (~3 s total, my call), not back to back.
  A device record (`CastDevice`): display name, type, IP, port, plus type-specific fields
  (Chromecast id). Duplicates (one box answering both mDNS and SSDP) are merged by IP + type.
- **`CASTMFile`**: root path lists devices; a device path `exists()`, is not a directory, and its
  `getSourceStream()` returns a `CASTMStream` bound to that device's driver.
- **`CASTMStream`**: owns the command/status protocol below; holds a `std::shared_ptr<CastDriver>`.
- **`CastDriver`** (interface):
  `play(const CastMedia&)`, `pause()`, `resume()`, `stop()`, `seekTo(sec)`, `seekBy(±sec)`,
  `fastForward()`, `rewind()`, `next()`, `previous()`, `status(CastStatus&)`, each returning a result + error text.
  `CastMedia` = { kind: youtube|url, youtube id or URL, content type guessed from extension }.
  Stub drivers return "not supported" for everything; `next()`/`previous()` default to that too.
- **Per-device sessions**: a driver that needs a persistent connection (Chromecast) holds an
  `MSession` subclass from `SessionBroker`, keyed by device IP:port.

### Listing

```
0 "cast devices    " {{id}} NN      (NN = device count)
0    "living room tv"     roku
0    "kitchen speaker"    ccast
0    "bedroom"            atv
```

Type column (my call): `roku`, `ccast`, `atv`, `ftv`, `tizen`. Names are lowercased for the
listing (so they render as unshifted PETSCII), and device lookup is case-insensitive and accepts
CBM wildcards (`cast://living*`). On a name collision the later device gets ` 2`, ` 3` ...

### Commands (`PRINT#`, one per line, CR-terminated, case-insensitive verb)

| command | meaning |
|---|---|
| `play <link>` | YouTube URL (`youtube.com/watch?v=`, `youtu.be/`, `youtube.com/shorts/`), an `http://`/`https://` URL, or an absolute local path (`/sd/...`, `/...`) |
| `pause` / `resume` / `stop` | as named |
| `seek <n>` | absolute, seconds |
| `seek +<n>` / `seek -<n>` | relative, seconds |
| `next` / `prev` | next / previous item of the player's playlist (queue); no argument; `previous` is accepted as an alias |
| `ff [n]` / `rew [n]` | fast-forward / rewind; default n = 30 s (my call) |

`ff`/`rew` map to a relative seek where the player supports seeking (Chromecast) and to the
player's own scan keys where it does not (Roku `Fwd`/`Rev` keypress); `n` is ignored there.
Unknown verb or bad argument → error (below). Command lines are read until CR; a write without CR
is buffered until one arrives (my call).

**Local files.** A `play` argument that is an absolute path is checked with `MFSOwner::File()` →
`exists()` and must be a plain file on flash or SD; it becomes
`http://<meatloaf-ip>/<path, percent-encoded per segment>`. Meatloaf's web server already serves
files outside the web root raw with `Range` support (`webdav_get`) and wakes lazily on first
access. Files *inside* the web root (`/www`, `/sd/www`) go through `send_file()` instead, which may
swap in a `.gz` sibling and has unverified `Range`; those are refused with an error (my call) rather
than adding a route. Range through the lazy server's loopback-proxy handover is unverified and is a
named hardware test item. Relative paths are not supported (the stream does not know the drive's cwd).

### Encoding (my call, follows the repository rule)

Bytes on the data channel are PETSCII. `CASTMStream::write()` converts each command line with
`mstr::toUTF8()` before parsing, and `read()` converts each status line with `mstr::toPETSCII2()`.
That round-trips case exactly: unshifted letters typed on the C64 become lowercase, shifted letters
become uppercase, so a case-sensitive YouTube id typed as `dQw4w9WgXcQ` arrives intact, and the
lowercase status words (`playing`) arrive as the unshifted PETSCII a BASIC `IF S$="PLAYING"` typed
in the default character set compares against. **Nothing in a URL, id or path is case-folded**;
only the command verb and status words are compared case-insensitively. The console `write`/`read`
commands go through the same PETSCII encoding, so console tests exercise the same path.

### Status (`INPUT#`)

One line per read, CR-terminated:

```
<state>,<position>,<duration>,"<source>"
playing,42,212,"youtube:dQw4w9WgXcQ"
paused,10,,"http://192.168.1.20/sd/music/song.mp3"
idle,,,""
error,,,"not supported"
```

- state: `idle`, `buffering`, `playing`, `paused`, `error` (my call on the set).
- position/duration: whole seconds; **empty when the player does not report them**.
- source: quoted so `INPUT#` reads it as one field even with commas; YouTube shown as
  `youtube:<id>` (case preserved), everything else as the URL that was sent.
- A failed command makes the **next** status line an `error` line carrying the message; the line
  after that is live status again (my call). This keeps errors visible to a BASIC program that only
  reads the data channel.

**How reads interact with the channel handler (settled from `drive.cpp`, no change there).**
`iecChannelHandlerFile::readBufferData()` calls `read()` in a loop until it fills 512 bytes, the
stream reports `eos()`, or a read returns 0 — it *breaks* on 0 without latching EOS, and latches
EOS only when a whole refill got nothing. `iecChannelHandlerFile::write()` on an `in|out` stream
already discards the read-ahead and clears EOS (that is what full-mode HTTP relies on). So
`CASTMStream::read()` works like this:

1. No line pending → query the driver, build one status line, deliver it.
2. Line fully delivered → the next `read()` returns 0 once (ends this refill), and clears
   "delivered", so the following `read()` (next refill) builds a fresh line.
3. `eos()` is false while open. `write()` discards any partially delivered line.

Result: exactly one driver query per refill, never a latched EOS on an open channel, and a status
read after a `PRINT#` reflects that command. `IECFileDevice` reads up to two bytes ahead, so a
refill can be triggered just after the previous CR; `iecDrive::write` therefore calls
`clearReadBuffer(channel)` after a write on a read/write channel, discarding those bytes. Accepted
staleness remains for repeated `INPUT#` with no write between: a line may be one `INPUT#` older
than the moment it is read. Status lines are capped at 88 bytes (CR included). Status queries are bounded by the 3 s reply timeout.

### Roku driver (ECP, HTTP on :8060, no auth)

- YouTube: `POST /launch/837?contentId=<id>&mediaType=movie`.
- URL / local file: `POST /input/15985?t=v|a&u=<url-encoded>` (Roku's built-in media player
  channel; `t=a` for audio extensions).
- pause/resume: `POST /keypress/Play` toggles — the driver checks `/query/media-player` first and
  only sends it when the state actually needs to change. stop: `keypress/Back` then `Home`
  (my call). ff/rew: `keypress/Fwd`, `keypress/Rev`. `seek`: not supported (Roku ECP has no seek).
  `next`/`prev`: not supported (ECP has no playlist control for the media player) - fail with
  `next not supported on roku` / `prev not supported on roku`.
- status: `GET /query/media-player` XML: `state`, `position` and `duration` (`"12345 ms"`).
  For apps that do not report them (YouTube on some firmware) the fields stay empty.
- HTTP through a raw `esp_http_client` handle created per request (amended 2026-12-04; was `MeatHttpClient`). A fresh handle avoids `MeatHttpClient`'s sticky `_error` and range-paging state; each request has a 3 s socket timeout plus a 3 s absolute read deadline.

### Chromecast driver (CastV2)

- Transport: **the existing TCP classes, extended for TLS** (decided). `MeatSocket`
  (`lib/meatloaf/network/tcp.h`) gains an optional TLS mode backed by esp-tls: connect with
  `esp_tls_conn_new_sync()` (bounded by the same `timeout_ms` the plain connect honours), read/write
  through `esp_tls_conn_read/write` treating `ESP_TLS_ERR_SSL_WANT_READ/WANT_WRITE` as "retry",
  non-blocking reads check `esp_tls_get_bytes_avail()` before polling the socket (mbedTLS can hold a
  decrypted record while the socket reads empty — the FTPS lesson in AGENTS.md), and
  `esp_tls_conn_destroy()` owns the descriptor on close. A new `TCPSMSession` (scheme `tcps`,
  subclass of `TCPMSession`, overriding `getScheme()` and enabling TLS) exists so `SessionBroker`
  keys TLS and plain sessions separately — the same reason `FTPSMSession` exists. `tcps://` is
  registered alongside `tcp://` only if that costs nothing extra (builder's call); the Chromecast
  driver obtains `TCPSMSession` directly. Plain `tcp://` behaviour must not change (modem, IRC).
- TLS to `<ip>:8009`, certificate not verified (self-signed by design; `skip_common_name` and no
  CA bundle for this session only). Messages are
  length-prefixed (4-byte BE) protobuf `CastMessage` — 7 fields, **hand-encoded/decoded**, no nanopb.
  JSON payloads via the nlohmann already linked (type-checked access only).
- Handshake: `CONNECT` to `receiver-0` → `GET_STATUS`.
- URL / local file: `LAUNCH` Default Media Receiver `CC1AD845`, wait for `RECEIVER_STATUS` with its
  `transportId`, `CONNECT` to it, `LOAD` with `contentId`, `contentType`, `streamType BUFFERED`.
- YouTube: **deferred to phase 2** (decided). `play <youtube link>` on a Chromecast answers
  "not supported" in phase 1. Reason: loading a video into the YouTube receiver (`233637DE`) is not
  documented; working senders (pychromecast/casttube) go through YouTube's undocumented "lounge"
  API over HTTPS, which can break without notice. YouTube media *started by another sender* is
  still controlled and reported in phase 1, since that uses the documented media namespace.
- pause/resume/stop/seek: `PAUSE`, `PLAY`, `STOP`, `SEEK` on the media namespace with the
  `mediaSessionId` from the last `MEDIA_STATUS`. ff/rew = relative `SEEK`.
- next/prev: `QUEUE_UPDATE` with `jump` +1 / -1 and the `mediaSessionId` on the media namespace,
  after the same refresh-status-first step as pause/resume (so a queue started by another sender
  works). No media session: `nothing playing`; a single LOADed item has no queue and the
  receiver's `INVALID_REQUEST` reason is surfaced.
- status: `GET_STATUS` on the media namespace → `playerState`, `currentTime`, `media.duration`,
  `media.contentId`.
- **Media started by another sender** (a phone casting) is controllable and reported (my call,
  required by the "never invent status" anti-goal): on open and on each status query the driver
  reads `RECEIVER_STATUS`, joins the running app's `transportId` if it is not already connected,
  and uses its `mediaSessionId`. Only a receiver with no app/media reports `idle`.
- Connection lifetime: one TLS connection per device, held in a `SessionBroker` session while any
  stream to it is open. The receiver expects heartbeats: the session's `keep_alive()` (interval
  5 s) sends `PING`/answers `PING` and drains pending messages. **Every use of the TLS connection
  — from the IEC task's stream and from the broker's keep-alive — takes the session's mutex.**
  A dropped connection is re-established on the next command; the receiver keeps playing without
  a connected sender, so status is recovered by reconnecting and asking.
- All waits for a reply are bounded (my call: 3 s), returning an error rather than blocking the bus
  task indefinitely. As built: each reply wait 3 s, a whole control or status command 5 s, `play`
  9 s (connect + LAUNCH + LOAD does not reliably fit 3 s); every loop checks its absolute deadline
  itself so a frame flood cannot extend it.

### Build gate and registration

- New gate `DISABLE_CAST` (marked `MEATLOAF-GATE`) wrapping both `.cpp` translation units and the
  header include, the `castFS` instance and its entry in `MFSOwner`'s list in `meatloaf.cpp`
  (lib/ sources are plain objects — gating only the caller frees nothing). Registered inside the
  existing `!MIN_CONFIG && !MEATLOAF_FS` service section.
- Must link on `fujiloaf-rev0`, `lolin-d32-pro`, `esp32-s3-devkitc-1`; report the flash-text delta
  on `fujiloaf-rev0`. If it does not fit there, set `DISABLE_CAST` for that board rather than trim
  other features.
- New sources must be added to `src/CMakeLists.txt` if `lib/meatloaf/service/cast/` is not already
  globbed; delete `CMakeCache.txt` after adding files (AGENTS.md).

### Testing

- Native suite `test/native/test_cast/`: command parser (every verb, YouTube link forms, bad
  input), status formatter (empty fields, quoting, error-line-once), local path → URL mapping
  (percent-encoding), SSDP response parsing, Roku `media-player` / `device-info` XML parsing,
  CastV2 frame encode/decode round trip **against bytes produced by a reference encoder**
  (protoc / pychromecast capture), not only against itself.
- Hardware: listing, every command and status on a real Roku and a real Chromecast, from the
  console (`open`/`write`/`read`) and from a C64 BASIC program; a local `/sd` file played on both.

## What's left to the builder

- Internal structure of the drivers, HTTP helper choice, XML parsing approach (small hand parser
  is fine).
- Exact SSDP/mDNS timing within the ~3 s budget.
- Content-type table for local/URL media.
- Whether `CASTMSession` reuses `MDNSMSession`'s cache or queries it directly.
