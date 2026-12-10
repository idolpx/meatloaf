# cast:// on Apple TV HD and 4K (AirPlay 2 pairing)

## Intent

Make `cast://` work on tvOS Apple TVs (Apple TV HD and every Apple TV 4K) the way it already works
on an Apple TV 3: `play <link>`, `pause`, `resume`, `stop`, `seek`, `ff`/`rew`, photos, and the
status line. Today these TVs answer `airplay pairing not supported yet`. Like the rest of
`cast://`, everything has to be doable from the C64 alone, so pairing happens from the C64.

## Goals

- A tvOS Apple TV pairs once from the C64, using the PIN the TV shows, and stays paired across
  reboots and SD-card swaps.
- After pairing, every existing AirPlay command behaves exactly as it does on an Apple TV 3, over
  an encrypted connection.
- An Apple TV 2nd/3rd gen keeps its current behaviour, with no pairing.

## Non-goals

- HomePod and any audio-only AirPlay 2 receiver (it needs RAOP audio streaming; deferred).
- Screen mirroring, FairPlay (`/fp-setup`) and audio streaming of any kind.
- Pairing with no PIN (transient pairing, "Anyone on the network" setups). This could be added
  later as a first attempt before the PIN.
- Unpairing or removing a pairing from the TV side.
- Volume and `next`/`prev`. These stay refused, as on the Apple TV 3.

## Anti-goals

- A pairing that has to be redone after a reboot, a firmware update or an SD swap.
- Any wait that is not bounded. A TV that never answers must not hang the IEC task (see the
  deadline rules in AGENTS.md).
- Crypto that only agrees with itself. Every primitive must be checked against its published test
  vectors (AGENTS.md: the CAST5 lesson).
- Breaking the Apple TV 3 path.

## Constraints

- ESP32 and ESP32-S3. On fujiloaf-rev0, `.flash.text` is 2,913,181 of 3,342,304, so ~430 KB is
  free. IRAM is not affected because nothing here is `RAMFUNC`.
- Task stacks are internal DRAM: the IEC task's stack is 20 KB and `console_exec`'s is 16 KB.
  Big-number and crypto working memory goes on the heap, never in a stack frame (AGENTS.md:
  decoder tables).
- ESP-IDF builds with `-fno-exceptions`: no throwing `new`, no `std::stoi`.
- The cast filesystem is gated by `DISABLE_CAST`/`MIN_CONFIG`, and new code follows the same gate.
- Every new file starts with the GPL v3 header (2026). Vendored crypto keeps its own license
  header.
- Adding or removing a component source file needs `.pio/build/<env>/CMakeCache.txt` deleted.

## Approaches considered

- **A. HAP pairing from the C64 with the TV's PIN (chosen).** We implement pair-setup (SRP-6a),
  pair-verify, and the encrypted HTTP channel in firmware, and store the keys on internal flash.
  - It works on a stock Apple TV with nothing but the C64.
  - It is the most code.
- **B. Transient pairing only (no PIN).** Less code and nothing to store, but a default Apple TV
  refuses it. Rejected as the only path; it is a possible later addition to A.
- **C. Pair with pyatv on a PC and paste the keys into config.** The least firmware code, but it
  needs a computer and Python, which breaks the do-it-from-the-C64 premise. Rejected.

## How it works

### Which TVs pair

A device discovered from `_airplay._tcp` whose TXT `model` is `AppleTV5,*` or later (Apple TV HD
is `AppleTV5,3`; 4K models are `AppleTV6,2`, `AppleTV11,1` and `AppleTV14,1`) takes the paired
path. `AppleTV2,*` and `AppleTV3,*` keep the AirPlay 1 path untouched. An unknown or missing model
takes the AirPlay 1 path first, then the paired path if it gets 401/403/470.

Discovery also records TXT `deviceid` as the device's stable key for stored pairings. The `id`
field on `CastDevice` (or a new field, whichever is cleaner) carries it.

### What the user sees

1. `play <link>` on an unpaired tvOS Apple TV:
   - The driver sends `POST /pair-pin-start`, and the TV shows a 4-digit PIN.
   - The command answers `error,,,"pair with the pin shown on the tv"`.
   - The session keeps that connection open for 60 s (the PIN belongs to it), the same pattern as
     the Fire TV Allow prompt.
