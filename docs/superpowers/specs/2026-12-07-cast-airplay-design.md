# cast:// AirPlay driver, stage 1 (AirPlay 1, no pairing)

## Intent

Let a C64 send a link (video or audio) through `cast://` to an AirPlay receiver that fetches and
decodes the link itself, and control it with the existing cast commands. The first target is an
Apple TV 2nd or 3rd generation, which the user has. A newer Apple TV or a HomePod will follow and
needs stage 2 (pairing), which is out of scope here.

## Why

Roku's built-in AirPlay was tested on 2026-12-07 and does not play links: pairing worked, then
`POST /play` answered 404 (Roku Ultra, OS 16.0.4). Only Apple's own receivers (and some receiver apps)
fetch a link themselves. The old Apple TVs speak the original AirPlay link protocol with no pairing,
so they are the cheapest receiver to support and can be tested right away.

## Goals

- `play <link>`, `pause`, `resume`, `stop`, `seek <n>` / `seek +-<n>`, `ff [n]`, `rew [n]` and the
  status line on an AirPlay 1 receiver, through the existing `CastDriver` interface, also from the
  `cast://...#...` open forms.
- Clear errors for receivers this stage cannot drive:
  - a receiver that wants pairing (HTTP 401/403, or 470 "Connection Authorization Required"):
    `airplay pairing not supported yet`
  - a receiver that cannot play links (404/501 on `/play`, e.g. an LG or Samsung TV):
    `this airplay receiver cannot play links`
  - a YouTube page link: `youtube not supported on airplay`
- Pure parts (request bodies, response parsing, status and error mapping) tested natively in
  `test_cast`.

## Non-goals

- Pairing, encryption, HomePod, tvOS Apple TVs (stage 2).
- Streaming media from Meatloaf to a receiver (AirPlay audio/video streaming, mirroring).
- Volume (AirPlay 1 video has no volume request), `next`/`prev`: answer `not supported`.
- Photos (`/photo`), slideshows, the `/reverse` event connection.

## Anti-goals

- A command must never hang the IEC bus: every request is bounded, like the other drivers
  (3 s per reply, 5 s per command, `play` 9 s).
- Stopping the video because the C64 closed its channel: `OPEN ...#link` followed by `CLOSE` must
  leave the video playing (see Connection lifetime).

## Protocol (AirPlay 1, HTTP on the port from mDNS, usually 7000)

Every request carries `User-Agent: MediaControl/1.0` and `X-Apple-Session-ID: <uuid>`, one UUID per
session.

| Command | Request |
|---|---|
| play | `POST /play`, `Content-Type: text/parameters`, body `Content-Location: <link>\nStart-Position: 0\n` |
| pause | `POST /rate?value=0.000000` |
| resume | `POST /rate?value=1.000000` |
| stop | `POST /stop` |
| seek to n | `POST /scrub?position=<n>.000000` |
| seek +-n, ff, rew | `GET /scrub` (body `duration: <s>\nposition: <s>`), then `POST /scrub` with the target clamped to 0..duration |
| status | `GET /playback-info`, an XML plist with `duration`, `position`, `rate`, `readyToPlay`, `playbackBufferEmpty` |

Status mapping (from `/playback-info`): no `duration` key, or an empty dict = idle; `rate` > 0 =
playing; `rate` = 0 and `readyToPlay` true = paused; `readyToPlay` false or `playbackBufferEmpty`
true while a duration is known = buffering. Position and duration are whole seconds; a live stream
whose duration is reported as 0 or not finite gets an empty duration. The source field shows the
link last played on this session.

## Connection lifetime (the one design decision that needs hardware)

AirPlay 1 receivers are documented (pyatv, unofficial spec) to stop playback when the TCP
connection that sent `/play` closes. So the requests go over one persistent TCP connection owned by
an `AirPlayMSession` (scheme `airplay`, key `airplay://<ip>:<port>`, obtained through
`SessionBroker`, the pattern `ChromecastMSession` and `FireTvMSession` use), not a fresh HTTP client
per request as Roku and Sonos do.

The session, not the channel, decides how long the connection lives: it holds itself
(`MSession::hold()`) from a successful `/play` until a status (its own keep-alive poll of
`/playback-info`, or a command's) reports idle or a `stop` is sent, then releases the hold and is
disposed as usual. So closing the C64 channel leaves the video playing, and the connection goes away
once the video ends. If hardware shows the receiver does NOT stop on close, the hold is harmless and
stays.

The keep-alive runs on the broker task while commands run on the IEC task, so every use of the socket
is under one recursive mutex held for a whole command, and `keep_alive()` takes it with a zero wait
(busy = alive), exactly the Chromecast rule in AGENTS.md.

A connection the receiver closed (HTTP keep-alive timeout) is reopened once within the same command,
as the Fire TV driver does. Reopening during playback would stop the video on a receiver that ties
playback to the connection; the keep-alive poll is what prevents that from happening while playing.

## Model

Discovery keeps the `model` TXT value of each `_airplay` answer (`AppleTV2,1`, `AppleTV3,2`,
`AudioAccessory5,1` ...) in a new `CastDevice::model` field (empty for other types). The driver logs
`airplay <ip>: <name> model <model>` when its session connects, and the console `ls cast://` shows it
after the name. The C64 listing is unchanged (its type column has room for 4 characters only).

## Files

- `cast_airplay.h/.cpp`: `AirPlayMSession` (socket, HTTP/1.1 framing, keep-alive, hold) and
  `AirPlayDriver`. Replaces the stub in `cast_appletv.cpp`; `makeAppleTvDriver()` returns it.
- `cast_airplay_proto.h/.cpp`: pure request bodies, `/scrub` and `/playback-info` parsing, status and
  error mapping. Compiled into `test_cast`.
- Same `DISABLE_CAST` / `MIN_CONFIG` gate as the other cast files.

## Approaches considered

1. **Two stages, AirPlay 1 first (chosen by the user):** testable now on the Apple TV 2/3; stage 2
   adds pairing and encryption on top of the same driver when a newer receiver arrives.
2. **Everything at once:** pairing from the start; untestable until new hardware arrives and holds up
   a driver that could already be used.

## Left to the builder

- HTTP/1.1 framing details (header parsing, `Content-Length`, chunked if a receiver uses it).
- Where the plist parser lives (a small key/value scan is enough; no general plist library).
- Exact keep-alive interval (a few seconds; must be shorter than the receiver's idle timeout).

## Verification

- Native: `test_cast` cases for each request, `/scrub` and `/playback-info` parsing (captured
  samples once the hardware is on the network), status and error mapping.
- Hardware (Apple TV 2nd/3rd gen, from a C64 and the console): play the 720p and 1080p mp4 (1080p
  fails on a 2nd gen and must come back as an error, not hang), a radio stream, pause, resume,
  seek, ff, rew, stop, status while playing; `OPEN ...#link` then `CLOSE` leaves it playing; a
  YouTube link answers the YouTube error; the Roku answers `this airplay receiver cannot play links`
  only if routed to this driver (it is a Roku in the listing, so it normally is not).
