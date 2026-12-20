# cast:// Roku link playback through a Meatloaf player channel

## Intent

Meatloaf Player plays video, plays audio, or shows an image, depending on the link.

`play <link>` on a Roku does nothing today for any link that is not YouTube. Meatloaf sends it to
`/input/15985`, the old "Play on Roku" mechanism, and Roku OS 16 no longer honours that: channel
15985 is not installed and nothing else answers. YouTube links work (channel 837) and stay as they are.

The fix is a tiny Roku channel of Meatloaf's own, "Meatloaf Player", that plays a link handed to it at
launch. Meatloaf installs it on each Roku itself, through the Roku's developer installer, so after a
one-time Developer Mode setup on the TV, links just play. A running channel also receives ECP input
events, which gives Roku `seek`, `ff` and `rew` for the first time.

## Why this and not AirPlay

Roku's AirPlay does not fetch links: pairing worked on 2026-12-07 and then `POST /play` answered 404
(Roku Ultra, OS 16.0.4); without pairing every request answers 403 (measured 2026-12-09). AirPlay 2
remains a separate project, for tvOS Apple TVs.

## Measured (2026-12-09, Roku Ultra 4670X, OS 16.0.4, Developer Mode on, password `meatloaf`)

A throwaway channel (SceneGraph `Video` node playing the `u` launch parameter, `roInput` events
forwarded to the scene) was installed and driven from a Mac:

- `POST http://<ip>/plugin_install`, HTTP digest auth `rokudev` / password, multipart form
  `mysubmit=Install` + `archive=@<zip>` (1576-byte zip): 200 with `Install Success.` in the body.
  The Roku launches the channel (with no parameters) right after installing it.
- `POST :8060/launch/dev?u=<percent-encoded link>&t=v`: 200; a bitchute mp4 plays after ~6 s.
- `GET :8060/query/media-player`: `<plugin id="dev" name="Meatloaf Player">`, state `startup` then
  `play`/`pause`, `<position>` and `<duration>` in ms. The existing parser reads it.
- `POST :8060/input?seek=600`: position 603 s. `input?cmd=pause` / `cmd=resume`: state follows.
- `launch/dev` again with another link while one plays: switches to the new movie.
- `GET :8060/query/apps`: `<app id="dev" type="appl" version="1.0.1">Meatloaf Player</app>`
  (version = manifest major.minor.build).
- `GET :8060/query/device-info`: `<developer-enabled>false|true</developer-enabled>` and a serial number.
- Same day, channel build 1.0.2 with an `Audio` and a `Poster` node beside the `Video` node:
  - Audio (`t=a`, Radio Paradise mp3 stream, no extension in its link) plays; `/query/media-player`
    reports it exactly like video (`state="play"`, plugin `dev`, position; duration 0 for a live stream).
  - An image (`t=i`, a jpg, sent as an input event while the channel ran) shows full screen,
    letterboxed. `/query/media-player` then answers only `state="close"` with plugin `dev`, while
    `GET :8060/query/active-app` answers `<app id="dev" ...>Meatloaf Player</app>`.
- Not measured: the ECP secret-key sequence (Home ×3, Up ×2, Right, Left, Right, Left, Right) sent over
  ECP does NOT open the Developer Mode screen (tried twice, with and without pauses). The user turns
  Developer Mode on with the real remote.

## Goals

- A non-YouTube `play` on a Roku plays the link, with no Meatloaf-side setup beyond Developer Mode.
- The first `play` on a Roku with Developer Mode off answers, on the status line:
  `roku: turn on developer mode, password meatloaf`.
- The first `play` with Developer Mode on installs Meatloaf Player with password `meatloaf` and then
  plays the link, in the same command.