2. The user writes `pair 1234` on the same channel.
   - The driver runs pair-setup M1-M6 on the held connection and stores the keys.
   - It answers `paired`; the status line after it reports `idle`.
   - A wrong PIN answers `wrong pin`, and the next `play` starts a new PIN.
   - An expired PIN answers `pin expired, play again`.
3. Every later connection runs pair-verify (a fraction of a second) and then the normal AirPlay
   commands, encrypted.
4. If the TV has forgotten us (the user removed the pairing on the TV, or the TV was reset),
   pair-verify fails. We drop our stored pairing for that TV, start a new PIN, and answer as in
   step 1.

`pair` with no PIN, on a tvOS Apple TV, starts a PIN without playing anything, **even when the TV
is already paired**. This is how a user forces a re-pair. The stored entry is replaced only when
the new pairing succeeds. *(My call.)* On any other
driver, `pair` answers `not supported` (a `CastDriver::pair` default, like `clip`).

### Protocol

This is HomeKit Accessory Protocol pairing as tvOS uses it for AirPlay. **The reference
implementation is pyatv** (`pyatv/auth/hap_*`, `pyatv/support/hap_srp.py`,
`pyatv/protocols/airplay/auth/`). Where this summary and pyatv disagree, pyatv wins, and the
builder records which it followed.

- All pairing messages are TLV8 bodies, `Content-Type: application/octet-stream`, sent with the
  header pyatv sends (`X-Apple-HKP`), to port 7000 on the TV.
- **Pair-setup** (`/pair-setup`): uses SRP-6a with the RFC 5054 3072-bit group, SHA-512 and user
  `Pair-Setup`, with the PIN as the password.
  - M5/M6 are ChaCha20-Poly1305, keyed by HKDF-SHA512 with the `Pair-Setup-Encrypt-*` salt/info.
  - Our signature is Ed25519 over HKDF(`Pair-Setup-Controller-Sign-*`) || our pairing id || our
    long-term public key.
  - We check the TV's M6 signature and keep its pairing id and long-term public key.
- **Pair-verify** (`/pair-verify`): an X25519 ephemeral exchange.
  - M2 and M3 are encrypted under HKDF(`Pair-Verify-Encrypt-*`).
  - Each side signs (its X25519 public key || its pairing id || the other side's X25519 public
    key) with its Ed25519 long-term key.
  - We verify the TV's signature against its stored key.
- **Encrypted channel**: after pair-verify, the keys are HKDF(shared secret, `Control-Salt`,
  `Control-Write-Encryption-Key` / `Control-Read-Encryption-Key`).
  - Each frame is a 2-byte little-endian length (≤ 1024), used as AAD, then the ciphertext, then a
    16-byte tag.
  - The nonce is a 64-bit little-endian counter per direction, left-padded to 12 bytes.
  - All HTTP after verify, in both directions, goes through it, and the counters reset on every
    new connection.

### Where it lives

- **Crypto primitives** (SRP client, HKDF, ChaCha20-Poly1305, X25519, Ed25519, SHA-512) are pure
  functions behind one small header in `lib/meatloaf/service/cast/`. They are natively testable
  and have no device includes.
- **The HAP messages** (TLV8 encode/decode, building and checking M1-M6 and the verify messages,
  frame encrypt/decrypt) are pure and natively tested. This follows the `cast_airplay_proto`
  pattern.
