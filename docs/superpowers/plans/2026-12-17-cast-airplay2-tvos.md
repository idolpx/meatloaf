# cast:// on tvOS Apple TVs (AirPlay 2 pairing and queue playback) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Pair a tvOS Apple TV from the C64 with its PIN, then play, pause, resume, stop and report status for links over the encrypted AirPlay 2 queue route.

**Architecture:** Everything protocol-shaped is pure and natively tested in a new `test/native/test_cast_hap` suite:
- crypto (Monocypher plus an mbedTLS-bignum SRP client);
- TLV8 and HAP pairing messages;
- the frame cipher;
- a binary-plist codec;
- the tvOS playback messages.

A new `AirPlay2MSession` + `AppleTvOsDriver` pair uses them on the device. It sits beside the untouched AirPlay 1 driver, and `makeAppleTvDriver()` picks between the two by TXT `model`.

**Tech Stack:** C++17, ESP-IDF 5.5 / PlatformIO, Monocypher 4.0.2 (vendored, CC0/BSD-2), mbedTLS 3.6 bignum, Unity native tests, Python 3 (`srptools==1.0.1`, `cryptography`) for host-generated fixtures.

**Spec:** `docs/superpowers/specs/2026-12-10-cast-airplay2-pairing-design.md`

## Global Constraints

- Branch: `feature/cast-airplay2` (off `feature/cast-fs`).
- **`DISABLE_AIRPLAY2` gates the whole feature.** Every new `lib/` source file is wrapped whole in `#if !defined(DISABLE_CAST) && !defined(DISABLE_AIRPLAY2) && !defined(MIN_CONFIG) // MEATLOAF-GATE`, because `lib/` sources are plain objects that the linker never drops.
  - Every call site that reaches the new code (the `makeAppleTvDriver()` routing and the AirPlay 1 fallback) uses the same `// MEATLOAF-GATE` guard.
  - With the flag set, tvOS Apple TVs answer `airplay pairing not supported yet` exactly as today, and the Monocypher component is unreferenced, so it drops from the link.
  - The pure `pair` verb parsing in `cast_command` stays ungated; the driver default answers `not supported`.
  - The flag is documented in `platformio.ini.sample` beside `DISABLE_CAST`/`DISABLE_WS` and set on no board by default.
- New files start with the GPL v3 Meatloaf header, year 2026. Vendored Monocypher keeps its own header. Code ported from node-appletv-remote (MIT, Ted Slesinski) or pyatv (MIT) names its origin and license below the Meatloaf header.
- ESP-IDF is `-fno-exceptions`: no throwing `new`, no `std::stoi`/`std::stof`. Read config with `json_str()`/`json_int()`, never `value()`.
- Big numbers, crypto contexts and buffers ≥ 1 KB go on the heap (`malloc` + NULL check), never in a stack frame.
- The broker task never runs pair-setup, pair-verify or SRP.
- Bounds:
  - pin-start: the play budget;
  - held PIN connection: 60 s;
  - `pair <pin>`: 15 s;
  - verify + setup + queue: 8 s;
  - startup confirmation: 12 s after the queue is accepted;
  - each control or status: 5 s;
  - every loop tests its deadline at the top.
- Exact user strings:
  - `pair with the pin shown on the tv`
  - `paired`
  - `wrong pin`
  - `pin expired, play again`
  - `bad pin`
  - `apple tv did not start this link`, plus ` (mp4 links may need hls on this apple tv)` when the link is not `.m3u8`
  - `seek not supported on this apple tv`
  - `not supported on this apple tv` (images, if `/photo` is refused)
- Pairings live in `/.sys/airplay.json` on internal flash (`fsFlash`), never the SD card. There is one controller identity for every TV.
- Never stage `include/version.h`. Commits carry no AI attribution.
- Builds: check `pgrep -fl "[p]io run"` first, use `PATH=~/.platformio/penv/bin:$PATH pio`, and redirect output to a file rather than piping it into `tail`.
- Adding or removing a component source file needs `.pio/build/<env>/CMakeCache.txt` deleted.
- Run the native suite as `PATH=~/.platformio/penv/bin:$PATH pio test -e native -f native/test_cast_hap`. `test_hdd_read` hangs on macOS; never run the whole native set without `-i native/test_hdd_read`.

## Review Focus

