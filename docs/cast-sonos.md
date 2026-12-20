# Playing links on a Sonos speaker with cast://

Meatloaf controls a Sonos speaker over UPnP on the local network (port 1400): it hands the speaker
a link and the speaker fetches and plays it. There is nothing to install and nothing to switch on.
A speaker shows up in the `cast://` listing under its room name, with the type `son`.

Sonos support has not yet been tested on a real speaker; it is built from Sonos's documented
requests.

## What it plays

**Audio only:** music files and internet radio streams. Anything else is refused:

| Link | Answer |
|---|---|
| a YouTube link | `youtube not supported on sonos` |
| a picture | `sonos cannot show images` |

## What works

- `play <link>`, `pause`, `resume`, `stop`.
- `seek <n>`, `seek +n` / `seek -n`, `ff [n]` and `rew [n]` (default 30 seconds) on a file. A radio
  stream cannot be seeked.
- `next` and `prev` move through the speaker's queue.
- `vol <0-100>`, `vol +n` / `vol -n`, `mute`, `unmute`. These act on the speaker itself, even when it
  is part of a group.
- The status line carries the state, position, length and the link.

## Alerts: `clip <link> [volume]`

`clip` plays a short sound **over** whatever the speaker is playing, without stopping it: the music
dips, the clip plays, the music comes back. It is meant for alerts and notifications.

```
clip http://192.168.1.10/ding.mp3
clip http://192.168.1.10/ding.mp3 40
```

The number at the end, 0-100, is the clip's volume; leave it out for the speaker's own level. A
number over 100 answers `bad volume`.

It uses the speaker's local WebSocket API (port 1443) rather than UPnP, and only Sonos S2 speakers
that report the `AUDIO_CLIP` capability can play clips. Like `play`, it refuses YouTube links and
pictures. On every other player `clip` answers `not supported`.

`clip` has **not been tested on a real speaker**. It is built from Sonos's documented messages.

| Status | Meaning |
|---|---|
| `this sonos cannot play clips` | the speaker does not have the `AUDIO_CLIP` capability (an S1 speaker, for example) |
| `speaker not found` | the speaker is not in its own household's player list |
| `bad response` | the speaker answered with something unexpected |
| `no response` | the speaker did not answer within 6 seconds |
| anything else | the speaker's own reason for refusing the clip, lowercased |

## Groups

When speakers are grouped, only the group's **coordinator** (the speaker the group was started
from) takes play and transport commands; the others refuse them. Send commands to the
coordinator. Volume works on any speaker.

## Errors

| Status | Meaning |
|---|---|
| `media not found` | the speaker could not fetch the link |
| `unsupported media type` | the speaker does not play this kind of file |
| `not available now` | the command makes no sense right now (for example `pause` with nothing loaded) |
| `illegal seek target` | the position is past the end, or the stream cannot be seeked |
| `sonos error <n>` | another error code from the speaker |
| `no response` | the speaker did not answer |