- A Roku whose Developer Mode password is not `meatloaf` answers
  `roku developer password rejected: install <password>`. The new cast command `install <password>`
  installs with that password and, only when the Roku accepts it, saves it for that Roku in
  `config.json` (keyed by the Roku's serial number). Later installs use the saved password.
- Meatloaf Player missing (another channel was sideloaded over it) or an older version than the one
  Meatloaf carries: the next `play` reinstalls it, then plays.
- While Meatloaf Player is the playing channel: `pause`/`resume` go to it as input events, `seek <n>`,
  `seek +/-n`, `ff [n]`, `rew [n]` work (relative ones from the current position in
  `/query/media-player`). When another channel is playing, those behave as today (pause/resume as
  keys, seeking `not supported`).
- A help page in the repo with the Developer Mode steps: on the Roku remote press Home ×3, Up ×2,
  Right, Left, Right, Left, Right; choose "Enable installer and restart"; agree to the licence; set
  the password `meatloaf`; choose "Set password and reboot".

## Images on the other players (added at approval, 2026-12-09)

The user asked that the other players show images too. None of this was tried on hardware yet:

- **Chromecast:** `LOAD` with the image content type (`image/jpeg` etc.) to the default media
  receiver, which shows images. Its media status for an image is unknown; if it does not report
  `PLAYING`, use the Roku rule: when the driver last sent an image and the receiver still runs the
  default media receiver, report `playing` with no time. Pause/resume/seek on an image answer
  `not supported for images`.
- **Fire TV:** the typed `VIEW` intent already carries the content type, so an image goes to whatever
  app takes `image/*`, falling back to Silk as today. Status as for Silk (`playing`, source `browser`
  or the image).
- **AirPlay (Apple TV, AirPlay 1):** a link cannot be played as an image; AirPlay takes the picture's
  bytes (`PUT /photo`, JPEG). Meatloaf downloads the image (bounded size and time, PSRAM) and uploads
  it; a non-JPEG answers `airplay shows jpeg images only`. Builder's call on the size cap. Status while
  a photo shows follows the Roku rule.
- **Sonos:** cannot show images: `sonos cannot show images`.
- **Tizen:** stays a stub.

## Non-goals

- Automating Developer Mode (ECP cannot open that screen).
- Any channel UI beyond the video itself (no menus, artwork, splash).
- Changing YouTube playback (channel 837) or the Roku volume/stop behaviour.
- `next`/`prev` on Roku (still `not supported`).
- AirPlay 2.

## Anti-goals

- Never send the Developer Mode key sequence: on a Roku already in Developer Mode the same screen
  offers "Disable installer", and blind presses could turn it off.
- Never install over a working, current Meatloaf Player on every `play` (each install relaunches the
  channel and takes seconds).
- Never save a password the Roku rejected.

## Constraints

- All Roku HTTP runs on the IEC task, so every request has an absolute deadline, as today
  (`ROKU_HTTP_TIMEOUT_MS` 3 s per request). A `play` that installs is bounded as a whole; the install
  upload and the Roku's own install time were not timed (it was seconds) - measure it and set the
  bound from that.
- The channel zip (~1.6 KB) is compiled into the firmware as read-only data, together with its version
  constant. Read-only data goes to the DROM segment, not to the nearly full `iram0_2_seg` flash-text
  window, so it costs no flash text; and firmware and channel can never be out of step (the separately
  uploaded flash file system is not involved).
- Every new source file starts with the GPL v3 header (BrightScript uses `'` comments).
- `lib/meatloaf` must keep building natively (`test_cast`); pure helpers go in `cast_roku_xml.*` or a
  new pure file with native tests, ESP-only HTTP stays in `cast_roku.cpp`.
- ESP-IDF is `-fno-exceptions`; no `std::stoi` on network input.

## Approaches

1. **Meatloaf installs the channel itself (chosen).** Ships in flash, uploaded to the developer
   installer on demand with a default password, reinstalled when missing or outdated. Costs a stored
   password and a digest-auth multipart upload in the driver.
2. **The user installs it once from a computer.** Least code, but a Roku that loses the channel (only
   one developer channel fits) stays broken until redone by hand.
3. **A Roku store beta channel.** Ruled out: beta channels expire after 120 days and need a Roku
   developer account.

The user also asked for the whole setup to be automated, including Developer Mode with password
`meatloaf`; that was tried over ECP and the key sequence does not open the screen, so Developer Mode
stays a manual step and only the password default (`meatloaf`) carried over.

## Decided

- `play` flow for a non-YouTube link on a Roku:
  1. `query/device-info`: Developer Mode off -> fail with the Developer Mode message.
  2. `query/apps`: `dev` present with Meatloaf Player's name and the carried version -> go to 4.
  3. Install with the saved password for this serial, else `meatloaf`. 401 -> the password-rejected
     message. Install failure -> `roku player install failed`.
  4. `launch/dev?u=<link>&t=a|v`; remember plugin `dev` as ours, as `last_plugin_` does now.
- `install <password>`: Roku only (other drivers answer `not supported`); installs even when the channel
  is current; answers ok or the same errors as above. The password is case-sensitive and kept as typed.
- Channel behaviour: one Scene holding a full-screen `Video` node, an `Audio` node and a full-screen
  `Poster` node (`scaleToFit`); a new link stops whatever is showing first. Launch parameters and input
  events both carry `u` (link), `t` (`v` video / `a` audio / `i` image), `seek` (seconds), `cmd`
  (`pause`/`resume`/`stop`). Stream format from the link (`.m3u8` hls, `.mp4` mp4), otherwise left to
  the player.
- Choosing video, audio or image: Meatloaf's extension table (`castContentType()`) gains images
  (`jpg`/`jpeg` image/jpeg, `png`, `gif`, `bmp`, `webp`), and the Roku driver sends `t=i` for an
  `image/*` type, `t=a` for audio, `t=v` for a known video extension. A link with no extension in the
  table is sent WITHOUT `t`; the channel then asks the server (HEAD, falling back to a ranged GET) for
  its Content-Type and picks `image/*` -> image, `audio/*` (and `application/ogg`) -> audio, anything
  else -> video. Today such links are labelled `video/mp4` by default, so `castContentType()` must also
  say whether the extension was known (exact shape left to the builder). Image content types also
  reach the other drivers (a Chromecast's default receiver shows images); their behaviour is otherwise
  unchanged.
- Status of an image: `/query/media-player` says `close`; when the driver last sent an image and
  `/query/active-app` is `dev`, the status is `playing` with no position or duration and the link as
  source. After a reopen (the driver has not sent one) an image reads `idle`. `pause`, `resume` and
  seeking while an image shows answer `not supported for images`; `stop` works as today.
- Password storage: `config.json` under `cast.roku.<serial>.dev_password`, written only after a
  successful install with a non-default password. A successful `install meatloaf` removes the entry.
  A saved password that is later rejected is reported (`roku developer password rejected: install
  <password>`) and left in place; nothing retries with the default.
- Version check: reinstall when the Roku's `dev` app version DIFFERS from the compiled-in one (not only
  when lower), so a channel someone sideloaded by hand is replaced too.
- "Ours is playing" is decided from `/query/media-player` alone: `plugin id="dev"` whose name is
  `Meatloaf Player`, whoever launched it. So after the C64 closes and reopens the channel, pause,
  resume and seek still go to the channel. The status line's source is still only filled from what this
  driver played (empty after a reopen), as today.
- The device-info + apps check runs on the first non-YouTube `play` of a driver (one open `cast://`
  stream) and its result is kept for that driver; any `play` failure clears it so the next `play`
  checks again. A `play` that finds everything current therefore costs one launch request, as today.
- `install <password>` is a new verb in `castParseCommand()` with a new `CastDriver` virtual (default
  `not supported`); the password is the rest of the line, kept as typed (verbs are case-folded, the
  argument is not). It also works as `#c=install%20<password>` since that command is percent-decoded.
- The `/input/15985` path is removed.

## Left to the builder

- Where the channel source lives in the repo, how its zip is produced and embedded (a committed zip
  plus generated byte array, or a build step), and the help page's location.
- What the channel shows while a link loads or when it fails (an error stays visible on
  `/query/media-player` as `error="true"`; map it to a status error if the parser can).
- The `play` bound when an install is needed, from a measurement.
