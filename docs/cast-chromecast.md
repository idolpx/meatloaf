# Playing links on a Chromecast with cast://

Chromecast, Google TV (including the onn. 4K box and TVs with Google TV built in) and Google
Home / Nest speakers all speak the same Cast protocol. Meatloaf talks to them directly over the
network: there is nothing to install and nothing to switch on. A player shows up in the `cast://`
listing with the type `cca`.

## Apps

- **YouTube links** (`youtube.com/watch?v=…`, `youtu.be/…`, `youtube.com/shorts/…`) play in the
  receiver's own YouTube app. The first play after the YouTube app was closed takes several seconds
  to start (up to about 20), and the first status may read `idle` until it does.
- **Every other link** (a video, an audio file or stream, a picture) plays in Google's default
  media receiver, which fetches the link itself. A Google Home or Nest speaker plays the sound of
  a video link.

## What works

- `play <link>`, `pause`, `resume`, `stop`.
- `seek <n>`, `seek +n` / `seek -n`, `ff [n]` and `rew [n]` (default 30 seconds).
- `next` and `prev` move through the receiver's queue; with a single item they do nothing.
- `vol <0-100>`, `vol +n` / `vol -n`, `mute`, `unmute`. These set the device volume, so they work
  even when nothing is playing.
- The status line carries the state, position, length and the link.

A picture shows as `playing` with no time (the receiver reports it as paused at 0:00), and
`pause`/`seek` answer `not supported for images`; `stop` closes it.

## Errors

The receiver reports a link it could not play, and Meatloaf passes that on as the status:

| Status | Meaning |
|---|---|
| `cannot decode this media` | the receiver fetched the file but has no decoder for it |
| `media network error` | the receiver could not fetch the link |
| `media format not supported` | the receiver does not handle this kind of file |
| `load failed` | the receiver refused the load without saying why |
| `launch failed` | the media app (or YouTube app) did not start |
| `no response` | the player did not answer (off, asleep, or not on this network) |

A file the receiver cannot decode is reported a moment after the load started, so `play` waits
about a second and a half past the start before it answers.

## Notes

- Meatloaf keeps one connection open to each player while a `cast://` channel is open to it.
- The link must be reachable from the Chromecast, not just from Meatloaf: a link on Meatloaf's own
  SD card or flash is served by Meatloaf's web server, so give it as an absolute path
  (`play /sd/music/song.mp3`).
