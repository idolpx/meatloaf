# AI:// chat filesystem and one protected secrets folder

Date: 2026-12-31. Status: for review, nothing built.

## Intent

A C64 program should be able to hold a conversation with an OpenAI endpoint as easily as it reads a
file: open `AI://`, `PRINT#` a question, `GET#` the answer. Today the samples in `test/http/` build
JSON in BASIC and carry the API key and the whole history in BASIC memory.

The API key needs a safe home. Meatloaf protects secret files by naming five of them in the code, so
each new secret needs a code change, and several secrets (Wi-Fi and Roku passwords) are readable by
anyone who can reach the web server. One protected folder fixes both.

Asked for: `AIMFile`, `AIMStream`, `AIMSession`, `AIMFileSystem`; scheme `AI://`; the API key stored
with the other secrets; all secrets moved to a shared folder; a sample BASIC program.

## Goals

1. Ask, read, ask again on one open channel, with the conversation remembered.
2. The answer appears as it is generated, not after a long silence.
3. Everything in the secrets folder is protected by rule. A new secret needs no new name anywhere.
4. Existing secrets move by themselves on the first boot. No TV has to be paired again and Wi-Fi
   does not have to be re-entered.
5. Any server that speaks the same protocol (Ollama, LM Studio, OpenRouter) works too.

**Not goals:** images, audio, tools or function calling; conversations saved across a close or a
reboot; other API formats; a directory listing of `AI://`; encrypting the flash. Someone with a USB
cable, or a console on the board, can still get at a secret through firmware or flash access.

**Would count as failure:** the key shown in a log, listing, web page or answer, or sent to a server
it was not entered for; a boot that loses the Wi-Fi password; a drive that hangs without a limit.

## Approaches

| | How | Trade-off |
|---|---|---|
| **A. Chat Completions, history on Meatloaf (picked by Jaime, 2026-12-31)** | Each question POSTs the conversation so far; the answer streams back | Works with local and third-party servers. Meatloaf holds the history, so its length is limited, and earlier text is sent and billed each time |
| B. Responses API, history at OpenAI | Sends only the new question and the previous answer's id | OpenAI recommends it for new work. Conversations are stored at OpenAI by default, fewer servers support it, and earlier text is still billed |
| C. Realtime API over WebSocket | One live connection | Closest to "maintain a connection", but built for voice, and OpenAI only |

## Part 1: the secrets folder

### What moves

All of it goes to **`/.sys/secrets/` on internal flash**, never the SD card.

| Secret | Today | Then |
|---|---|---|
| Apple TV pairings | `/.sys/airplay.json` (and `.tmp`, `.bak`) | `/.sys/secrets/airplay.json` (same) |
| Fire TV key | `/.sys/adbkey` (and `.tmp`) | `/.sys/secrets/adbkey` (same) |
| Wi-Fi passwords | `/.sys/config.ini`, on flash **and** copied to SD | `/.sys/secrets/wifi.json`, by network name |
| Roku passwords | `config.json`, `cast.roku.<serial>.dev_password` | `/.sys/secrets/roku.json`, by serial number |
| SSH private keys | `/.sys/ssh/` | `/.sys/secrets/ssh/` |
| AI keys (new) | none | `/.sys/secrets/ai.json`, by server |

> **To confirm at review.** Jaime asked for "all secrets"; including the Wi-Fi, Roku and SSH secrets
> is an assumption, not an answer from Jaime.
> **The cost: an SD card no longer carries the Wi-Fi password.** Today, moving a card to another
> board brings its Wi-Fi along. After this change the second board needs the password entered once,
> or typed into `config.ini` on the card as described below. Going back to older firmware also needs
> the Wi-Fi password entered again and the TVs paired again.
> The smaller choice is to move only the Apple TV, Fire TV and AI keys and leave the rest as it is.

### The rule

