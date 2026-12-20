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
