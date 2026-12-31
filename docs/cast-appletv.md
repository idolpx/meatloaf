# Playing links on an Apple TV with cast://

Meatloaf drives two kinds of Apple TV. An **Apple TV 2nd or 3rd generation** takes a link over
AirPlay 1 with no setup. An **Apple TV HD or 4K (tvOS)** must be paired once, with a PIN the TV
shows; after that links play over AirPlay 2. There is nothing to install on either. A player shows
up in the `cast://` listing with the type `atv` and, in the console listing, its model.

## Which Apple TVs

- **Apple TV 2nd and 3rd generation** work as long as AirPlay does not require device
  verification (Settings → AirPlay → Security / Onscreen Code off). No pairing.
- **Apple TV HD and every Apple TV 4K** need pairing (below).
- **HomePods** are not supported and answer `airplay pairing not supported yet`.
- Other AirPlay receivers that cannot play links (a Roku or an LG TV, which also advertise AirPlay)
  answer `this airplay receiver cannot play links`. Use their own `cast://` entry instead.

## Pairing an Apple TV HD or 4K

On the Apple TV set **Settings → AirPlay and HomeKit → Allow Access** to **Anyone on the Same
Network**. With "Everyone" the TV accepts the pairing request but shows no PIN, and Meatloaf cannot
tell.

1. Play a link. The TV shows a 4-digit PIN and the status line says:

       pair with the pin shown on the tv

   From BASIC:

       10 OPEN 2,30,2,"cast://living room"
       20 PRINT#2,"play https://devstreaming-cdn.apple.com/videos/streaming/examples/img_bipbop_adv_example_fmp4/master.m3u8"
       30 INPUT#2,A$:PRINT A$

   Use the name the `cast://` listing shows for your TV.

2. Send the PIN within 60 seconds. The PIN stays valid when the channel is closed and reopened, so
   a program that opens one channel per command works:

       PRINT#2,"pair 1234"

   or in a link: `cast://living room#c=pair%201234`. The answer is `paired`; pairing takes under a
   second.

3. Play the link again. From now on there is no PIN: the pairing survives reboots, firmware updates
   and an SD card swap.

`pair` with no PIN on an already paired TV starts a new PIN and replaces the pairing only when the
new one succeeds. The TV lists the pairing as **Meatloaf**; one made with an earlier build shows as
**Unknown**.

| Message | What to do |
|---|---|
| `pair with the pin shown on the tv` | Read the PIN off the TV and send `pair <pin>`. |
| `wrong pin` | Check the digits; the next `play` shows a new PIN. |
| `pin expired, play again` | The PIN is held for 60 seconds. Play again for a new one. |
| `bad pin` | `pair` needs exactly four digits. |
| `pairing failed <n>` | The TV refused the pairing. Wait a minute, then play again for a new PIN. |

## Removing the pairing

Remove **Meatloaf** (or **Unknown**, for a pairing made with an earlier build) from the TV's
**Remote App and Devices** list in Settings. The next `play` notices that the TV has forgotten
Meatloaf, drops the stored pairing and shows a new PIN; pair again as above. Nothing needs to be
cleared on the Meatloaf side.

## A damaged pairing file

Meatloaf keeps its pairings on internal flash in the [secrets folder](secrets.md), as
`/.sys/secrets/airplay.json`. If that file is damaged or larger than 8 KB, Meatloaf treats every TV
as unpaired. The next pairing that succeeds moves the damaged file to
`/.sys/secrets/airplay.json.bak` and starts a new one. Only the latest damaged file is kept.
If the damaged file cannot be moved, `pair` answers `paired, but the pairing could not be saved`
and the file stays where it was.

Both files hold private keys, so the console, the C64 and the web server cannot read or copy them.
You can delete the damaged one from the console (`rm /.sys/secrets/airplay.json.bak`) to free the
space.

## What it plays

**Apple TV HD and 4K:**

- **HLS** (`.m3u8`) links play, starting about 1.5 seconds after the command.
- **MP4** links play on the Apple TV 4K 2nd generation (tvOS 27.3 tested): a 1080p link starts in
  2 to 4 seconds. Other models are reported to refuse MP4 (Apple TV HD and 4K 1st generation on
  tvOS 26) and are not tested here.