1. **TLV8 values over 255 bytes** (the 384-byte SRP public key and proof): split across consecutive same-type items and reassembled on parse. Pinned in Task 3.
2. **Encrypted frames arriving split or merged**: one frame across two reads, or two frames plus part of a third in one read. Decoding must keep the remainder and never re-decrypt. Pinned in Task 3.
3. **An event-channel request whose body spans frames, or two requests in one read**: each is answered once, echoing its `CSeq`. Pinned in Task 5.
4. **A PIN with a leading zero (`0123`)** stays a 4-character string end to end, and a `pair` argument with a non-digit answers `bad pin`. Pinned in Task 6.
5. **A damaged `/.sys/airplay.json`** (not JSON, a number where an object belongs, a short key) must not abort and must not be overwritten unless a pairing then succeeds. Pinned in Task 6.
6. **A link like `https://x/a.M3U8?token=1`**: HLS detection ignores case and the query, so it gets no mp4 hint. Pinned in Task 5.

---

### Task 1: Crypto primitives (Monocypher component and `cast_hap_crypto`)

**Files:**
- Create: `components/monocypher/` (Monocypher 4.0.2 `src/monocypher.{c,h}`, `src/optional/monocypher-ed25519.{c,h}`, `LICENCE.md`), `components/monocypher/CMakeLists.txt`
- Create: `lib/meatloaf/service/cast/cast_hap_crypto.h`, `cast_hap_crypto.cpp`
- Create: `test/native/test_cast_hap/test_cast_hap.cpp`, `test/native/test_cast_hap/engine_sources.cpp`
- Modify: `platformio.ini.sample` `[env:native]` build_flags: add `-I components/monocypher` with a `; test_cast_hap:` comment. Mirror the change in the local `platformio.ini` without staging it.

**Interfaces:**
- Produces (`cast_hap_crypto.h`), all returning `bool` = success, with fixed-size `uint8_t` arrays:
  - `void hapSha512(const uint8_t *in, size_t n, uint8_t out[64]);`
  - `void hapHmacSha512(const uint8_t *key, size_t kn, const uint8_t *in, size_t n, uint8_t out[64]);`
  - `void hapHkdfSha512(const uint8_t *ikm, size_t n, const char *salt, const char *info, uint8_t *out, size_t outn);` (salt and info are ASCII strings, as HAP uses them)
  - `void hapX25519Public(const uint8_t sk[32], uint8_t pk[32]);`
  - `bool hapX25519Shared(const uint8_t sk[32], const uint8_t peer[32], uint8_t shared[32]);` (false on an all-zero result)
  - `void hapEd25519Public(const uint8_t seed[32], uint8_t pk[32]);`
  - `void hapEd25519Sign(const uint8_t seed[32], const uint8_t *msg, size_t n, uint8_t sig[64]);`
  - `bool hapEd25519Verify(const uint8_t pk[32], const uint8_t *msg, size_t n, const uint8_t sig[64]);`
  - `void hapSeal(const uint8_t key[32], const uint8_t nonce[12], const uint8_t *aad, size_t an, const uint8_t *in, size_t n, uint8_t *out, uint8_t tag[16]);` (RFC 8439 ChaCha20-Poly1305)
  - `bool hapOpen(const uint8_t key[32], const uint8_t nonce[12], const uint8_t *aad, size_t an, const uint8_t *in, size_t n, const uint8_t tag[16], uint8_t *out);`
  - `void hapNonce(const char *label, uint8_t nonce[12]);` (four zero bytes, then the 8-byte ASCII label, e.g. `PS-Msg05`)
  - `void hapCounterNonce(uint64_t counter, uint8_t nonce[12]);` (four zero bytes, then the counter little-endian)
  - `void hapRandom(uint8_t *out, size_t n);` (`esp_random` on device, overridable for tests with `void hapSetRandom(void (*fn)(uint8_t*, size_t));`)

