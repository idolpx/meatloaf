# cast:// Fire TV driver over ADB

Branch `feature/cast-fs`. Extends `docs/superpowers/specs/2026-12-01-cast-filesystem-design.md`.

## Intent

The two Fire TVs are discovered and listed by `cast://` but every command answers
`not supported` (`cast_firetv.cpp` is a stub). The user wants to drive them from the C64 like the
Roku, Chromecast and Sonos: play **YouTube links, their own files (SD card / flash, served by
Meatloaf's web server) and web streams**, with pause/resume/stop and a status line.

Fire TV has no network "play this URL" API. ADB over the network (TCP 5555, "ADB debugging" in
Developer options) is the general control path every third-party tool uses, so the driver speaks
the ADB wire protocol and runs shell commands on the TV.

## Goals

- `play <youtube link|url|local path>` on a Fire TV.
- `pause`, `resume`, `stop`, `ff [n]`, `rew [n]`, `next`, `prev`, `vol +n/-n`, `mute`, `unmute`.
- A status line with state and, where the playing app publishes it, position and duration.
- A first-use flow that tells the C64 user to press Allow on the TV, and works without further
  prompts after "Always allow".

## Non-goals

- `seek <n>` to an absolute time, and an absolute `vol <n>`: Android has no way to do either to
  another app from the shell. Both answer an explicit error (`seek not supported`,
  `fire tv can only step volume`), like Roku.
- Installing apps, sideloading, or anything else ADB can do beyond playback control.
- Android 11 "wireless debugging" (TLS pairing with a code). Fire OS uses classic TCP 5555.
- Turning ADB on for the user; that is a one-time step on each TV.
- Apple TV / AirPlay (deferred, separately).

## Anti-goals

- A command that hangs the IEC bus. Every wait is bounded, as for the other drivers.
- A wrong success: a command must not answer OK when nothing happened on the TV. For `play` that
  means `am start` must report success. For the key-event commands (pause, resume, stop, ff, rew,
  next, prev, volume, mute) a delivered key is success, as for Roku: Android gives no way to see
  whether the app acted on it, and Silk publishes nothing to check. *(builder-check call)*
- Blocking the bus for the one-time RSA key generation.

## Approaches considered

1. **Hand the URL to Android with a MIME type and let it pick the app; fall back to the Silk
   browser when nothing handles it.** (Picked by the user.) Works with no setup beyond ADB, uses
   VLC/Kodi when installed.
2. Require VLC and address it by package. Predictable control, but needs an install on both TVs.
3. Always open URLs in Silk. Simplest; pause/seek unreliable and Silk wraps the video in a page.

DIAL + the undocumented YouTube lounge API was rejected earlier: YouTube only.

## Design

### Protocol (ADB over TCP)

Messages are a 24-byte little-endian header `command, arg0, arg1, data_length, data_crc32,
magic (= command ^ 0xFFFFFFFF)` followed by the payload. Commands: `CNXN`, `AUTH`, `OPEN`, `OKAY`,
`WRTE`, `CLSE`.

- Connect: send `CNXN` (version `0x01000001`, maxdata 4096, `"host::meatloaf\0"`). With version
  0x01000001 the data checksum is not checked; send it anyway (sum of bytes, which is what the
  field holds for older devices).
- The TV answers `AUTH TOKEN` (arg0 = 1) with a 20-byte token. Reply `AUTH SIGNATURE` (arg0 = 2)
  with the token signed by our RSA-2048 key: PKCS#1 v1.5 over the token as if it were a SHA-1
  digest (`mbedtls_rsa_pkcs1_sign` with `MBEDTLS_MD_SHA1` and the token as the hash).
- If the TV does not know the key it sends another `AUTH TOKEN`; reply `AUTH RSAPUBLICKEY`
  (arg0 = 3) with the public key in Android's format (base64 of `{len=64 words, n0inv, n[64],
  rr[64], exponent}` little-endian, then `" meatloaf@cast\0"`). The TV shows its "Allow
  debugging?" prompt and answers `CNXN` only after the user presses Allow. The command answers
  `allow debugging on the tv`, but the half-open connection is KEPT in the session (closing it may
  dismiss the prompt): later commands see the session still waiting, read any `CNXN` that has
  arrived, and answer the same text until it does. A pending connection is given up after 60 s
  (adb's own wait), and the next command starts over with a new prompt. Keep-alive leaves a
  pending connection alone. *(builder-check call)*
- A shell command: `OPEN` (local id, `"shell:<cmd>\0"`), read `OKAY`, collect `WRTE` payloads
  (answering each with `OKAY`) until `CLSE`, answer `CLSE`. Output capped (8 KB is ample for the
  commands below; `dumpsys` output is truncated with the cap noted in the log).

### Key

- Generated once with mbedTLS (`mbedtls_rsa_gen_key`, 2048 bits, e = 65537) and stored as PEM in
  INTERNAL FLASH at `/.sys/adbkey`, always, even when an SD card is mounted (`mlConfig` follows the
  card; the key must not, or removing the card would mint a new key and every TV would prompt
  again). It identifies Meatloaf to every Fire TV, so one key, not one per TV. A key file that
  cannot be parsed is logged and replaced, which means one new prompt per TV.
  *(builder-check call)*
- Generation takes seconds on an ESP32. It must not run on the IEC task inside a command: the
  first command that needs a key starts generation on a background task (internal-DRAM stack,
  see the task-stack rules in AGENTS.md) and answers `generating adb key, try again`. Status
  reports the same text as an error while it runs.

### Session

`FireTvMSession : TCPMSession`, scheme `adb`, key `adb://<ip>:5555`, held while a stream is
open (`MSession::hold()`), the same lifecycle as `ChromecastMSession`: a recursive mutex around
every socket use including `keep_alive()`/`disconnect()`; `keep_alive()` takes the mutex with a
zero wait and answers true when a command holds it. The connection stays authorised for its life,
so commands after the first pay no handshake. Port is always 5555, not the mDNS `_amzn-wplay`
port.