- If a link does not start within about 12 seconds, `play` answers
  `apple tv did not start this link`. For a link that is not `.m3u8` it adds
  `(mp4 links may need hls on this apple tv)`. A dead or refused link gives the same message.
- `pause`, `resume`, `stop` and the status line (state, position, length, link) work. When an item
  ends the status reports `idle`.
- `seek <n>`, `seek +n` / `seek -n`, `ff [n]` and `rew [n]` (default 30 seconds) work. The TV
  reports the new position about 2 seconds late, so a status read right after a seek can still show
  the old time for a moment. Volume, mute, `next` and `prev` are not supported.
- Pictures answer `not supported on this apple tv`.
- **YouTube links play** in the YouTube app on the TV (see the next section).

**Apple TV 2nd and 3rd generation** (the Apple TV 3 is from 2012, and what it plays is narrow):

- **Video:** MP4, M4V or MOV with **H.264** video and AAC audio, up to 1080p. HEVC (H.265), MKV and
  WebM are not supported.
- **Audio:** MP3 and AAC files and streams.
- **Pictures:** JPEG only. Other image types answer `airplay shows jpeg images only`.
- **Prefer `http://` links.** The Apple TV 3 cannot verify the certificates most HTTPS sites use
  today, so many `https://` links are refused.
- **YouTube links** are refused: `youtube not supported on airplay`.
- A link the Apple TV refuses (a codec it lacks, an HTTPS site it cannot verify) answers
  `cannot play this media` within a few seconds of `play`.
- `play <link>`, `pause`, `resume`, `stop`, `seek <n>`, `seek +n` / `seek -n`, `ff [n]` and
  `rew [n]` (default 30 seconds) work. A live stream cannot be seeked and answers
  `cannot seek this stream`. Volume and mute, `next` and `prev` are not supported.
- A picture shows as `playing` with no time; `pause` and `seek` answer `not supported for images`.
  Meatloaf streams the picture to the Apple TV as it reads it, so it is never stored on Meatloaf; a
  picture must arrive within about 15 seconds of being opened.

## YouTube on an Apple TV HD or 4K

`play <YouTube link>` (or `cast://<name>#<YouTube link>`) wakes the Apple TV if it is asleep, opens
the YouTube app and starts the video. Meatloaf talks to the TV a second way for this (the Companion
and remote-control links), using the same pairing as ordinary links: no second PIN.

- **The TV set may stay off.** Meatloaf wakes the Apple TV box, but the TV only follows if HDMI-CEC
  is on: turn on **Settings > Remotes and Devices > Control TVs and Receivers** on the Apple TV, and
  the CEC option of the TV itself (LG calls it SimpLink). Otherwise turn the TV on by hand.
- **Profile picker.** YouTube may ask who is watching before it plays, in particular after the box
  has slept. Meatloaf cannot choose for you: pick a profile with the Apple TV remote and the video
  starts by itself. Until then the status line reads like `buffering` with a note that the TV is
  waiting. If nobody picks within 5 minutes the status goes back to `idle`.
- **"Open in YouTube?"** The first time ever, tvOS asks this. Meatloaf never answers it: press
  Open on the remote.
- `pause`, `resume`, `seek`, `ff`, `rew` and the status line (title, time, length) work like for
  any other link. Playing another link replaces the video; so does another YouTube link.
- **`stop` pauses.** YouTube refuses the TV's stop command, so `stop` pauses the video, which stays
  frozen on the screen, and the status reads `idle`. Playing something else replaces it.
- During a YouTube seek the TV reports `paused` for a few seconds while the new spot loads.
- If the YouTube app is not installed the answer is `youtube app not installed` (not tried on a TV).

## Keeping the video playing

An Apple TV stops a video as soon as the connection that started it closes. Meatloaf keeps that
connection open for as long as the video plays, even after the C64 closes its `cast://` channel,
and lets go when the video ends or is stopped. On a tvOS Apple TV a video kept playing for more
than a minute after the channel was closed.

## If AirPlay stops answering

If a tvOS Apple TV stops appearing or answering, check that AirPlay is still on in its settings.
It was found switched off once during testing; the cause is not known.
