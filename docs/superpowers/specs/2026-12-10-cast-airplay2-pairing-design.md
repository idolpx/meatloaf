# cast:// on Apple TV HD and 4K (AirPlay 2 pairing and queue playback)

## Intent

Make `cast://` work on tvOS Apple TVs (Apple TV HD and every Apple TV 4K). Today these TVs answer
`airplay pairing not supported yet`. Like the rest of `cast://`, everything has to be doable from
the C64 alone, so pairing happens from the C64.

## What step zero established (2026-12-17, living room Apple TV 4K 2nd gen, tvOS 27.3)

Measured from the Mac against `AppleTV11,1` at 192.168.1.132:

- AirPlay pairing is mandatory. With Allow Access set to "Everyone", `/pair-pin-start` answers 200
  but **no PIN is shown**. With "Anyone on the Same Network" a PIN is shown, and pyatv pair-setup
  succeeded with it.
- The AirPlay 1 route (`POST /play` + `/playback-info`), even paired and encrypted, **does not
  play**. `/play` answers 200, the TV shows a spinner, and `/playback-info` answers 403. pyatv
  0.18 fails the same way; this is a known tvOS 18+ change (pyatv #2821, #2906).
- The **queue route** used by node-appletv-remote (MIT, `src/airplay-playback.ts`) **plays**.
  Apple's HLS example `img_bipbop_adv_example_fmp4/master.m3u8` reached `playing` and its position
  advanced; the user saw the video.
- **Correction 2026-12-19: progressive MP4 DOES start on this TV** over the queue route (1080p, 634 s over http in 3.4 s; an https 1080p clip in 1.9 s; end of item reported as idle). One of the links used in the original tests, `commondatastorage.googleapis.com/gtv-videos-bucket/.../BigBuckBunny.mp4`, answers 403 to everyone now; whether that explains the original result is not known. The text below is the original finding.
- **Progressive MP4 does not start** on this TV by any route tried: a direct link, and a one-segment
  `.m3u8` that points at the MP4 (the TV fetched the playlist, then sat idle). node-appletv-remote
  documents the same on Apple TV HD and 4K 1st gen on tvOS 26.6. Its testers report MP4 playing on
  a 4K 3rd gen.

## Goals

- A tvOS Apple TV pairs once from the C64 with the PIN the TV shows. The pairing survives reboots,
  firmware updates and SD swaps.
- A paired tvOS Apple TV:
  - plays HLS links, and plays MP4 wherever the TV accepts it;
  - answers `pause`, `resume`, `stop` and the status line (state, position, duration).
- An MP4 the TV will not start fails within a bounded time with a message that names the fix.
- An Apple TV 2nd/3rd gen keeps its current behaviour, with no pairing.

## Non-goals

- HomePod and any audio-only AirPlay 2 receiver.
- Screen mirroring, FairPlay (`/fp-setup`) and audio streaming of any kind.
- Remuxing or proxying MP4 through Meatloaf. The TV's `unhandledURL` request asks the sender to
  supply the media itself; it is not answered.
- Pairing with no PIN (transient pairing). It is a possible later first attempt.
- Unpairing from the TV side, volume, and `next`/`prev` (still refused, as on the Apple TV 3).

## Anti-goals

- A pairing that has to be redone after a reboot, a firmware update or an SD swap.
- Any wait that is not bounded. A TV that never answers must not hang the IEC task (AGENTS.md
  deadline rules).
- Crypto that only agrees with itself. Every primitive is checked against its published vectors
  (AGENTS.md: the CAST5 lesson).
- A spinner on the TV with an OK on the C64. An unconfirmed start is reported as such.
- Breaking the Apple TV 3 path.

## Constraints

- ESP32 and ESP32-S3. On fujiloaf-rev0, `.flash.text` is 2,913,181 of 3,342,304, so ~430 KB is
  free. IRAM is not affected because nothing here is `RAMFUNC`.
- Task stacks are internal DRAM: the IEC task's stack is 20 KB, `console_exec`'s 16 KB and the
  broker's 8 KB. Big-number and crypto working memory goes on the heap, never in a stack frame.
- ESP-IDF builds with `-fno-exceptions`: no throwing `new`, no `std::stoi`.
- The cast filesystem is gated by `DISABLE_CAST`/`MIN_CONFIG`, and new code follows the same gate.
- Every new file starts with the GPL v3 header (2026). Vendored code keeps its own header. Code
  ported from node-appletv-remote names it and its MIT license below the Meatloaf header.
- Adding or removing a component source file needs `.pio/build/<env>/CMakeCache.txt` deleted.

## Approaches considered

- **Pairing:**
  - **A. HAP PIN pairing from the C64 (chosen).** It works on a stock Apple TV with nothing but
    the C64.
  - **B. Transient pairing only.** A default Apple TV refuses it. Rejected.
  - **C. Pair from a PC and paste the keys.** Needs a computer. Rejected.
- **Playback:**
  - **AirPlay 1 `/play` over the paired channel.** Measured not to play on tvOS 27.3. Rejected.
  - **Queue route over the remote-control stream (chosen).** Measured to play HLS.
  - **Media Remote (MRP) protobuf.** Not needed: the queue route uses binary-plist `/command`s.
    Rejected as unnecessary.
- **MP4 on TVs that refuse it** (correction 2026-12-19: the 4K 2nd gen does not refuse MP4, so these matter only for models reported to, such as Apple TV HD and 4K 1st gen, untested; the bounded failure message is kept):
  - **Serve a wrapping `.m3u8`.** Measured to fail. Rejected.
  - **Remux or proxy through the ESP32.** Beyond what the board should carry. Rejected.
  - **Bounded failure with a clear message (chosen).**

## How it works

### Which TVs take which path

A device discovered from `_airplay._tcp` whose TXT `model` is `AppleTV5,*` or later (`AppleTV5,3`
HD; `AppleTV6,2`, `AppleTV11,1`, `AppleTV14,1` 4K) takes the tvOS path. `AppleTV2,*`/`AppleTV3,*`
keep the AirPlay 1 driver untouched. An unknown or missing model tries AirPlay 1 first and switches
to the tvOS path on a 401/403/470. Discovery also records TXT `deviceid` as the key for stored
pairings.

### What the user sees

1. `play <link>` on an unpaired tvOS Apple TV:
   - The driver sends `POST /pair-pin-start` and the TV shows a 4-digit PIN.
   - The command answers `error,,,"pair with the pin shown on the tv"`.
   - The session (not the driver) holds that connection, and itself, for 60 s. A PIN therefore
     survives the channel being closed and reopened, so `cast://#c=pair 1234` and
     one-channel-per-command C64 programs work.
2. `pair 1234` runs pair-setup M1-M6 on the held connection, stores the keys and answers `paired`.
   - A wrong PIN answers `wrong pin`, and the next `play` starts a new PIN.
   - An expired PIN answers `pin expired, play again`.
   - `pair` with no PIN starts a PIN even when the TV is already paired (forced re-pair). The stored
     entry is replaced only when the new pairing succeeds.
3. If `/pair-pin-start` succeeds but a PIN message would be pointless because the TV hides it
   (Allow Access "Everyone"), there is no way to detect that. The `docs/cast-appletv.md` help says
   to set Allow Access to "Anyone on the Same Network".
4. Every later play: pair-verify, the session setup below, then the link is queued.
   - The command waits for the TV to report `playing` or `paused` (startup bound below).
   - If that does not happen it answers `apple tv did not start this link`, adding `(mp4 links may
     need hls on this apple tv)` when the link is not `.m3u8`, and closes the session.
5. If the TV has forgotten us, pair-verify fails. We drop the stored pairing for that TV, start a
   new PIN and answer as in step 1.

`pair` on any other driver answers `not supported` (a `CastDriver::pair` default, like `clip`).

### Protocol

The references are **pyatv** for pairing and **node-appletv-remote** for playback. Where this
summary and the reference disagree, the reference wins and the builder records which it followed.

- **Pairing:** HAP over HTTP to port 7000, TLV8 bodies, `X-Apple-HKP: 3`.
  - **Pair-setup:** SRP-6a, RFC 5054 3072-bit group, SHA-512, user `Pair-Setup`.
    - M5/M6 are ChaCha20-Poly1305 under HKDF-SHA512 `Pair-Setup-Encrypt-*`.
    - Ed25519 signatures over HKDF(`Pair-Setup-Controller-Sign-*`) || id || long-term public key.
    - The TV's M6 signature is checked.
  - **Pair-verify:** X25519 ephemeral exchange; M2/M3 encrypted under `Pair-Verify-Encrypt-*`;
    Ed25519 signatures checked against the stored key.
- **Encrypted channel:** keys are HKDF(shared, `Control-Salt`, `Control-Write/Read-Encryption-Key`).
  - Each frame is a 2-byte little-endian length (≤ 1024, also the AAD), then the ciphertext, then a
    16-byte tag.
  - The nonce is a 64-bit little-endian counter per direction, left-padded to 12 bytes.
- **Playback session**, all on the verified control connection:
  1. RTSP `SETUP rtsp://<our ip>/<random>` with the sender setup binary plist. The TV answers with
     `eventPort` and optionally `timingPort`.
  2. Open the **event connection** to `eventPort`, encrypted under `Events-Salt` /
     `Events-Read/Write-Encryption-Key`. Every message the TV sends on it is answered `200 OK`
     (with its CSeq), and its pushed `playbackState` is kept.
  3. `POST /feedback`, then `RECORD`.
  4. `SETUP` a type-130 remote-control stream, which gives a `streamID`.
  5. `POST /command` (binary plist, `params.data` = nested binary plist) with `insertPlayQueueItem`
     (`Content-Location` = link, `mediaType` = `file`), then `setProperty actionAtItemEnd`, then
     `setRate 1`.
  6. `POST /feedback` every 2 s while the session lives.
- **Controls:**
  - `pause`/`resume` are `/command setRate 0/1`.
  - `stop` closes the session; the TV stops playback when the session ends.
  - Status is `/command playbackInfo` (or the last pushed state when a request is not possible).
  - `seek`, `ff` and `rew` answer `seek not supported on this apple tv` unless the builder finds a
    command that measurably moves the position (node-appletv-remote #44: no effect on tvOS 26).
- **Timing:** the setup advertises a local UDP timing port. The builder implements the minimal
  responder node-appletv-remote has, unless a test without it shows the TV never queries it.
- **Photos:** best-effort. If `PUT /photo` is refused on the paired channel, images answer
  `not supported on this apple tv`.

### Session lifetime

Playback continues only while the session (control connection, event connection, heartbeat) lives.
So, as with the Apple TV 3 driver:

- The session holds itself (`MSession::hold`) from a confirmed start until `stop`, a reported end,
  or a dead connection. Closing the C64 channel leaves the video playing.
- The heartbeat and draining and answering the event connection run from `keep_alive()` on the
  broker task. They take the session lock, run under bounded waits, and need no crypto beyond frame
  encrypt/decrypt. **Pair-verify and SRP never run on the broker task.** A dead connection is not
  re-established there; it ends the hold, and the next command sets up again.
- The broker's keep-alive interval must be ≤ 2 s for this session. The builder confirms the
  interval and the broker stack headroom on hardware.

### Where it lives

- **Crypto primitives** (SRP client, HKDF, ChaCha20-Poly1305, X25519, Ed25519, SHA-512): pure
  functions behind one small header, natively testable, with no device includes.
- **Binary plist** encode and decode: pure and natively tested, covering only what these messages
  need (dict, array, string, integer, real, bool, data, nested).
- **HAP messages** (TLV8, M1-M6, verify, frame encrypt/decrypt) and **playback messages** (setup
  bodies, `/command` bodies, event and status parsing): pure, natively tested, following the
  `cast_airplay_proto` pattern.
- **A tvOS session and driver** next to the AirPlay 1 ones (`AirPlay2MSession`/`AppleTvOsDriver`
  or similar, builder's naming). The AirPlay 1 driver is left as it is.
- `CastVerb::Pair` with an optional all-digit argument. A non-digit or empty PIN after `pair `
  answers `bad pin`.

### Storage

One file on **internal flash**, `/.sys/airplay.json`, never the SD card (as `/.sys/adbkey`):

- our controller identity, a pairing id (UUID) and an Ed25519 seed, **one for every TV**;
- per TV, keyed by `deviceid`: the TV's pairing id and long-term public key.

It is written only after a pairing succeeds or a stale one is dropped. A file that cannot be read
for lack of memory is retried, never replaced.

### Bounds

| Step | Bound |
|---|---|
| `pair-pin-start` | the play budget |
| held PIN connection | 60 s |
| `pair <pin>` (M1-M6, two 3072-bit modexps) | 15 s |
| play: verify + setup + queue | 8 s |
| play: startup confirmation | 12 s after the queue is accepted |
| each control or status | 5 s |

Every loop tests its deadline at the top. The whole play stays under 20 s, which the IEC task
already tolerates for the YouTube cold start.

## Testing

- **Primitives against published vectors:**
  - RFC 8439 (ChaCha20-Poly1305);
  - RFC 7748 (X25519);
  - RFC 8032 (Ed25519);
  - RFC 5869 / `cryptography`-computed (HKDF-SHA512);
  - FIPS 180-4 (SHA-512).
- **SRP-6a** with SHA-512 and 3072 bits has no RFC vector, so it is tested against a host transcript
  made with `srptools` 1.0.x, the version pyatv works with (2.0 breaks pyatv), with fixed values.
- A full pair-setup and pair-verify against a host-generated accessory transcript, byte for byte.
- **Binary plist** round-trips, plus decoding real TV replies captured on 2026-12-17
  (`SETUP` replies, the event `updateInfo`).
- **Frames** across a boundary, at exactly 1024 bytes, and with a wrong tag.
- **Hardware:**
  - pair from the C64 on the living room Apple TV 4K;
  - play the bip-bop HLS stream, `pause`, `resume`, status, `stop`;
  - close the channel and confirm it keeps playing;
  - play an MP4 and confirm the bounded message;
  - reboot the board and play without re-pairing;
  - remove the pairing on the TV and confirm a new PIN;
  - run the Apple TV 3 regression.

## Left to the builder

- **Which crypto code.** mbedTLS provides SHA-512, HMAC and big numbers (use its bignum for SRP).
  X25519, Ed25519 and ChaCha20-Poly1305 must come from vendored code, because `components/libsodium`
  has no `CMakeLists.txt` and mbedTLS's ChaCha20 is off in the board sdkconfigs. My lean is to build
  only the needed parts of the in-tree libsodium. Report the flash cost on fujiloaf-rev0 and
  lolin-d32-pro (cast on).
- Exact message bodies, header names and plist keys, taken from the references.
- File split and class names.
- Updating `docs/cast-appletv.md`, the root `AGENTS.md` cast notes and `lib/meatloaf/AGENTS.md`.
