# cast:// examples

C64 BASIC programs that list and control media players (Chromecast, Roku, Sonos, Fire TV)
through Meatloaf's `cast://` filesystem. Each `.bas` file is plain BASIC V2 in petcat format:

    petcat -w2 -o castplay.prg -- castplay.bas

| Program | What it does |
|---|---|
| `castlist.bas` | Lists the players Meatloaf finds on the network. |
| `castcmd.bas` | Pick a player, type commands, see its status line after each one. `?` shows the commands again, `p` picks another player, `clip <link>` plays an alert over a Sonos. |
| `castplay.bas` | Pick a player, give it a link, then drive it with single keys and a live status display. |
| `castradio.bas` | Internet radio presets: pick a player, press 1-3 to change station. |
| `castvideo.bas` | Plays a YouTube video or a video file link on the Roku Ultra or the kitchen Fire TV. |
| `castmas.bas` | Christmas theme: pick a player, then Movies, Music, Radio, Pictures or YouTube (a Sonos gets Music and Radio), then an item from that kind's list at `api.meatloaf.cc/media/` (`movies.json`, `music.json`, `radio.json`, `images.json`, `youtube.json`, all here: arrays of `title`/`url` objects; the pictures `images.json` names are in `images/` and go to `api.meatloaf.cc/media/images/` read with Meatloaf's `j` JSON Pointer queries), then drive it with keys. |

All of them expect Meatloaf on device 8; change `dv=8` in line 40 for another number.

## The protocol in three lines

    open 2,8,2,"cast://master bedroom speaker"
    print#2,"play http://relay3.slayradio.org:8000/"
    input#2,s$,p$,d$,t$ : rem state, position, duration, media

Commands: `play <link>`, `pause`, `resume`, `stop`, `seek <s>` / `seek +<s>` / `seek -<s>`,
`ff [s]`, `rew [s]`, `next`, `prev`, `vol <0-100>` / `vol +<n>` / `vol -<n>`, `mute`, `unmute`.
Each `input#` returns one fresh status line: `idle`, `buffering`, `playing`, `paused` or `error`,
then position and duration in seconds (empty when unknown), then the media link or an error message.
Not every player supports every command; an unsupported one answers `error,,,"<reason>"`.

## Things to know

- The programs switch to the lower/upper case character set. Links are case sensitive (a YouTube
  id, for one), so type capitals with SHIFT.
- Keyboard `INPUT` cuts a line at `:` and `,`, which every link has, so `castcmd` and `castplay`
  read keys with `GET` instead (subroutine 3000).
- Finding the players takes about 10-25 seconds: Meatloaf searches the network for ~3 s (results
  are kept for 60 s), and BASIC then reads the listing one byte at a time.
- Reading the `cast://` listing moves drive 8 into `cast://`. Afterwards `LOAD"$",8` lists the
  players again; `CD` back to where you were (for example `open 15,8,15,"cd:/sd":close 15`).
- Quitting closes the channel but leaves the player playing.

Tested 2026-12-07 on a C64 Ultimate with fujiloaf-rev0, against a Google Home speaker
(Chromecast): listing, play, pause, resume, volume, stop and station changes.

`castvideo` on the Roku Ultra: YouTube plays, pause and resume work; a direct mp4 link answers
OK but the Roku stays idle. On the kitchen Fire TV: YouTube opens in the YouTube app, the mp4 opens
in VLC (in the Silk browser if no player app is installed), and pause, resume and stop work.
