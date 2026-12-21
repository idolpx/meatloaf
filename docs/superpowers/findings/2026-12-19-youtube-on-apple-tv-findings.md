# YouTube links on a tvOS Apple TV: feasibility

Date: 2026-12-19. Driven from a Mac with pyatv 0.18 against an Apple TV 4K 2nd gen
(`AppleTV11,1`, tvOS 27.3). Nothing here is in the firmware yet.

Decision (user): open YouTube links in the TV's own YouTube app, as follow-up work after
`feature/cast-airplay2` is merged.

## Opening a link

The Companion service (`_companion-link._tcp`, port 49153 here, found over mDNS) takes
`_launchApp` with `_urlS`.

| Link | Answer |
|---|---|
| `https://www.youtube.com/watch?v=<id>` | `Open URL failed` |
| `youtube://www.youtube.com/watch?v=<id>` | accepted, plays |
| `youtube://watch/<id>` | accepted; not confirmed on screen on its own |

The app is `com.google.ios.youtube`; `_FetchLaunchableApplicationsEvent` lists installed apps.

What the user saw:

| YouTube on the TV | Shown before the video plays |
|---|---|
| First link ever | tvOS prompt "Open in YouTube?", then YouTube's profile picker |
| Closed | the profile picker only |
| Already playing | nothing, it switches at once |

**Correction (2026-12-20, built firmware):** the picker does not always show for a closed app. It
was seen after the box had slept; with the app swiped closed and the box awake, and from a C64 with
the app open, the video started at once. The picker depends on more than whether the app is open.

After a profile is picked the linked video starts by itself. "Accepted" therefore does not mean
playing: the driver must wait for now-playing status and say what the TV is waiting for.

## Pairing

The credentials of an AirPlay pairing (HAP pair-setup on port 7000) were accepted by Companion
pair-verify: it connected and listed the apps. So a second PIN is probably not needed. Opening a
link with those credentials was not tried, nor was Meatloaf's own pairing. A separate Companion
pairing, with its own PIN, also works.

## Status and controls

- Over AirPlay (MRP on the remote-control data channel): app id, state, position, duration and
  title of the YouTube video. Pause, play and an absolute seek (60 -> 300 s) worked, each confirmed
  in the status.
- Over Companion: pause, play and skip forward were accepted. It reports no position.

MRP seek may also lift the `seek not supported on this apple tv` limit for ordinary links. Not
tried on a queue-route video.

## Open questions for the design

- MRP needs protobuf messages and a data channel; Companion needs OPACK and its own framing.
  Which is the smaller way to get status on the board?
- Does the "Open in YouTube?" prompt return, for example after a reboot of the TV?
- Meatloaf must not answer that prompt automatically without the user agreeing to it.

## Second session, same day (tvOS 27.4, nobody at the TV)

- **A sleeping TV refuses the link.** `_launchApp` answered `Open URL failed` in every try, with
  either pairing. After a Companion wake (`_hidC` 13) the same link was accepted 3 s later.
- **The AirPlay pairing is enough.** Companion wake, launch and sleep all worked with the
  credentials of an AirPlay pairing. Meatloaf's own pairing is still untried.
- **Waiting for a profile reads as `Idle`.** For the 30 s after an accepted launch MRP reported
  `Idle`, no title and no position, with the YouTube app in front. It cannot tell the profile
  picker from the "Open in YouTube?" prompt or from an app still loading. (The screen was not seen;
  that it showed the picker is inferred from the earlier session.)
- **MRP can seek ordinary links.** With Meatloaf playing Apple's bip-bop HLS stream, a second,
  remote-control-only AirPlay session from the Mac read position 12 of 600 s, then seeked to 300
  and back to 60, paused and resumed, each confirmed in the next status. Both sessions ran at once
  and Meatloaf's playback was not disturbed. The app was `com.apple.TVAirPlay`.
- Meatloaf's own status for ordinary links already has the time (`PLAYING,5,600`). One early read
  without it led to a wrong claim in the first draft of the design.
- MRP `Stop` (command 4) only pauses an ordinary video. Untried on the YouTube app.
- A pushed position is `elapsedTime` plus `elapsedTimeTimestamp`, seconds since 2001 on the TV's
  clock. On connecting to a playing TV the position is old (0.04 s, 10.5 s earlier), so the TV's
  present time is needed: `lastPlayingTimestamp` in the same burst is that time while something
  plays.
- A seek is answered at once; the new position follows 1.3 s later. Pause and play take about 0.7 s.
- Captured messages: `test/native/test_cast_appletv/fixtures/mrp_*.bin`.