- [ ] **Step 1:** Vendor Monocypher 4.0.2 from `https://github.com/LoupVaillant/Monocypher` (tag `4.0.2`). Keep its files and header unmodified. Write `components/monocypher/CMakeLists.txt` with `idf_component_register(SRCS "monocypher.c" "monocypher-ed25519.c" INCLUDE_DIRS ".")`. Put the Meatloaf GPL header on the CMakeLists only.
- [ ] **Step 2: Write the failing tests** in `test_cast_hap.cpp`:
  - `test_sha512_abc`: FIPS 180-4 "abc", `ddaf35a1…a54ca49f`.
  - `test_hmac_sha512_rfc4231_case2`.
  - `test_hkdf_sha512_pinned`: a vector computed with Python `cryptography` HKDF (SHA512, ikm 22×0x0b, salt `Pair-Setup-Encrypt-Salt`, info `Pair-Setup-Encrypt-Info`, 32 bytes). The generating command goes in a comment.
  - `test_x25519_rfc7748_5_2_vector1`; `test_x25519_rfc7748_6_1_alice_bob` (both public keys and the shared secret).
  - `test_ed25519_rfc8032_test1` and `test_ed25519_rfc8032_test2`: public key, signature, verify true, and verify false with one flipped signature bit.
  - `test_chacha20poly1305_rfc8439_2_8_2`: ciphertext and tag; `hapOpen` round-trips; `hapOpen` is false with one tag bit flipped.
  - `test_nonce_layouts`: `hapNonce("PV-Msg02")` = `00 00 00 00 50 56 2D 4D 73 67 30 32`; `hapCounterNonce(1)` = `00 00 00 00 01 00 … 00`.
- [ ] **Step 3: Run to fail.** `engine_sources.cpp` `#include`s `cast_hap_crypto.cpp` and the two Monocypher `.c` files, the same pattern `test_cast/engine_sources.cpp` uses.
  Run: `PATH=~/.platformio/penv/bin:$PATH pio test -e native -f native/test_cast_hap > /tmp/claude-501/hap.log 2>&1; grep -E "FAIL|PASS|error" /tmp/claude-501/hap.log | head`
  Expected: build error (`cast_hap_crypto.h` missing).
- [ ] **Step 4: Implement `cast_hap_crypto.cpp`** over Monocypher:
  - `crypto_sha512*` and `crypto_sha512_hmac*`;
  - HKDF as RFC 5869 extract + expand over HMAC-SHA512;
  - `crypto_x25519`;
  - `crypto_ed25519_*`;
  - AEAD via `crypto_chacha20_ietf` + `crypto_poly1305` per RFC 8439 §2.8 (pad16, lengths le64), or Monocypher's IETF AEAD if it matches the vectors.
  - Constant-time tag compare (`crypto_verify16`).
  - Under `TEST_NATIVE`, `hapRandom` uses the override or `/dev/urandom`.
- [ ] **Step 5: Run to pass.** Same command. Expected: all Task 1 tests PASS.
- [ ] **Step 6: Commit.** `git add components/monocypher lib/meatloaf/service/cast/cast_hap_crypto.* test/native/test_cast_hap platformio.ini.sample && git commit -m "feat(cast): HAP crypto primitives over Monocypher"`

### Task 2: SRP-6a client (3072-bit, SHA-512)

**Files:**
- Create: `lib/meatloaf/service/cast/cast_hap_srp.h`, `cast_hap_srp.cpp`
- Create: `test/native/test_cast_hap/host/build_mbedtls_bignum.py` (an extra_script modelled on `test/native/test_archive_extract/host/build_libarchive.py`). It compiles mbedTLS's `bignum.c`, `bignum_core.c`, `constant_time.c` and `platform_util.c` from `~/.platformio/packages/framework-espidf/components/mbedtls/mbedtls/library` with the stock host config and links them into the native program.
- Create: `test/native/test_cast_hap/host/make_srp_vector.py`, which writes `test/native/test_cast_hap/fixtures/srp_vector.h` (generated; no header needed).
- Modify: `platformio.ini.sample` `[env:native]` `extra_scripts` and `-I …/mbedtls/include` (mirror it locally without staging).

**Interfaces:**
- Consumes: `hapSha512` and `hapRandom` (Task 1).
- Produces:
  ```cpp
  struct HapSrpClient;                       // opaque; heap-allocated
  HapSrpClient *hapSrpStart(const uint8_t salt[16], const uint8_t *B, size_t bn,
                            const std::string &pin, const uint8_t *a /*32 bytes, nullptr = random*/);
  // A (384 bytes), M1 proof (64), session key K (64); valid after a successful start
  const std::vector<uint8_t> &hapSrpA(const HapSrpClient *);
  const uint8_t *hapSrpProof(const HapSrpClient *);      // 64
  const uint8_t *hapSrpKey(const HapSrpClient *);        // 64
  bool hapSrpVerifyServer(const HapSrpClient *, const uint8_t *M2, size_t n);
  void hapSrpFree(HapSrpClient *);
  ```
  `hapSrpStart` returns nullptr on a bad B (`B mod N == 0`) or on an allocation failure.

