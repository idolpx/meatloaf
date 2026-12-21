# castmas: music, radio and pictures as well as movies

## Intent

castmas (`examples/cast/castmas.bas`) picks a player and casts a Christmas movie to it from a list
on the server (`https://api.meatloaf.cc/media/movies.json`). It should also play music, internet
radio and show pictures, each kind fed by its own list on the server in the same shape as
`movies.json`. The content stays Christmas-themed.

## Goals

- Four kinds: Movies, Music, Radio, Pictures, from `movies.json`, `music.json`, `radio.json` and
  `images.json` under `https://api.meatloaf.cc/media/`. Every file is an array of
  `{"title": ..., "url": ...}`.
- Order of choice: player, then kind, then an item from that kind's list.
- A Sonos speaker plays music and radio only, so its kind screen offers just those two. Every other
  player gets all four. The player type comes from the `cast://` listing's type column (`sonos`).
- `M` goes back through the kind screen to a new item, `C` picks another player (then kind, then
  item), and `L` reloads the current kind's list. "0 keep what is playing" stays, and the playing
  screen shows the title of what was sent to that player, as it does now.
- New sample data files, checked links only, next to `movies.json` in `examples/cast/`; the user
  uploads them.

## Non-goals

- No change to the firmware. Everything the kinds need (images on Roku, Chromecast, Fire TV and
  AirPlay; audio on Sonos) already exists.
- No per-player filtering beyond Sonos (Apple TV takes JPEG only; every sample picture is JPEG).
- No mixing of kinds in one list.

## Constraints

- BASIC stays below `$3E00`, where the icon sprites live. The program is about 8.5 KB today, so it
  has room, but list code must be shared, not copied per kind.
- The menu screen fits 18 entries, as the movie list does now.
- While a picture is shown the status has no time; a radio stream has a position but no duration.
  The playing screen already prints `--` or no duration for empty fields.
- A command a player refuses (pause on a picture, seek on a stream) comes back as an error status
  line, which castmas already shows once.

## Approaches

1. **One list loader that takes the file name** (chosen). The movie-list routine (lines 6000-6310)
   and the chooser (7000-7130) become kind-neutral: the kind sets the file name and the screen
   title. One copy of the code serves all four lists.
2. Copy the loader and chooser per kind. Rejected: four copies of the same code would use the memory
   the program has left, and every fix would have to be made four times.
3. One combined file with a kind field. Rejected: the user asked for one file per kind.

## Sample data (all links checked 2026-12-09)

- **Radio** (`radio.json`, 6): 181.FM Christmas Classics, Christmas Smooth Jazz, Christmas Kids,
  Christmas Country, Christmas Mix (`http://listen.181fm.com/181-x*_128k.mp3`), Christmas FM
  Ireland (`https://christmasfm.cdnstream1.com/2547_128.mp3`). All `audio/mpeg`. SomaFM's Christmas
  streams were left out: they gave no reply to the test client, so they could not be checked.
- **Music** (`music.json`, 18): tracks from archive.org's "Voices of Christmas Past - 1898 to 1922"
  (`https://archive.org/download/Voices_of_Christmas_Past_1898_to_1922/<file>.mp3`). The recordings
  are public domain; the collection's restoration is CC BY-NC-SA, fine for a free demo. The five
  spoken comedy tracks and the 76-minute netcast are left out.
- **Pictures** (`images.json`, 18): Wikimedia Commons JPEGs that are public domain or CC0, as
  1280-pixel thumbnails (`upload.wikimedia.org/.../thumb/...`), 57-610 KB each.

## Left to the builder

- Line numbers, prompt wording and the exact title per kind ("Music for ...", "Stations for ...").
- How the listing's type column is read alongside the name.

## Verification

On the C64 Ultimate with fujiloaf-rev0:
- Roku Ultra: one item of each kind plays or shows.
- Sonos (master bedroom speaker): the kind screen shows only Music and Radio, and both play.
- Apple TV: a picture shows. This also checks that Wikimedia serves Meatloaf's own HTTP client,
  which fetches the image on this path.
- `M`, `C`, `L` and "0 keep what is playing" still work.
