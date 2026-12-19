# Planned features and improvements

Work agreed on or suggested, but not done yet. Read this at the start of a session about new work.
Add an entry when something is put off. When it is done, remove the entry and document the result
where it belongs (a guide in `docs/`, or `AGENTS.md`).

## Features

Order agreed 2026-12-19: use less RAM when finding players (see Improvements), then YouTube on Apple TV,
then speaker groups.

| Feature | Status |
|---|---|
| [Console password](#console-password) | Proposed 2026-12-19, not designed |
| [YouTube on Apple TV](#youtube-on-apple-tv) | Agreed 2026-12-19, feasibility proven, not designed |
| [Casting to speaker groups](#casting-to-speaker-groups) | Requested 2026-12-19, [design](superpowers/specs/2026-12-19-cast-speaker-groups-design.md) approved, next step is a plan. Includes `clip` on groups and `cast://all` |
| HomePod support | Put off 2026-12 until tvOS Apple TVs worked. HomePods answer `airplay pairing not supported yet`. They take audio only, so the Apple TV video route does not carry over |

## Improvements

Suggestions, not decisions. "Seen" means it happened on a board; the rest come from code review.

### Worth doing soon

| Improvement | Why | Where to start |
|---|---|---|
| Keep trying to reconnect to WiFi | Seen 2026-12-19: after a short outage the board made 4 attempts and one scan in about 13 s, then stayed offline until it was reset | `lib/hardware/fnWiFi.cpp`, `_wifi_event_handler()`; `FNWIFI_RECONNECT_RETRIES` |
| Use less internal RAM when finding players | Seen 2026-12-19: one `cast://` discovery leaves 1-3 KB free, mDNS logs `Cannot allocate memory`, and a player was once missing from the list | `CASTMSession::discover()` in `lib/meatloaf/service/cast.cpp`, `components/mdns` |
| Test Sonos on a real speaker | Never tried on hardware. A Sonos Play:1 is on the network now; Meatloaf finds it and reads its status | `lib/meatloaf/service/cast/cast_sonos*`, `docs/cast-sonos.md` |
| Drive AirPlay 2 from a C64 | Tested only from the Meatloaf console | `docs/cast-appletv.md` has a BASIC example |

### Apple TV and casting

| Improvement | Why |
|---|---|
| Don't stop a video after one missed heartbeat | If the Apple TV does not answer one `/feedback` within 3 s, playback ends. Measure first: waiting longer also delays commands |
| Say when a link is dead | A dead link and a format the Apple TV refuses both answer `apple tv did not start this link`, after 12 s |
| AirPlay 1: clear the old photo when a second one fails | The status keeps saying the first photo is showing |
| AirPlay 1: notice a photo refused during upload | It answers `image send failed`, and an Apple TV whose model is unknown is not switched to AirPlay 2 |
| Add a line ending in the console's `write` | `write 2 play <url>` does nothing on a `cast://` channel until a `0x0D` is sent too, which is easy to miss |
| Native tests for the AirPlay 2 playback states | The rules that decide started, ended and stopped are only tested on hardware |
| Chromecast: protect a reconnect in progress | `ChromecastDriver::acquire()` reconnects without marking the session busy, so the cleanup can drop it and the next command opens a second connection. Put `acquireIO()`/`releaseIO()` around that `connect()` |
| Fire TV: say when the key cannot be read | It answers `generating adb key, try again` even when flash cannot be read. The guide should also say that deleting `/.sys/adbkey` makes a new key |
| Share code between the two AirPlay drivers | Time helpers, the photo upload and the session setup are duplicated |

### Files and the web server

| Improvement | Why |
|---|---|
| Write the Fire TV key safely | `/.sys/adbkey` is written in place, so losing power during the write destroys it. `airplay.json` is written to a temporary file and renamed |
| Keep a damaged pairing file | An `airplay.json` that cannot be parsed, or is over 8 KB, counts as missing, so the next pairing replaces it. A renamed backup would allow recovery |
| Refuse a folder move that plants a key file | With no key file in `/.sys`, a WebDAV `MOVE` onto it can bring in someone else's `airplay.json` |
| Answer 404 for a missing web page | Seen: `GET /index.html` with no such file answers 200 with the text `Error 404` |
| Faster WebDAV folder copies on internal flash | Seen: copying `/.sys` took 51 s |
| Find a crash when a C64 lists an HTTPS folder | Seen once (2026-12-09, fujiloaf-rev0): `CORRUPT HEAP: Bad tail` right after the lookup of `_.r00` for `LOAD"$:*"` of `https://api.meatloaf.cc/media/`, following a 15 minute transfer |

## Details

### Console password

**What:** ask for a password before the Meatloaf console can be used over the network.

**Why:** anyone on the local network can open the console with no password and run any command. That
includes reading the private key files (`/.sys/airplay.json`, `/.sys/adbkey`), which the web and
WebDAV server refuse to serve. Copying a key file to another name in the console and downloading the
copy gets around that refusal.

**Where the console can be reached:**

| Way in | Code |
|---|---|
| TCP port 23 | `lib/server/tcpsvr.cpp`, `session_task()` calls `console.execute()` |
| WebSocket `/ws`, used by the web console | `lib/www/ws/ws.cpp`, `ws_command.cpp` call `console.execute()` |
| USB serial | `lib/console/Console.cpp`, `repl_task()`; needs physical access |
| The C64, through `exec`-style DOS commands | not a console, but worth checking for a way around |

**To decide:**

- Is it off until a password is set, or required from the start?
- Does USB serial stay open? It is the natural way back in after a forgotten password.
- Does the same password cover the web pages, WebDAV and `config.json`? They have no login either,
  and `config.json` can be read and changed over WebDAV.
- How does the web console ask for it and remember it?

**Watch out for:**

- Store a salted hash, not the password, somewhere the web server does not serve.
- Port 23 and `http://` are not encrypted, so the password can be seen on the network. This keeps
  out casual access, not someone capturing traffic.
- Limit repeated wrong guesses without blocking the task that serves the connection.
- Modem mode (`at`) and scripts that drive port 23 must still work, or have a documented way to log
  in.

### YouTube on Apple TV

**What:** `play <YouTube link>` opens the video in the YouTube app on an Apple TV HD or 4K.

**Why:** YouTube links are refused on an Apple TV today, while Roku, Chromecast and Fire TV play
them.

**Known so far:** it works from a Mac, including pause, seek and status, and the AirPlay pairing was
accepted, so a second PIN is probably not needed. Details and open questions:
[feasibility findings](superpowers/findings/2026-12-19-youtube-on-apple-tv-findings.md).

**To decide:**

- How to tell the user that the TV is waiting for a profile to be picked.
- Whether Meatloaf may answer the TV's "Open in YouTube?" prompt by itself. Not without the user
  agreeing to it.
- A name that tells two Meatloaf boards apart in the TV's "Remote App and Devices" list; today both
  would be called "Meatloaf".
- Whether the same route can add seek to ordinary video links on these models.

### Casting to speaker groups

**What:** list speaker groups in `cast://` and play to the one the user picks. Sonos first, and any
other protocol that has groups.

| Protocol | Groups |
|---|---|
| Sonos | Yes. `ZoneGroupTopology` `GetZoneGroupState` lists every group, its members and its coordinator, from any one speaker. The coordinator takes the play commands |
| Chromecast | Yes. A group made in the Google Home app announces itself as a player of its own, on the address of one of its speakers with a different port. `castDedupeByIp()` keeps one entry per address, so a group is dropped, or hides that speaker |
| AirPlay 2 | The sender keeps several speakers in time itself, so there is no group to pick. Needs the audio route HomePods need |
| Roku, Fire TV | None found |

**To test with:** one Sonos Play:1 and one Google Home are on the network, with no groups
(2026-12-19). A real Sonos group needs a second speaker.