- [ ] **Step 1: Write `make_srp_vector.py`.** It uses `srptools==1.0.1` (2.0 breaks pyatv; note that in a comment) with the RFC 5054 3072-bit group, SHA-512, user `Pair-Setup`, PIN `"2598"`, a fixed salt, a fixed server private value and a fixed client private value `a`. It emits a C header holding salt, B, a, the expected A, M1, K and M2, computed the way pyatv's `hap_srp.py` does: srptools `SRPClientSession` with the same padding. Run it and commit the header.
- [ ] **Step 2: Write the failing tests:**
  - `test_srp_matches_srptools_vector`: start with the fixture's salt, B and a; A, proof and key equal the fixture; `hapSrpVerifyServer(M2)` is true.
  - `test_srp_rejects_wrong_server_proof`: one flipped byte of M2 gives false.
  - `test_srp_rejects_zero_B`: B = N gives nullptr.
  - `test_srp_pin_is_a_string`: with the same salt, B and a, PIN `"0123"` gives a different proof from PIN `"123"`. This guards against parsing the PIN as a number.
- [ ] **Step 3: Run to fail.** Same suite command. Expected: build error (no `cast_hap_srp.h`).
- [ ] **Step 4: Implement.** Use `mbedtls_mpi` for N, g, k = H(N | pad(g)), x = H(salt | H("Pair-Setup:" + pin)), u = H(pad(A) | pad(B)) and S = (B − k·gˣ)^(a + u·x) mod N, then K = H(S), M1 = H(H(N) xor H(g) | H(user) | salt | A | B | K) and the expected M2 = H(A | M1 | K). Padding and hash inputs must match the fixture. The fixture, not this formula, is the authority.
- [ ] **Step 5: Run to pass.** Expected: all Task 1 and Task 2 tests PASS.
- [ ] **Step 6: Commit.** `git commit -m "feat(cast): SRP-6a client for HAP pair-setup"`, with the new files, fixtures and `platformio.ini.sample`.

### Task 3: TLV8, HAP pairing messages and the frame cipher

**Files:**
- Create: `lib/meatloaf/service/cast/cast_hap.h`, `cast_hap.cpp`
- Create: `test/native/test_cast_hap/host/make_hap_transcript.py`, which writes `fixtures/hap_transcript.h` (generated)

**Interfaces:**
- Consumes: Tasks 1 and 2.
- Produces:
  ```cpp
  std::string tlv8Encode(const std::vector<std::pair<uint8_t, std::string>> &items); // splits >255
  bool tlv8Decode(const std::string &in, std::map<uint8_t, std::string> &out);     // joins same-type runs
  struct HapIdentity { std::string id; uint8_t seed[32]; uint8_t pk[32]; };   // ours
  struct HapPeer     { std::string id; uint8_t pk[32]; };                      // the TV
  class HapPairSetup {     // one pairing attempt; heap-allocated by the caller
  public:
      HapPairSetup(const HapIdentity &me, const std::string &pin);
      std::string m1();                                  // state 1, method 0
      bool m2(const std::string &body, std::string &m3, std::string &err); // err "wrong pin" etc.
      bool m4(const std::string &body, std::string &m5, std::string &err);
      bool m6(const std::string &body, HapPeer &peer, std::string &err);
  };
  class HapPairVerify {
  public:
      HapPairVerify(const HapIdentity &me, const HapPeer &peer);
      std::string m1();
      bool m2(const std::string &body, std::string &m3, std::string &err); // checks the TV's signature
      bool m4(const std::string &body, std::string &err);
      const uint8_t *shared() const;                                        // 32 bytes
  };
  class HapCipher {        // one direction pair of a connection
  public:
      HapCipher(const uint8_t *shared, const char *salt, const char *writeInfo, const char *readInfo);
      std::string seal(const std::string &plain);         // ≤1024-byte frames, counter++
      // Appends decrypted bytes to out; keeps any partial frame inside. False on a bad tag.
      bool open(const uint8_t *data, size_t n, std::string &out);
  };
  ```
  TLV types: method 0x00, identifier 0x01, salt 0x02, publicKey 0x03, proof 0x04, encryptedData 0x05, state 0x06, error 0x07, signature 0x0A. An error TLV of 0x02 (authentication) maps to `wrong pin`; any other error maps to `pairing failed <n>`.