### Commands

| command | shell |
|---|---|
| play YouTube | `am start -a android.intent.action.VIEW -d 'https://www.youtube.com/watch?v=<id>'` |
| play url / local file | `am start -a android.intent.action.VIEW -d '<url>' -t '<video/*|audio/* or exact type>'`; if the output says no activity resolves the intent, `am start -a android.intent.action.VIEW -d '<url>'` (Silk) and answer OK with the status source noting `browser` |
| pause / resume / stop | `input keyevent 127` / `126` / `86` |
| ff / rew | `input keyevent 90` / `89` (n ignored, as Roku) |
| next / prev | `input keyevent 87` / `88` |
| vol +n / -n | `input keyevent 24` / `25`, repeated, max 25, one budget |
| mute / unmute | `input keyevent 164` (toggle, as Roku) |
| status | `dumpsys media_session`, parse the active session's `PlaybackState` (state, position) and metadata duration where present |

- URLs are single-quoted for the shell with `'` escaped as `'\''`. Local files go through the
  existing `castResolveMedia()` (served by Meatloaf's web server), exactly as for Chromecast.
- `am start` errors (`Error:` lines, `No Activity found`) become the command's error text; a
  successful `am start` is OK.
- No active media session: if Silk is the focused window (`dumpsys window` `mCurrentFocus`
  names `com.amazon.cloud9`), report `playing` with source `browser` and empty position and
  duration; otherwise `idle`. Observed, never remembered from the last `play`. *(builder-check
  call)*
- MIME type for `-t`: the exact type when `castContentType()` knows the extension, else `video/*`
  (stream URLs are mostly video, and VLC/Kodi take audio under `video/*` too). The Silk fallback
  still runs when no app takes it. *(builder-check call)*
- PlaybackState state numbers: 3 playing, 2 paused, 6 buffering, 1/0 stopped/none -> idle,
  7 error. Position is in ms, and is extrapolated from `updated` with `speed` only if needed;
  report it as published, in whole seconds.

### Bounds

Same as the other drivers: 3 s per reply, 5 s per command, play 9 s (connect + auth + `am start`).
An unreachable TV fails at the connect bound.

### Code layout

- `cast/cast_adb.h/.cpp`: pure, natively tested - message encode/decode/frame extraction, the
  Android public-key blob, shell quoting, `am start` output classification, `dumpsys
  media_session` parsing.
- `cast/cast_firetv.h/.cpp`: session, key store and generation task, driver.
- Tests in `test/native/test_cast`; the public-key blob is checked against a fixture produced by
  the Mac's `adb` key format for a known key.

## Left to the builder

- Exact mbedTLS calls and config checks (`MBEDTLS_RSA_C`, `MBEDTLS_GENPRIME`, `MBEDTLS_PK_WRITE_C`
  are expected on; confirm in sdkconfig/esp_config).
- The flash path helper used to read/write `/.sys/adbkey`.
- Generation task stack size (measure the high-water mark).
- `.flash.text` against the 3,342,304-byte window on fujiloaf-rev0.

## Verification

- Native: everything in `cast_adb`.
- Hardware, living room Fire TV (.151, ADB already on): first connection prompts, after Allow
  every command; YouTube link; a flash file; a web mp3/mp4 stream with and without a player app
  (see what Silk does); status while playing in each app. Kitchen TV (.125) after the user turns
  ADB on. The user presses Allow; until they do, hardware checks are blocked.
