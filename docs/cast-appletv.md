# Playing links on an Apple TV with cast://

Meatloaf drives an Apple TV over **AirPlay 1**: it hands the Apple TV a link and the Apple TV
fetches and plays it. There is nothing to install. A player shows up in the `cast://` listing with
the type `atv` and, in the console listing, its model.

## Which Apple TVs

- **Apple TV 2nd and 3rd generation** work, as long as AirPlay does not require device
  verification (Settings → AirPlay → Security / Onscreen Code off).
- **Apple TV HD and 4K (tvOS) and HomePods** require pairing, which Meatloaf does not do yet; they
  answer `airplay pairing not supported yet`.
- Other AirPlay receivers that cannot play links (a Roku or an LG TV, which also advertise AirPlay)
  answer `this airplay receiver cannot play links`. Use their own `cast://` entry instead.

## What it plays

The Apple TV 3 is from 2012, and what it can play is narrow:

- **Video:** MP4, M4V or MOV with **H.264** video and AAC audio, up to 1080p. HEVC (H.265), MKV and
  WebM are not supported.
- **Audio:** MP3 and AAC files and streams.
- **Pictures:** JPEG only. Other image types answer `airplay shows jpeg images only`.
- **Prefer `http://` links.** The Apple TV 3 cannot verify the certificates most HTTPS sites use
  today, so many `https://` links are refused.
- **YouTube links** are refused: `youtube not supported on airplay`.

A link the Apple TV refuses (a codec it lacks, an HTTPS site it cannot verify) answers:

    cannot play this media

within a few seconds of `play`.

## What works

- `play <link>`, `pause`, `resume`, `stop`.
- `seek <n>`, `seek +n` / `seek -n`, `ff [n]` and `rew [n]` (default 30 seconds). A live stream
  cannot be seeked and answers `cannot seek this stream`.
- The status line carries the state, position, length and the link.

Not supported: volume and mute, `next` and `prev`.

A picture shows as `playing` with no time; `pause` and `seek` answer `not supported for images`.
Meatloaf streams the picture to the Apple TV as it reads it, so it is never stored on Meatloaf; a
picture must arrive within about 15 seconds of being opened.

## Keeping the video playing

An Apple TV stops a video as soon as the connection that started it closes. Meatloaf keeps that
connection open for as long as the video plays, even after the C64 closes its `cast://` channel,
and lets go when the video ends or is stopped.