- [ ] **Step 1: Write `make_hap_transcript.py`.** It plays the ACCESSORY side with fixed randomness (srptools 1.0.1 + `cryptography`), following pyatv's `hap_*` and HAP-python. Given the controller's fixed seed, ephemeral key and SRP `a`, it emits every message both ways (M1-M6 and verify M1-M4), the shared secret, and the control keys from `Control-Salt` / `Control-Write-Encryption-Key` / `Control-Read-Encryption-Key`.
- [ ] **Step 2: Write the failing tests:**
  - `test_tlv8_splits_and_joins_long_values` (a 384-byte value gives 255 + 129 items, decoded back whole);
  - `test_pair_setup_matches_transcript` (with `hapSetRandom` fixed; every message is byte-equal and the peer id/key come from M6);
  - `test_pair_setup_wrong_pin_error`;
  - `test_pair_setup_rejects_bad_m6_signature`;
  - `test_pair_verify_matches_transcript`;
  - `test_pair_verify_rejects_unknown_tv_key`;
  - `test_cipher_round_trip_1024_boundary` (1023, 1024 and 1025 bytes give 1, 1 and 2 frames);
  - `test_cipher_open_fed_byte_by_byte`;
  - `test_cipher_open_two_and_a_half_frames`;
  - `test_cipher_open_rejects_bad_tag`.
- [ ] **Step 3: Run to fail.** Expected: build error.
- [ ] **Step 4: Implement** per the spec's Protocol section, with pyatv as the reference for HKDF labels, nonces (`PS-Msg05`, `PS-Msg06`, `PV-Msg02`, `PV-Msg03`) and signed-material order.
- [ ] **Step 5: Run to pass.**
- [ ] **Step 6: Commit.** `git commit -m "feat(cast): HAP pair-setup, pair-verify and frame cipher"`

### Task 4: Binary plist codec

**Files:**
- Create: `lib/meatloaf/service/cast/cast_bplist.h`, `cast_bplist.cpp`
- Fixtures: `test/native/test_cast_hap/fixtures/tvos/*.bin` (already captured from the living room Apple TV on 2026-12-17)

**Interfaces:**
- Produces:
  ```cpp
  struct BValue {
      enum Type { Null, Bool, Int, Real, String, Data, Array, Dict } type = Null;
      bool b = false; int64_t i = 0; double r = 0; std::string s; // s holds String and Data bytes
      std::vector<BValue> arr; std::vector<std::pair<std::string, BValue>> dict;
      const BValue *get(const char *key) const;   // nullptr when absent or not a Dict
      // static constructors: BValue::str(), ::integer(), ::real(), ::boolean(), ::data(), ::array(), ::dictionary()
  };
  std::string bplistEncode(const BValue &v);
  bool bplistDecode(const std::string &in, BValue &out);   // false on any malformed input, never reads past in
  ```

- [ ] **Step 1: Write the failing tests:**
  - `test_bplist_round_trip_all_types` (including nested Data that holds a bplist, and a UTF-8 string);
  - `test_bplist_decodes_tv_setup_reply` (`resp_setup_session.bin`: `eventPort` 49172, `skipRecord` true);
  - `test_bplist_decodes_stream_reply` (`streamID` 1);
  - `test_bplist_decodes_nested_playbackinfo` (`event_playbackinfo_response.bin`: `params.data` decodes to `kind` = `response`, `info.playbackState` = `playing`, `info.duration.value` = 599999, `timescale` 1000);
  - `test_bplist_reencodes_insert_queue_item` (decode `req_insert_queue_item.bin`, re-encode, decode again, equal);
  - `test_bplist_rejects_truncated` (every prefix of a fixture returns false and does not crash; also run under `-fsanitize=address` if available).
- [ ] **Step 2: Run to fail.** Expected: build error.
- [ ] **Step 3: Implement.**
  - Encoder: a `bplist00` header, objects, an offset table and a trailer, with object refs sized to the count. ASCII strings as 0x5n; anything else as UTF-16BE 0x6n.
  - Decoder: bounds-checked, with a recursion depth limit of 16.
- [ ] **Step 4: Run to pass.**
- [ ] **Step 5: Commit.** `git commit -m "feat(cast): binary plist codec"`

### Task 5: tvOS playback messages

**Files:**
- Create: `lib/meatloaf/service/cast/cast_airplay2_proto.h`, `cast_airplay2_proto.cpp`

