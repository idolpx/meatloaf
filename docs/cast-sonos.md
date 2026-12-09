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
