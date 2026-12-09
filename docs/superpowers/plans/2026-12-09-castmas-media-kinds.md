# castmas Music, Radio and Pictures Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** castmas casts movies, music, radio and pictures, each picked from its own list on the server.

**Architecture:** Three new data files in the shape of `movies.json`. In `castmas.bas` the movie-list loader
and chooser become kind-neutral (the kind picks the file name and the screen title), a kind screen
sits between player and list, and the player listing's type column decides which kinds a player gets.

**Tech Stack:** C64 BASIC V2 in petcat format (`petcat -w2`), JSON files, C64 Ultimate REST API and
fujiloaf-rev0 for the hardware run.

**Spec:** `docs/superpowers/specs/2026-12-09-castmas-media-kinds-design.md`

## Global Constraints

- Kinds and files: Movies `movies.json`, Music `music.json`, Radio `radio.json`, Pictures `images.json`,
  all under `https://api.meatloaf.cc/media/`; each is an array of `{"title": ..., "url": ...}`.
- Order of choice: player, then kind, then item.
- A player whose listing type is `sonos` is offered Music and Radio only; every other player all four.
- BASIC (program, variables, strings) stays below `$3E00`; list code is shared, never copied per kind.
- A list shows at most 18 entries.
- `examples/` is git-ignored: the files there are delivered, not committed. The user uploads the JSON.
- Sample content is Christmas-themed; pictures public domain or CC0 JPEG; every link checked.

## Review Focus

1. A kind whose file is not on the server yet (404 until the user uploads it) - castmas says the list is
   empty and returns to the kind screen; it must not `end` the program as the movie code does today.
2. `C` from a Sonos to a TV (or back) - the kind screen appears again with the new player's kinds, and the
   list is reloaded when the kind changes.
3. A picture on the playing screen - state `playing`, time `--`; `P` shows the player's refusal once.
4. A radio stream - time shows the position with no duration; `F`/`B` show a refusal once on players
   that cannot seek a live stream.
5. A player whose listing line has no type, or a type castmas does not know - it gets all four kinds.

Each line has a check in Task 2, Step 5.

---

### Task 1: Sample lists

**Files:**
- Create: `examples/cast/music.json`, `examples/cast/radio.json`, `examples/cast/images.json`
- Modify: `examples/cast/README.md` (the `castmas.bas` row)

**Interfaces:**
- Produces: three files in the `movies.json` shape that Task 2 reads by name (`music`, `radio`, `images`).

- [ ] **Step 1: Write the check script** at the scratchpad, `check_lists.py`, taking file paths. For each
  file it asserts: a JSON array of 1-18 objects; each has exactly the keys `title` and `url`; the title is
  1-35 characters of plain ASCII (castmas prints it through PETSCII); and the link answers HTTP 200 or 206
  to a GET of its first 2 KB with a Content-Type starting `audio/` for music and radio and `image/jpeg`
  for images. Radio streams may not end, so read at most 2 KB with a 10 s timeout. Print one line per
  failure and exit 1 if there were any.

- [ ] **Step 2: Run it on `movies.json` as a control**

Run: `python3 check_lists.py examples/cast/movies.json` (the type check is skipped for movies)
Expected: the script runs and reports. The longest movie title is 37 characters, so expect exactly one
length failure. That proves the length check fires; movies.json itself is not changed.

- [ ] **Step 3: Write the three files** from the sources in the spec's "Sample data" section:
  - `radio.json`: the six stations, titles `181.FM Christmas Classics`, `181.FM Christmas Smooth Jazz`,
    `181.FM Christmas Kids`, `181.FM Christmas Country`, `181.FM Christmas Mix`, `Christmas FM Ireland`.
  - `music.json`: the 18 non-spoken tracks of `Voices_of_Christmas_Past_1898_to_1922` (tracks 01-06,
    08-11, 13-19, 22, 23; not 07, 12, 20, 21 or the netcast), titled by song name, linked as
    `https://archive.org/download/Voices_of_Christmas_Past_1898_to_1922/<file>.mp3` (the plain `.mp3`,
    not `_64kb` or `_vbr`).
  - `images.json`: the 18 Wikimedia Commons pictures found on 2026-12-09, each its 1280-pixel thumbnail
    URL, titled by what it shows (for example `Merry Old Santa Claus (Nast)`), all public domain or CC0.