**Interfaces:**
- Consumes: `BValue` and `bplistEncode`/`bplistDecode` (Task 4).
- Produces:
  ```cpp
  std::string airplay2Request(const std::string &method, const std::string &uri, const char *proto /*"RTSP/1.0"|"HTTP/1.1"*/,
                              int cseq, const std::vector<std::pair<std::string,std::string>> &headers,
                              const std::string &body, const std::string &content_type);
  std::string airplay2SetupSessionBody(const std::string &mac, const std::string &session_uuid, uint16_t timing_port);
  std::string airplay2SetupStreamBody(const std::string &channel_uuid, const std::string &client_uuid);
  std::string airplay2Command(const BValue &data);        // {params:{data:<bplist>}}
  BValue airplay2InsertItem(const std::string &url, const std::string &item_uuid);
  BValue airplay2SetRate(double rate);
  BValue airplay2PlaybackInfoRequest(int64_t message_id);
  BValue airplay2ActionAtItemEnd();
  // Event channel: pull complete requests out of buf (removes them); each gets a 200 reply echoing CSeq
  bool airplay2NextEvent(std::string &buf, std::string &body, std::string &reply);
  struct Airplay2Event { enum Kind { None, State, InfoResponse, Error } kind = None;
                         std::string state; int64_t message_id = 0; CastStatus status; std::string error; };
  Airplay2Event airplay2ParseEvent(const std::string &body);
  bool airplay2IsHls(const std::string &url);
  std::string airplay2StartFailure(const std::string &url); // "apple tv did not start this link" [+ mp4 hint]
  ```
  Status mapping: CMTime is `value / timescale`, valid only when the flags bit 0 is set. `playing`/`paused` map to Playing/Paused, `loading` and a missing state to Buffering, `stopped` to Idle. Position and duration are whole seconds (`airplaySeconds()` from `cast_airplay_proto.h`).

- [ ] **Step 1: Write the failing tests:**
  - `test_setup_session_body_has_required_keys` (`timingProtocol` = `NTP`, `timingPort` set, plus the keys in `req_setup_session.bin`, with a Meatloaf `name`/`model`);
  - `test_setup_stream_body_matches_capture_shape` (`type` 130, `controlType` 1, `clientTypeUUID` = `A6B27562-B43A-4F2D-B75F-82391E250194`);
  - `test_insert_item_keys` (`type` = `insertPlayQueueItem`, `item.mediaType` = `file`, `item.Content-Location` = url);
  - `test_event_state_fixtures` (loading, playing, paused);
  - `test_event_info_response_status` (Playing, duration 599, position 0);
  - `test_event_split_across_reads_and_two_in_one` (the reply echoes the CSeq once per request);
  - `test_hls_detection_case_and_query` (`a.M3U8?token=1` is HLS, `a.mp4` is not);
  - `test_start_failure_text` (exact strings from Global Constraints).
- [ ] **Step 2: Run to fail.** Expected: build error.
- [ ] **Step 3: Implement**, following node-appletv-remote `src/airplay-playback.ts` and `src/raop/airplay2.ts` for keys and headers. Name the MIT origin in the file comment.
- [ ] **Step 4: Run to pass.**
- [ ] **Step 5: Commit.** `git commit -m "feat(cast): tvOS AirPlay queue playback messages"`

### Task 6: Pairing store, the `pair` verb, and its dispatch

