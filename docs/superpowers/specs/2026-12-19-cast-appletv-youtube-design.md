# YouTube, seek and real status on tvOS Apple TVs

Date: 2026-12-19. Status: waiting for the user's approval.
Measurements: [findings](../findings/2026-12-19-youtube-on-apple-tv-findings.md).

## Why

`play <YouTube link>` works on a Roku, a Chromecast and a Fire TV, and is refused on an Apple TV HD
or 4K. Those Apple TVs also refuse every seek, and their status shows no time. The same TV service
fixes all three.

## What the user gets

    play https://www.youtube.com/watch?v=aqz-KE-bpKQ

The TV wakes if it is asleep and opens the video in its own YouTube app. Status while that happens:

| On the TV | Status line |
|---|---|
| Nothing playing yet | `buffering,,,"pick a profile on the tv"` |
| The video plays | `playing,62,634,"Big Buck Bunny"` |
| Paused, from either remote | `paused,62,634,"Big Buck Bunny"` |
| Nobody picked a profile for 5 minutes | `idle,,,""` |

- `play` answers OK once the TV accepts the link. It does not wait for the profile.
- `pause`, `resume`, `stop`, `seek`, `ff` and `rew` work on YouTube videos.
- `seek`, `ff`, `rew` and the time in the status also start working for ordinary links on these
  models. The message `seek not supported on this apple tv` goes away.
- The existing pairing is reused. No second PIN.

| Message | When |
|---|---|
| `youtube app not installed` | The TV has no YouTube app |
| `apple tv did not open this link` | It refused the link though awake and with the app installed |
| `nothing is playing` | `seek`, `ff` or `rew` with nothing playing |
| `cannot seek this stream` | A live stream |

An unpaired TV starts a PIN, as for any other link.

## Not included

- Answering the TV's "Open in YouTube?" prompt or picking a profile. The user does both with the
  TV's remote. The prompt appeared once, on the first link ever. While it is up the status says
  `pick a profile on the tv`, because the TV reports the two the same way.
- Volume, `next` and `prev`: still refused.
- Other apps' links (Netflix and so on).
- Apple TV 2 and 3, which have neither service.
- A name that tells two Meatloaf boards apart on the TV.

## Approaches

1. **Open the link and don't look.** Smallest, but status would always be a guess and there would be
   no seek.
2. **Open the link and read the TV's playback status (chosen by the user).** Real state, time and
   title, and seek for ordinary links as well. Costs two small protocols instead of one.
3. **Play YouTube inside Meatloaf's own AirPlay session.** Needs the video's stream address, which
   YouTube changes and protects. Rejected.

## How it works

Two services on the TV, each with its own encrypted connection, both using the AirPlay pairing in
`/.sys/airplay.json`:

- **Companion** (port from mDNS `_companion-link._tcp`) wakes the TV and opens the link. The
  connection is made for one `play` and closed again.
- **MRP**, over a second AirPlay connection set up for remote control only, reports state, time and
  title, and takes pause, play, stop and seek. It stays open while the channel is open.

### `play` with a YouTube link

1. Stop Meatloaf's own video, if it has one running on this TV.
2. Find the Companion port: an mDNS lookup when the first YouTube link is played, matched by IP
   address and remembered. `ls cast://` does not get slower.
3. Connect, pair-verify, `_systemInfo`, `_sessionStart`.
4. Open MRP, so no status is missed.
5. Send the wake command, then `_launchApp` with `youtube://www.youtube.com/watch?v=<id>`. On
   `Open URL failed` try again each second, for up to 6 s, because a TV that is waking refuses.
6. Still refused: ask for the app list, to choose between the two messages above.

The whole command is bounded to 15 s.

### Status

The driver remembers which kind of link it played last.

- **YouTube:** from MRP. Until the YouTube app (`com.google.ios.youtube`) reports playing or paused
  with a title or a duration, the status is `buffering` as above. If a video was already playing in
  the app, its title must change or its time restart first, for up to 5 s, so the old video is not
  reported as the new one.
- **Ordinary link:** state as today, from the play session. Time and duration come from MRP, and
  only while its current app is `com.apple.TVAirPlay`. The source stays the link.
- MRP sends the time only when something changes, so a playing video's time is the last one
  reported plus the time since. That needs no clock shared with the TV: it counts from when the
  message arrived.

### Seek

`seek <n>` is absolute. `seek +n`, `seek -n`, `ff` and `rew` are added to the current time, and the
result is kept between 0 and the duration. The answer to the seek decides OK or an error.

### Closing the channel

Closing the channel closes MRP. A YouTube video keeps playing, since the TV plays it by itself; an
ordinary link keeps playing as today. Opening the channel again reads the real status.

### If MRP cannot be opened

Ordinary links play exactly as today, without time, and seek answers the reason. A YouTube link
still opens, and the status is `buffering,,,"no status from the tv"`.

## Parts

| Unit | Job | Tested |
|---|---|---|
| `cast_opack` | Encode and decode the Companion message format | natively, pyatv vectors |
| `cast_companion_proto` | Frames, the messages above, reply matching | natively |
| `cast_mrp_proto` | Data-channel frames; write the few protobuf messages needed, read the few fields needed, skip the rest; the now-playing model | natively, messages captured from the TV |
| `cast_airplay2_remote` | The Companion and MRP connections | hardware |
| `cast_airplay2` | `AppleTvOsDriver` picks the route | hardware |

Existing pieces are reused: `HapPairVerify`, `HapCipher`, the binary plist code, the pairing store
and the RTSP request builder. No protobuf library: the messages are small and only these are sent:
device information, connection state, update settings, and play, pause, stop and seek commands. The
hand-written reader must bound every length and nesting level, since the data comes from the
network.

## Limits that bind the build

- **Memory.** Artwork is switched off in the update settings. Receive buffers live in PSRAM, capped
  at 64 KB; a larger frame closes the connection. Measured on lolin-d32-pro with a video and MRP
  open, at least 20 KB of internal RAM must stay free. It was 32-33 KB with one session.
- **Tasks.** No pairing or pair-verify on the broker task. The broker's keep-alive may drain MRP,
  answer its messages and send the 2 s `/feedback`.
- **Locking.** One recursive mutex per session, absolute deadlines, as `AirPlay2MSession` does.
- **Build.** `DISABLE_AIRPLAY2` drops all of it. No other gate.
- Titles go through the same cleaning as today, so one status stays one `INPUT#` line of 88 bytes.

## Risks

- **Meatloaf's own pairing has not been tried on Companion**, only the Mac's. This is the first
  thing to build and test. If it fails, a second PIN is needed and the design comes back for a
  decision.
- MRP `Stop` on the YouTube app is untried. If it does nothing, `stop` sends pause instead.
- tvOS updates can change either service. Both are undocumented.
- The Apple TV HD and first 4K cannot be tested here.

## Checks on the real TV

Someone must be at the TV for the first three: a link with the TV asleep; with YouTube closed
(picker); with a video already playing. Then, without anyone there: pause, resume, seek, `ff`,
`rew` and `stop` on YouTube and on an ordinary link; a live stream; closing and reopening the
channel; the TV unplugged; memory; and `cast://#<youtube link>` from a C64.