- **`AirPlayMSession`** gains:
  - a paired mode: pair-verify on `open()`, and frames instead of plain bytes in `request()`,
    `requestStream()` and `receive()`;
  - the pending-PIN state. The session, not the driver, owns the held connection and holds itself
    (`MSession::hold`) for the 60 s, so a PIN survives the channel being closed and reopened. That
    keeps `cast://#c=pair 1234` and one-channel-per-command C64 programs working. *(My call.)*
  - Its locking and deadline rules are unchanged. `keep_alive()` still never reconnects. Any
    reconnect (the next command's `open()`) runs pair-verify, so no crypto runs on the broker
    task. *(My call.)*
- **`AirPlayDriver`** gains `pair(pin)` and the paired-path decision.
- **Command parsing**: `CastVerb::Pair`, where `pair` takes an optional all-digit argument. A
  non-digit or empty PIN after `pair ` answers `bad pin`.

### Storage

Pairing is stored in one file on **internal flash**, `/.sys/airplay.json`, never on the SD card:
`mlConfig` follows the card, and losing the keys means pairing every TV again. This mirrors
`/.sys/adbkey`. The file holds:

- our controller identity: the pairing id (a UUID, made once) and the Ed25519 seed. It is **one
  identity for every TV**, as with the ADB key;
- per TV, keyed by `deviceid`: the TV's pairing id and long-term public key.

It is written only after a pairing succeeds or a stale pairing is dropped. A file that cannot be
read for lack of memory is retried, never replaced (the ADB rule).

### Bounds

| Step | Bound |
|---|---|
| `pair-pin-start` | the play budget |
| held PIN connection | 60 s |
| `pair <pin>` (M1-M6, including two 3072-bit modexps) | 15 s |
| pair-verify | inside each command's existing budget, measured on hardware and reported |

Every loop tests its deadline at the top (AGENTS.md cast rules).

## What must be verified first

**Step zero, before any firmware:** confirm on the user's Apple TV HD or 4K that, once paired,
tvOS still plays a link sent with `/play`. Pair with pyatv from the Mac (`atvremote ... pair`) and
then play with `atvremote ... play_url=<mp4>`. If that fails, stop and come back: everything after
pairing would change. Record the TV's model, tvOS version and the TXT record. Also capture pyatv's exact request
sequence (`atvremote --debug`).
- Extra headers or a different `/play` body format (e.g. a binary plist) are fine: they are
  message details.
- Anything beyond `/pair-*` plus the existing AirPlay HTTP endpoints (an RTSP `SETUP`,
  `/fp-setup`, a reverse or event channel) is a **stop-and-come-back** result. *(My call.)*

**Photos are best-effort on tvOS.** pyatv cannot send one, so step zero cannot check it. If tvOS
refuses `PUT /photo` on the paired channel, images answer `not supported on this apple tv`, and
video/audio links are the acceptance bar. *(My call.)*

## Testing

- Every primitive is checked against its published vectors, the full ones, not a
  round-trip-with-itself test:
  - RFC 8439 for ChaCha20-Poly1305;
  - RFC 7748 for X25519;
  - RFC 8032 for Ed25519;
  - RFC 5869 for HKDF (SHA-512 cases, or vectors computed with Python's `cryptography`);
  - SHA-512 per FIPS 180-4.
- **SRP-6a with SHA-512 and a 3072-bit group has no RFC vector.** The test uses a transcript made
  on the host with the same SRP library pyatv uses (`srptools`), with fixed salt, private values
  and PIN.
- A full pair-setup and pair-verify exchange runs natively against a host-generated accessory
  transcript (made with pyatv's or HAP-python's accessory side), so M1-M6 and the verify messages
  are checked byte for byte.
- Frame encrypt/decrypt is tested across a frame boundary, at exactly 1024 bytes, and with a
  wrong tag.
- Hardware: pair from a C64 or the console on an Apple TV HD or 4K, then run the full command set
  (as verified on the Apple TV 3 on 2026-12-07). Then reboot the board, play without re-pairing,
  remove the pairing on the TV, and check that the next play asks for a new PIN. The Apple TV 3
  regression run is also required.

## Left to the builder

- **Which crypto code to use.**
  - mbedTLS already provides SHA-512, HMAC and big numbers; use its bignum for SRP.
  - X25519, Ed25519 and ChaCha20-Poly1305 must come from vendored code:
    - `components/libsodium` is in the tree but has no `CMakeLists.txt` and is not built.
    - mbedTLS's ChaCha20 is off in the board sdkconfigs, and it has no Ed25519.
  - My lean: build only the needed parts of the in-tree libsodium as a component. A smaller
    single-file library is fine if it passes the vectors.
  - Report the flash cost on fujiloaf-rev0 and lolin-d32-pro (cast on).
- Exact message bodies and header names, taken from pyatv.
- Where the TLV8 and frame code sit (one file or two).
- Updating `docs/cast-appletv.md`, the root `AGENTS.md` cast notes and `lib/meatloaf/AGENTS.md`.