- `/.sys/secrets` and everything below it is private, in any spelling the current check already
  resolves (`..`, `//`, `\`, `?`, `#`, `:`), including names with a wildcard.
- Private means what it means today: every web and WebDAV method answers 403; the console, a C64
  `LOAD` and the FujiNet flash filesystem cannot open or rename it; a folder copy leaves it out; a
  move, delete or overwrite of `/.sys` or `/` that would take it along or plant files in it is
  refused. The console may still delete a file: that is how a secret is reset.
- The five old names stay private too, for files that could not be moved and for boards that went
  back to older firmware for a while.
- The check stays in `lib/utils/private_files.*`. The modules that own secrets keep using plain
  `fopen()`.

### Reading and writing

A small helper, `lib/utils/secrets.*`, stores name/value text pairs in one JSON file per kind of
secret: get, set, delete. It writes a `.tmp` and renames it, as the AirPlay and ADB stores do, and
takes a lock, because console, web and bus tasks can all reach it. A file that cannot be read for a
reason other than "does not exist" is an error, and is never replaced by an empty one. AirPlay and
ADB keep their own formats and only change path.

### Moving on boot

Safe to repeat and safe to interrupt. The file moves (AirPlay, ADB, SSH) run as soon as internal
flash is mounted. Wi-Fi and Roku passwords are taken out where `config.ini` and `config.json` are
loaded, since those files have to be read for it.

- **AirPlay, ADB:** renamed. If the new file already exists it wins and the old one stays, private.
- **SSH:** every file in `/.sys/ssh/` is moved. The folder stays as the place to drop a new key: it
  is taken in at the next boot and replaces a key of the same name. `known_hosts` moves along because
  libssh uses one folder; there the copy already in the new folder wins.
- **Wi-Fi:** a password found in `config.ini` is saved to `wifi.json` first. Only when that worked
  is `config.ini` rewritten without it, on flash and on SD. If it did not work, `config.ini` stays
  as it was and Wi-Fi still connects. So typing a password into `config.ini` keeps working; it
  disappears from the file at the next boot. A password in the file wins over a stored one.
- **Roku:** the same, from `config.json`, also on both flash and SD.

`config.ini` keeps its `passphrase=` lines, empty. `wifi.json` holds passwords in clear text, inside
the protected folder. The `encrypt_passphrase` option is retired: today it is only set by hand, and
it covers the current network but not the stored ones. A current password saved with it on is
decrypted once while it is moved, and the option is then written as 0. Removing a network from the
stored list removes its password. A network with no password on file, and none in `config.ini`,
connects as an open network, as today.

`docs/plans/2026-12-26-fnconfig-deprecation.md` plans to move Wi-Fi settings from `config.ini` to
`config.json`, passwords included. This design replaces the password part of that plan: names can
still move to `config.json`, passwords stay in `wifi.json`.

Not covered: passwords inside a mounted URL (`ftp://user:password@...`) stay in `devices.json`.

## Part 2: AI://

### Setting it up

On the console:

```
ai key openai sk-...          save the key (never shown again)
ai key openai                 delete the key
ai                            list providers: name, url, model, "key set" or "no key"
ai set ollama url http://192.168.1.20:11434/v1/chat/completions
ai set ollama model qwen2.5:0.5b
ai set openai system answer in one short sentence
ai default ollama
```

Providers are in `config.json` under `ai` (`default`, and `providers.<name>.url|model|system`).
`openai` is built in: `https://api.openai.com/v1/chat/completions`, model `gpt-5.4-nano` (their
cheapest at the time of writing; that it accepts this endpoint must be confirmed before it ships).
`url` is always the complete address of the endpoint.

Models like to answer at length and in Markdown. Every provider without its own `system` text
therefore gets: "Answer in plain text without Markdown. Be brief, the reader has a 40 column screen."

**A key belongs to a server, not to a provider name.** It is stored under scheme, host and port of
the provider's URL and only ever sent there. `config.json` can be changed over the web, so pointing
`openai` at another host must not send that host the key. Redirects are not followed. `ai key` warns
when the URL is `http://`, since the key then travels unencrypted. Server certificates are verified
against the built-in CA bundle; a self-signed server needs `http://`. The key never goes to a log.

### Using it from the C64

| Program | Meaning |
|---|---|
| `OPEN 2,8,2,"AI://"` | New conversation with the default provider |
| `OPEN 2,8,2,"AI://OLLAMA"` | With that provider; an unknown name fails the open (74, drive not ready) |
| `PRINT#2,Q$` | Ask. A question ends at the carriage return, so `PRINT#2,A$;` can build a long one |
| `GET#2,A$` until `ST` is 64 | The answer. After that, `PRINT#2` asks the next question |
| `CLOSE 2` | Ends the conversation and forgets it |

- The channel must be open for reading and writing, which Meatloaf does for a URL on channels 2 to
  14. `LOAD"AI://"` fails without contacting anyone.
- The request goes out at the first read, so `PRINT#` returns at once.
- Text is converted between PETSCII and UTF-8. Line ends become CR; a CRLF becomes one. Typographic
  quotes, dashes, bullets and ellipses become plain characters; anything else PETSCII lacks is `?`.
- A question over 4096 bytes is refused with an error answer. An empty line is ignored.
- Asking again before the answer was read to the end stops that answer. What had arrived stays in
  the history.
- A second question before the first was read replaces it; the first is never sent. A `/` command
  sent instead takes effect at once and also replaces it.
- Two open channels are two separate conversations.

Lines that start with `/` are for Meatloaf and never leave it. Each answers one line, then ST=64:

| Line | Effect | Answer |
|---|---|---|
| `/new` | Forget the conversation | `ok` |
| `/model <name>` | Other model, this channel only | `ok` |
| `/system <text>` | Other instructions, this channel only; none given restores the provider's | `ok` |
| `/status` | Result of the last question | `<code>,"<text>"` |

`//` at the start asks a question that begins with one `/`. Any other `/word` answers
`?unknown command`. The words may be typed in upper or lower case.

### When it goes wrong

The answer is then one line starting with `?`, such as `?no key for openai`, `?key refused`,
`?no credit or too many requests`, `?cannot connect`, `?no answer`, or `?` and the server's own
message. `/status` gives the code for a program that must be sure: 0 fine, 1 no connection,
2 timed out, 3 refused by Meatloaf, otherwise the HTTP status. A failed question is not kept in the
history. If the connection breaks part way, the text so far ends with a new line and
`?connection lost`; that text, without the note, is kept.

### Limits

- Connecting: 10 s. First piece of an answer: 60 s (local servers load a model first). Between
  pieces: 30 s. Only text the C64 can see counts, so a model that thinks silently for longer ends
  in `?no answer`.
- **While Meatloaf waits, no other drive on it answers,** and a reset of the C64 is noticed only when
  the wait is over. This is how the bus task works today; `cast://` has the same limit at 20 s.
- History: 16 KB of text. When it is full, the oldest question and its answer go first. The
  instructions always stay. An answer longer than 8 KB is still delivered whole, but only its first
  8 KB is remembered.
- Memory on PSRAM boards for history, request and answers. Boards built with `MIN_CONFIG` do not get
  `AI://`.

### Structure

Follows `ws://` (`lib/meatloaf/network/ws.*` and `ws/`):

- `AIMFileSystem` registers the scheme, `AIMFile` resolves the provider, `AIMStream` turns channel
  bytes into questions and answers, `AIMSession` owns the server connection and conversation.
- One session per open channel (its broker key carries a serial number), held while the channel is
  open. The HTTPS connection is kept between questions, saving about 3 s of handshake each time. A
  kept connection that the server has since closed is reopened once, and only when no byte of the
  answer had arrived.
- `AIMStream` reaches the network only through a transport interface. That and the protocol code
  (request JSON, event stream parsing, text conversion, history trimming, commands) have no ESP-IDF
  dependency, so they run in the native tests.
- The transport uses `esp_http_client` directly, as the Roku driver does. `MeatHttpClient` is built
  around ranges and file positions and keeps errors.
- **Reading:** a read waits until there is at least one byte, returns what is there, and the next
  read returns 0 once. That ends the 512-byte buffer fill, so text reaches the C64 as it comes. A
  fill that starts with 0 is the end of the answer (ST=64). A write clears that end again
  (`discardsReadAheadOnWrite()` true, the default).
- Accepted from servers: the event stream (`choices[0].delta.content`, `[DONE]`), and a plain JSON
  reply (`choices[0].message.content`) from servers that ignore `stream`.
- The request carries `model`, `messages` and `stream` only. Servers disagree about the rest.
- `DISABLE_AI` removes it all, around whole source files, like the other `DISABLE_*` switches.

## Part 3: sample program and documentation

`apps/ai/chat.bas`, a chat in the style of `apps/cast/castcmd.bas`:

```
CHAT WITH AI
/NEW STARTS OVER, Q QUITS

YOU> WHAT IS A SID CHIP?
THE SID IS THE C64'S SOUND CHIP. IT HAS
THREE VOICES AND A FILTER.

YOU> WHO DESIGNED IT?
BOB YANNES, AT MOS TECHNOLOGY, IN 1981.
```

It reads a line with its own input routine (so commas and colons survive), prints the answer
character by character with word wrap at 40 columns, and passes `/` commands on. The heart of it:

```
100 open 2,8,2,"ai://"
110 gosub 3000: if l$="q" then close 2: end
120 print#2,l$
130 get#2,a$: s=st: print a$;: if s=0 then 130
140 print: goto 110
```

Also `apps/ai/README.md`, `docs/ai.md` (setup, commands, local servers, limits), `docs/secrets.md`
(what is stored, how to reset each one, what changed for SD cards), and the places that name the old
paths: `docs/cast-firetv.md`, `docs/cast-appletv.md`, `AGENTS.md`, `lib/meatloaf/AGENTS.md`.

## Checking it

- **Native, new:** event stream cut at every possible byte; request JSON with quotes, control
  characters and non-ASCII; history trimming; conversion both ways; every command; the read contract
  above; a dropped connection before and during an answer; a key never sent to another server.
- **Native, extended:** the private-path tests, for the folder rule in every spelling and the old
  names; the secrets store with a full disk, an unreadable file and an interrupted write; the boot
  move, stopped after each step and run again.
- **Emulator:** a board image with old-style files boots, everything has moved, the web server
  answers 403.
- **Board and C64 (needs Jaime):** Wi-Fi survives the update, a paired TV still plays, and the
  sample program against OpenAI and a local server.
- Builds of `fujiloaf-rev0`, `lolin-d32-pro` and `esp32-s3-devkitc-1`, with flash sizes. A board that
  no longer fits gets `DISABLE_AI`, and the pull request says so.

## Order of work

Part 1 first and usable on its own, then Part 2, then Part 3. Two pull requests: secrets, then AI.

## Left to the builder

File split inside `lib/meatloaf/network/ai/`, names of helpers, exact error wording, buffer sizes,
and the character substitution table.

## Calls made here, open to change

1. Wi-Fi, Roku and SSH secrets move too (box above), and Wi-Fi passwords will not go to
   `config.json` as the older plan has it.
2. Closing the channel forgets the conversation.
3. A key is tied to its server address.
4. Default model `gpt-5.4-nano`, set with `ai set openai model ...`.
5. Built-in instructions ask for short plain text.
6. Up to 60 s wait for the first piece of an answer, blocking the other drives.