**Files:**
- Create: `lib/meatloaf/service/cast/cast_airplay2_store.h`, `cast_airplay2_store.cpp`. The JSON half is pure; the file half is `#ifndef TEST_NATIVE`.
- Modify: `cast_command.h/.cpp` (`CastVerb::Pair` at the end of the enum; parse `pair` and `pair <digits>`), `cast_driver.h` (`virtual CastResult pair(const std::string &pin) { return CastResult::Fail("not supported"); }`), `cast_stream.cpp` (dispatch), `test/native/test_cast/test_cast.cpp`, and `test/native/test_cast/engine_sources.cpp` (add the store's pure half).

**Interfaces:**
- Consumes: `HapIdentity`, `HapPeer` (Task 3); `hapRandom`/`hapEd25519Public` (Task 1).
- Produces:
  ```cpp
  struct Airplay2Store { HapIdentity me; std::map<std::string, HapPeer> tvs; bool have_me = false; };
  bool airplay2StoreParse(const std::string &json, Airplay2Store &out);   // false = unusable; never aborts
  std::string airplay2StoreDump(const Airplay2Store &s);
  // Device: load (Retry when flash or memory is not ready, Missing, Ok), save, make identity on first need
  enum class Airplay2Load { Ok, Missing, Retry };
  Airplay2Load airplay2StoreLoad(Airplay2Store &out);
  bool airplay2StoreSave(const Airplay2Store &s);
  ```
  `CastCommand` for `pair` carries `arg` = the PIN or empty. A non-digit, or a PIN that is not 4 characters, sets `err = "bad pin"`.

- [ ] **Step 1: Write the failing tests:**
  - In `test_cast`: `test_parse_pair_without_pin`, `test_parse_pair_keeps_leading_zero` (`0123`), `test_parse_pair_rejects_non_digit` (`12a4` gives `bad pin`), `test_parse_pair_rejects_wrong_length`, `test_stream_pair_default_not_supported`.
  - In `test_cast_hap`: `test_store_round_trip`, `test_store_rejects_wrong_shapes` (each of: `"x"`, `42`, `{"me":3}`, `{"me":{"seed":"00"}}`, `{"tvs":[]}` returns false without aborting), `test_store_keeps_unknown_tvs_entries_valid`.
- [ ] **Step 2: Run both suites to fail.**
  `pio test -e native -f native/test_cast -f native/test_cast_hap > /tmp/claude-501/hap.log 2>&1`
  Expected: build errors.
- [ ] **Step 3: Implement.**
  - The store uses `nlohmann::json::parse(..., nullptr, false)` and checks `is_discarded()`, and every field with `json_str`-style type checks. Keys are hex.
  - The file half follows `cast_adb_key.cpp`'s `fsFlash` pattern, at `/.sys/airplay.json`.
  - A load failure from lack of memory is `Retry`, never treated as missing.
- [ ] **Step 4: Run both suites to pass.** Expected: `test_cast` existing 142 cases plus the new ones, and `test_cast_hap` all PASS.
- [ ] **Step 5: Commit.** `git commit -m "feat(cast): pair verb and AirPlay 2 pairing store"`

### Task 7: `AirPlay2MSession` and `AppleTvOsDriver` on the device

**Files:**
- Create: `lib/meatloaf/service/cast/cast_airplay2.h`, `cast_airplay2.cpp`
- Modify: `lib/meatloaf/service/cast.cpp` (record TXT `deviceid` into `CastDevice::id` for AppleTV), `cast_airplay.cpp` `makeAppleTvDriver()` (route by model), `cast_drivers.h` (protocol notes)

**Interfaces:**
- Consumes: everything from Tasks 1-6. From the existing code it uses `TCPMSession`/`MeatSocket`, the `MSession::hold`/`unhold`, `SessionBroker::obtain<T>()` and the lock + absolute-deadline pattern of `AirPlayMSession`.
- Produces:
  - `class AirPlay2MSession : public TCPMSession`, scheme `airplay2`, port 7000, `keep_alive_interval = 1000`. It provides:
    - `startPin(deadline)`, `finishPair(pin, deadline) -> CastResult`;
    - `play(url, deadline) -> CastResult`, `setRate(double, deadline)`, `info(CastStatus&, deadline)`, `stop()`;
    - `keep_alive()`: heartbeat `/feedback` every 2 s while playing, then drain and answer the event connection under a zero-wait lock, with no crypto beyond `HapCipher`.
  - `class AppleTvOsDriver : public CastDriver` implements:
    - `play`, `pause`/`resume` (rate 0/1), `stop`, `status` and `pair`;
    - `seekTo`/`seekBy`/`fastForward`/`rewind`, which return `seek not supported on this apple tv`.
  - `bool appleTvIsTvos(const std::string &model)`: true for `AppleTV5,*` and later.

- [ ] **Step 1:** Add `appleTvIsTvos` to `cast_airplay_proto.cpp` with a native test in `test_cast`:
  - `AppleTV3,2` → false;
  - `AppleTV5,3`, `AppleTV11,1` and `AppleTV14,1` → true;
  - `""` → false;
  - `AppleTV10,x` → true (numeric, not lexical, compare).

  Run to fail, implement, run to pass.
- [ ] **Step 2: Implement the session per the spec's "What the user sees", "Protocol", "Session lifetime" and "Bounds".**
  - **Unpaired TV:** `play` runs `startPin` and answers the PIN message. The held connection lives 60 s inside the session with `hold()`, so `pair` works from a reopened channel.
  - **`pair <pin>`:** runs `finishPair` on the held connection, saves with `airplay2StoreSave` and answers `paired`.
  - **`pair` with no PIN:** starts a new PIN.
  - **A failed pair-verify:** drop that TV from the store, save, and start a new PIN.
  - **Timing:** a minimal UDP NTP responder on an ephemeral port, as node-appletv-remote `openTiming`. If a hardware run shows the TV never sends to it, keep it anyway (the setup body advertises it) and ledger the finding.
  - **Startup:** wait for an event `State` of playing/paused, or an `InfoResponse` with Playing/Paused, within 12 s. Otherwise close and answer `airplay2StartFailure(url)`.
  - **Images:** try `PUT /photo` on the verified connection. If it is refused, answer `not supported on this apple tv`.
- [ ] **Step 3: Discovery and routing.**
  - In `cast.cpp` the AppleTV branch also sets `d.id = mdnsTxt(r, "deviceid")`. The store is keyed by it.
  - `makeAppleTvDriver(dev)` returns `AppleTvOsDriver` when `appleTvIsTvos(dev.model)`, otherwise `AirPlayDriver`.
  - For an empty model: when `AirPlayDriver` gets 401/403/470, it creates an `AppleTvOsDriver` for the same device and forwards every later call to it, including this one (the spec's "switches to the tvOS path").
- [ ] **Step 4: Builds.** Delete `.pio/build/<env>/CMakeCache.txt` for each env (a new component was added), then build:
  ```
  PATH=~/.platformio/penv/bin:$PATH pio run -e fujiloaf-rev0 > /tmp/claude-501/b1.log 2>&1
  PATH=~/.platformio/penv/bin:$PATH pio run -e lolin-d32-pro > /tmp/claude-501/b2.log 2>&1
  PATH=~/.platformio/penv/bin:$PATH pio run -e esp32-s3-devkitc-1 > /tmp/claude-501/b3.log 2>&1
  ```
  Expected: `SUCCESS` in each. Then build `fujiloaf-rev0` once more with `-D DISABLE_AIRPLAY2` added to its env (locally, not committed) and confirm it links and that `.flash.text` drops back to within 1 KB of the pre-feature size. Record both figures. Record `.flash.text` (`xtensa-esp32-elf-size -A .pio/build/<env>/firmware.elf`) against the 3,342,304 window for the two ESP32 boards. Also verify that the Task 1-6 native suites still pass.
- [ ] **Step 5: Commit.** `git commit -m "feat(cast): tvOS Apple TV driver over AirPlay 2"`

### Task 8: Hardware verification and documentation

**Files:**
- Modify: `docs/cast-appletv.md` (pairing, the Allow Access setting "Anyone on the Same Network", HLS vs MP4, the refused commands), root `AGENTS.md` (an Important Notes bullet covering the tvOS route, the measured MP4 limit, `/.sys/airplay.json`, srptools 1.0.1 and the bounds), `lib/meatloaf/AGENTS.md` (file map)

- [ ] **Step 1:** Flash fujiloaf-rev0. Stop the serial capture first and ask before touching a port the user's monitor holds.
- [ ] **Step 2:** On the living room Apple TV (192.168.1.132), from the console on device 30. **The user reads the PIN.** Record each answer and the serial log:
  1. `open 2 cast://living room` (the discovered name), then `write 2 play https://devstreaming-cdn.apple.com/videos/streaming/examples/img_bipbop_adv_example_fmp4/master.m3u8`. Expect `pair with the pin shown on the tv`.
  2. `close 2`, reopen, then `write 2 pair <pin>`. Expect `paired`.
  3. `play` the same link. Expect `playing`, and the user sees bip-bop.
  4. `pause`, status `paused`; `resume`; then `seek 60`, which answers `seek not supported on this apple tv`.
  5. `close 2`, wait 60 s; the video keeps playing (ask the user). Reopen; status still reports `playing`.
  6. `stop`.
  7. Play `https://commondatastorage.googleapis.com/gtv-videos-bucket/sample/BigBuckBunny.mp4`. Expect the mp4 failure text within 20 s.
     - Note 2026-12-19: this link is dead (it answers 403 to everyone), and MP4 does play on this TV; test with another mp4 link and expect `playing`.
  8. Reboot the board and play bip-bop with no PIN.
  9. The user removes the pairing on the TV (Settings → AirPlay and HomeKit → … or a reset of the TV's AirPlay pairing). The next play asks for a PIN.
  10. Apple TV 3 regression: the 2026-12-07 sequence (play mp4, pause, resume, seek, stop).

  Record internal heap low (`meminfo`) with a session up.
- [ ] **Step 3:** Write the docs, with the hardware results and the measured sizes.
- [ ] **Step 4: Commit.** `git add docs/cast-appletv.md AGENTS.md lib/meatloaf/AGENTS.md && git commit -m "docs(cast): tvOS Apple TV support"`