- [ ] **Step 4: Run the check on the three files**

Run: `python3 check_lists.py examples/cast/radio.json examples/cast/music.json examples/cast/images.json`
Expected: no failures, exit 0.

- [ ] **Step 5: Update the README row** for `castmas.bas`: pick a player, then Movies, Music, Radio or
  Pictures (a Sonos gets Music and Radio), each from its own file under `api.meatloaf.cc/media/`; the
  four sample files are in this folder.

---

### Task 2: castmas kinds

**Files:**
- Modify: `examples/cast/castmas.bas` (listing reader 1200-1270, player chooser 2000-2040, new kind
  chooser, list loader 6000-6310, item chooser 7000-7130, main flow 60-190 and keys 380-386)

**Interfaces:**
- Consumes: the file names from Task 1 (`movies`, `music`, `radio`, `images`).
- Produces, inside the program:
  - `ty$(i)`: listing type of player i, the text after the closing quote with spaces removed ("" if none).
  - `k$(1..4)` = `Movies`, `Music`, `Radio`, `Pictures`; `f$(1..4)` = `movies`, `music`, `radio`, `images`.
  - `kd`: the chosen kind, 1-4.
  - Subroutine `2500`: the kind screen for player `pn`, result in `kd`. Offers 2 and 3 only when
    `ty$(pn)="sonos"`, else 1-4. `C` there goes to the player chooser first.
  - Subroutine `6000`: loads `f$(kd)+".json"` into `m$()`/`nm`, unchanged otherwise.
  - Subroutine `7000`: the item chooser, titled `k$(kd)+" for "+n$`. `M` chosen on the playing screen
    goes through `2500` before `7000`, and reloads the list only when `kd` changed.

- [ ] **Step 1: Baseline.** Tokenize the current program and note its size.

Run: `petcat -w2 -o castmas.prg -- examples/cast/castmas.bas && ls -l castmas.prg` (in the scratchpad)
Expected: about 8.5 KB.

- [ ] **Step 2: Make the changes** listed under Interfaces. Also:
  - The player-chooser title becomes `Which player?`.
  - A list that loads empty prints `Nothing under the tree (<status>)`, waits for a key and returns to
    the kind screen. It must not `end`.
  - The loading line reads `Unwrapping the <kind> list`.
  - `pt$()` keeps working for every kind, so "0 keep what is playing" shows the title last sent to
    that player.
  - Keep total program plus arrays well under `$3E00`. `dim` sizes stay as they are.

- [ ] **Step 3: Tokenize and size check**

Run: `petcat -w2 -o castmas.prg -- examples/cast/castmas.bas && ls -l castmas.prg`
Expected: no petcat errors; the file is under 11 KB (leaves room under `$3E00` for 20 titles of up to
35 characters plus variables).

- [ ] **Step 4: Run on the C64.** Load it the way the cast session did: reset the C64 Ultimate
  (192.168.1.64), POST the body to `$0801`, set `$2D`/`$2F`/`$31` to the end, type `RUN`. Wait a fixed
  time before every screen read, and never poll during a listing or load. Until the user uploads the
  new files, point the loader at a test copy served from Meatloaf's own web server (`/sd`), noted as a
  ruling, then switch back to `https://api.meatloaf.cc/media/`.

- [ ] **Step 5: Hardware checks.** Each must hold:
  - Roku Ultra: kind screen shows all four; one Movie plays; one Music track plays (state `playing`,
    time counts); one Radio station plays (position, no duration); one Picture shows (state `playing`,
    time `--`, `P` shows `not supported for images` once).
  - Master bedroom speaker (Sonos): the kind screen shows only Music and Radio; one of each plays.
  - Apple TV: one Picture shows. Check the serial log for `photo ... : 200`; this confirms Wikimedia
    serves Meatloaf's own HTTP client.
  - `C` from the Sonos to the Roku Ultra shows four kinds again; `M` to another kind reloads the list;
    `L` reloads; `0` keeps what is playing with its title.
  - A kind whose file is missing (rename one test file): `Nothing under the tree (404 ...)`, then back
    to the kind screen.
  - A player with no type column cannot be produced on purpose. Check by reading the code: an empty
    or unknown `ty$` offers all four.

- [ ] **Step 6: Leave a clean state.** Stop the serial capture, and leave the test copy on `/sd` or
  remove it as the user prefers.
