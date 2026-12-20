# YouTube and Seek on tvOS Apple TVs Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** `play <YouTube link>` opens the video in the TV's own YouTube app on an Apple TV HD or 4K, with real status and controls, and `seek`/`ff`/`rew` work there for every link.

**Architecture:** A one-shot Companion connection wakes the TV and opens the link. A second AirPlay connection, set up for remote control only, carries MRP: state, time and title in, pause/play/stop/seek out. Message code is pure and natively tested; the connections live in one new file; `AppleTvOsDriver` picks the route.

**Tech Stack:** C++ on ESP-IDF 5.5 (PlatformIO), the existing HAP code (`cast_hap*`, Monocypher), Unity native tests.

**Spec:** `docs/superpowers/specs/2026-12-19-cast-appletv-youtube-design.md`. Measurements: `docs/superpowers/findings/2026-12-19-youtube-on-apple-tv-findings.md`.

## Global Constraints

- Exact user texts: `pick a profile on the tv`, `no status from the tv`, `youtube app not installed`, `apple tv did not open this link`, `nothing playing`, `cannot seek this stream`.
- Bounds: the whole YouTube `play` 15 s; launch retried each second for up to 6 s; other commands 5 s; "nobody picked a profile" 5 minutes; an old video ignored for up to 5 s.
- App ids: `com.google.ios.youtube`, `com.apple.TVAirPlay`. Link sent to the TV: `youtube://www.youtube.com/watch?v=<id>`.
- Everything from the network is untrusted: every length, count and nesting level is checked before use. Nesting at most 16 levels; a receive buffer at most 64 KB, then the connection is closed.
- No pairing or pair-verify on the broker task. One recursive mutex per session, absolute deadlines.
- No new Kconfig or gate: every new `.h`/`.cpp` is wrapped whole in `#if !defined(DISABLE_CAST) && !defined(DISABLE_AIRPLAY2) && !defined(MIN_CONFIG) // MEATLOAF-GATE`, after the GPL v3 header (2026). Files derived from pyatv name it (MIT) below the header.
- ESP-IDF is `-fno-exceptions`: `new (std::nothrow)` and a check; no `std::stoi`.
- Meatloaf never answers the TV's "Open in YouTube?" prompt and never picks a profile.
- At least 20 KB of internal RAM free on lolin-d32-pro with a video and MRP open.
- Never stage `include/version.h`. Commits carry no AI attribution.
- Builds: check `pgrep -fl "bin/[p]io (run|test)"` first, use `PATH=~/.platformio/penv/bin:$PATH pio`, output to a file. A new source file needs `.pio/build/<env>/CMakeCache.txt` deleted. Stop the serial capture before flashing and when done. Never run `test_hdd_read`.
- Native run for this plan: `pio test -e native -f native/test_cast_appletv`.
- Console tests use device 30: `use 30`, `open 2 "cast://living room"`, `write 2 <command>0x0D`, `read 2`.

## Review Focus

1. **Connecting to a TV that has been playing for a while**: the position in the first burst is old and must be moved on to now. Pinned in Task 3 with the captured burst.
2. **An app that is not ours is playing** (Netflix): `seek` must not move it, and it must not show up as the YouTube video. Pinned in Tasks 4 and 6.
3. **A YouTube title with quotes, control characters or over 88 characters, or emoji**: still one `INPUT#` line. `castFormatStatus` does it; pinned for a YouTube status in Task 4.
4. **A channel opened for one command and closed** after a YouTube play: the next `pause` or status must still go to YouTube. Pinned in Task 4 (pure) and checked in Task 5.
5. **Frames cut anywhere or glued together**: never read twice, never read past the end. Pinned in Tasks 1 and 3.

---

### Task 1: OPACK and Companion messages

**Files:**
- Create: `lib/meatloaf/service/cast/cast_opack.h/.cpp`, `cast_companion_proto.h/.cpp`
- Create: `test/native/test_cast_appletv/test_cast_appletv.cpp`, `engine_sources.cpp` (include Monocypher as `test_cast_hap/engine_sources.cpp` does, then `cast_hap_crypto.cpp`, `cast_bplist.cpp`, and the new files as they appear). `fixtures/` already exists.

**Interfaces:**
- Consumes: `BValue` (`cast_bplist.h`), `hapSeal`, `hapOpen`, `hapCounterNonce`, `hapHkdfSha512` (`cast_hap_crypto.h`).
- Produces:

```cpp
// cast_opack.h. Types used: Null, Bool, Int (unsigned), Real, String, Data, Array, Dict.
std::string opackEncode(const BValue &v);              // never emits back-references
bool opackDecode(const std::string &in, BValue &out);  // resolves them; false on malformed or trailing bytes

// cast_companion_proto.h
enum class CompanionFrame : uint8_t { PVStart = 5, PVNext = 6, Opack = 8 };

class CompanionCodec {  // framing: [type][len BE24][payload]; encrypted: payload + 16-byte tag, header as AAD
public:
    void enableEncryption(const uint8_t shared[32]);   // HKDF salt "", infos "ClientEncrypt-main" (write), "ServerEncrypt-main" (read)
    std::string seal(CompanionFrame type, const std::string &payload);
    bool feed(const uint8_t *p, size_t n);             // false: over 64 KB buffered, or failed before
    enum class Next { None, Frame, Failed };
    Next next(uint8_t &type, std::string &payload);    // Failed on a bad tag and from then on
};

std::string companionPairVerify(const std::string &tlv, bool first);  // {"_pd":tlv} and, when first, "_auTy":4
bool companionPairingData(const std::string &payload, std::string &tlv);
std::string companionRequest(const char *name, const BValue &content, int64_t xid);  // {"_i","_t":2,"_c","_x"}
// Reply to xid: true when payload is that reply; err = its "_em" or "".
bool companionReply(const std::string &payload, int64_t xid, BValue &content, std::string &err);
BValue companionSystemInfo(const std::string &client_id, const std::string &mac);
BValue companionSessionStart(uint32_t sid);            // {"_srvT":"com.apple.tvremoteservices","_sid":sid}
BValue companionWake();                                // {"_hBtS":2,"_hidC":13}, sent as "_hidC"
BValue companionLaunch(const std::string &url);        // {"_urlS":url}, sent as "_launchApp"
bool companionHasApp(const BValue &apps, const char *bundle_id); // reply to "FetchLaunchableApplicationsEvent": {bundle: name}
```

- `companionSystemInfo` content: `_bf` 0, `_cf` 512, `_clFl` 128, `_i` the MAC without colons in lower case, `_idsID` the client id as Data, `_pubID` the MAC, `_sf` 256, `_sv` "170.18", `model` "iPhone10,6", `name` "Meatloaf".
- OPACK tags: `01` true, `02` false, `04` null, `05` UUID (16 bytes, decode to Data), `06` date (8 bytes, decode to Int), `08`-`2F` small int (value+8), `30`/`31`/`32`/`33` 1/2/4/8-byte LE int, `35` float, `36` double, `40`-`60` string, `61`-`64` string with 1-4 byte LE length, `70`-`90` data, `91`-`94` data with 1/2/4/8-byte LE length, `D0`+n array and `E0`+n dict (n = 15: ended by `03`), `A0`-`C0` reference 0-32, `C1`-`C4` reference with 1/2/4/8-byte LE index. An object is added to the reference list when first decoded and its encoding is longer than one byte, containers after their contents, duplicates not at all.

- [ ] **Step 1: Write the failing tests**
  - `test_opack_encode_vectors`: `{"_i":"_hidC","_t":2,"_c":{"_hBtS":2,"_hidC":13},"_x":4660}` encodes to `E4 42 5F69 45 5F68696443 42 5F74 0A 42 5F63 E2 45 5F68427453 0A 45 5F68696443 15 42 5F78 31 3412`; 33 `a` starts `61 21`; 33 data bytes start `91 21`.
  - `test_opack_decode_references`: pyatv's form of the same dict, `e4425f69455f68696443425f740a425f63e2455f684274530aa115425f78313412`, gives `_c._hidC == 13`; `d443616263a0312c01a1` gives `["abc","abc",300,300]`.
  - `test_opack_rejects_bad_input`: every prefix of both vectors, a reference past the list, 17 nested arrays, a 4 GB string length, trailing bytes. All false.
  - `test_opack_endless_containers`: a 16-entry array and dict round-trip through the `03` end.
  - `test_companion_codec_split_and_merged`: two sealed frames fed one byte at a time, then as one piece, give the same two payloads in order.
  - `test_companion_codec_bad_tag_stays_failed`, `test_companion_codec_buffer_cap`.
  - `test_companion_reply_matching`: another xid and an event (`_t` 1) are not the reply; `_em` `Open URL failed` is returned in `err`.
  - `test_companion_has_app`: present and absent.
  For the codec tests derive the peer's side with the two infos swapped.
- [ ] **Step 2: Run them.** Expected: the suite fails to build, `cast_opack.h` not found.
- [ ] **Step 3: Implement both units** to the signatures above. Decoder: one cursor, `remaining` checked before each read, depth limit 16, at most 4096 values.
- [ ] **Step 4: Run.** Expected: all pass.
- [ ] **Step 5: Commit** `feat(cast): OPACK and Companion messages for tvOS`, with the fixtures and the test suite.

### Task 2: Open a YouTube link on the real TV (the risk comes first)

**Files:**
- Create: `lib/meatloaf/service/cast/cast_airplay2_remote.h/.cpp`
- Modify: `cast_airplay2.h/.cpp` (store lookup shared; `AppleTvOsDriver::play` YouTube branch), `lib/meatloaf/service/cast.cpp` + `cast_driver.h` (port lookup)

**Interfaces:**
- Consumes: Task 1; `HapPairVerify`, `MeatSocket`.
- Produces:

```cpp
// cast_driver.h, defined in cast.cpp. mDNS PTR search, 1.5 s, results matched by IPv4; 0 = not found.
uint16_t castFindServicePort(const char *service, const std::string &ip, uint32_t wait_ms);
// cast_airplay2.h: the stored pairing of a TV, for the other connections to it.
enum class Airplay2Pairing { Found, None, NotReady };
Airplay2Pairing airplay2FindPairing(const CastDevice &dev, HapIdentity &me, HapPeer &peer);

// cast_airplay2_remote.h
class CompanionLink {   // one command's worth; lives on the calling task
public:
    CompanionLink(std::string ip, uint16_t port);
    bool open(const HapIdentity &me, const HapPeer &peer, std::string &err, int64_t deadline_ms); // connect, verify, _systemInfo, _sessionStart
    bool request(const char *name, const BValue &content, BValue &reply, std::string &err, int64_t deadline_ms);
    CastResult openYouTube(const std::string &id, int64_t deadline_ms); // wake, launch with retries, app list on failure
};
```

- [ ] **Step 1: Implement `castFindServicePort`** the way `CASTMSession::discover` runs its searches (async search through `MDNSMSession`, results freed, search deleted). Service `_companion-link`.
- [ ] **Step 2: Implement `CompanionLink`.** Reads are non-blocking with the deadline tested at the top of each loop, as in `AirPlay2MSession::receive`. `openYouTube`: send `_hidC` wake, then `_launchApp`; on an error answer wait 1 s and retry until 6 s are up; then `FetchLaunchableApplicationsEvent` chooses `youtube app not installed` or `apple tv did not open this link`. Log every step with `Debug_printv("companion %s: ...")`, never keys.
- [ ] **Step 3: YouTube branch in `play`.** 15 s deadline. No stored pairing: `sess_->startPin()` as an ordinary link does. Otherwise end our own playback (`sess_->stop`), find the port (kept per IP in a static map; looked up again once when the connect fails), open the link. No port found: `apple tv did not open this link`, with the reason in the log. An error from pair-verify that means "not paired" answers the error and keeps the stored pairing.
- [ ] **Step 4: Build `lolin-d32-pro` and flash.** Expected: links; boots to the console.
- [ ] **Step 5: GATE, on the TV.** `write 2 play https://www.youtube.com/watch?v=aqz-KE-bpKQ0x0D` with the TV asleep. Expected in the log: pair-verify ok with **Meatloaf's own pairing**, launch accepted. Record the time taken. **If pair-verify or the launch is refused because of the pairing, stop the plan and go back to the user**: the design then needs a second PIN.
- [ ] **Step 6: Check the two failures** that need nobody at the TV: a made-up app id in a debug build gives `youtube app not installed` (revert it), and a wrong port is looked up again.
- [ ] **Step 7: Commit** `feat(cast): open YouTube links in the Apple TV's YouTube app`.

### Task 3: MRP messages and the now-playing model

**Files:**
- Create: `lib/meatloaf/service/cast/cast_mrp_proto.h/.cpp`
- Modify: `cast_airplay2_proto.h/.cpp` (two SETUP bodies), the test suite

**Interfaces:**
- Consumes: `BValue`, `bplistEncode/Decode`.
- Produces:

```cpp
// cast_airplay2_proto.h
std::string airplay2SetupRemoteBody(const std::string &mac, const std::string &session_uuid); // isRemoteControlOnly true, timingProtocol "None"
std::string airplay2SetupDataStreamBody(const std::string &channel_uuid, const std::string &client_uuid, int64_t seed);
    // type 130, controlType 2, wantsDedicatedSocket true, clientTypeUUID 1910A70F-DBC0-4242-AF95-115DB30604E1

// cast_mrp_proto.h
// Data-channel frame: [size BE32 incl. the 32-byte header]["sync"|"rply" + 8 zero][command 4][seqno BE64][0 x4][bplist]
std::string mrpFrame(const std::string &protobuf, uint64_t seqno);     // "sync", "comm", {params:{data:<varint length + protobuf>}}
std::string mrpFrameReply(uint64_t seqno);                             // "rply", command zero, no payload
enum class MrpNext { None, Frame, Failed };
// Takes one frame off buf. messages = its protobuf messages; reply_to set when it was a "sync".
MrpNext mrpNextFrame(std::string &buf, std::vector<std::string> &messages, bool &is_sync, uint64_t &seqno);

std::string mrpDeviceInfo(const std::string &client_id, const std::string &id);
std::string mrpConnected();                                            // type 38, field 42 {1: 2}
std::string mrpUpdatesConfig(const std::string &id);                   // type 16, field 21: all five updates false
enum class MrpCommand { Play = 1, Pause = 2, Stop = 4, SeekTo = 45 };
std::string mrpCommand(MrpCommand c, const std::string &id, double position = -1); // type 1, field 6 {1: c, 2: {9: position}}

struct MrpPlaying {
    std::string app, title;
    CastState state = CastState::Idle;
    double position = -1, duration = -1;   // -1 unknown; duration 0 or infinite = live
    bool hasItem() const { return !title.empty() || duration > 0; }
};
class MrpModel {
public:
    struct Result { bool got = false; int error = 0; };                // command answers: sendError or handlerReturnStatus, 0 = ok
    void message(const std::string &protobuf, int64_t now_ms);
    MrpPlaying playing(int64_t now_ms) const;                          // the active app's active player
    MrpPlaying app(const char *bundle_id, int64_t now_ms) const;       // that app's active player
    bool takeResult(const std::string &id, Result &r);
};
```

- Wire facts. Message: 1 type, 2 identifier, 85 unique identifier. SET_STATE (type 4, field 9): 3 queue {1 location, 2 items {1 identifier, 2 metadata}}, 6 state (1 playing, 2 paused, 3 stopped, 4 interrupted, 5 seeking), 9 player path. UPDATE_CONTENT_ITEM (type 56, field 60): 1 items, 2 player path. SET_NOW_PLAYING_CLIENT (46, field 50): 1 client. SET_NOW_PLAYING_PLAYER (47, field 51): 1 player path. REMOVE_CLIENT (53, field 57): 1 client. REMOVE_PLAYER (54, field 58): 1 player path. Player path: 2 client {2 bundle id}, 3 player {1 identifier}. Metadata: 1 title, 14 duration (f64), 35 elapsedTime (f64), 39 playbackRate (f32), 74 elapsedTimeTimestamp (f64). ORIGIN_CLIENT_PROPERTIES (105, field 87): 1 lastPlayingTimestamp (f64). PLAYER_CLIENT_PROPERTIES (104, field 86): 2 lastPlayingTimestamp. SEND_COMMAND_RESULT (2, field 7): 1 sendError, 2 handlerReturnStatus. Device info (15, field 20): as pyatv `messages.device_information`, with name `Meatloaf`. Any other type or field is skipped. A `data` blob whose first byte is `08` is one message with no length prefix.
- The TV's clock: every accepted timestamp T (74, 87.1, 86.2, and SET_STATE field 11 playbackStateTimestamp) arriving at local time L says the TV's time is at least T. Keep the largest `T - L`; ignore T below 0. Position = elapsed + rate x (tv_now - timestamp) while playing, at least elapsed, at most the duration when there is one.
- At most 16 players and 16 items each; the oldest goes. An update merges into the item with the same identifier; a new queue replaces the items. State from rate: rate 0 while the state says playing stays playing (as pyatv).

- [ ] **Step 1: Write the failing tests**, loading `fixtures/mrp_<name>.bin` (varint-length-prefixed messages; a helper splits them with the same routine `mrpNextFrame` uses)
  - `test_mrp_connect_to_a_playing_tv`: `connect_playing` at local 1000 ms: app `com.apple.TVAirPlay`, playing, duration 600, position 10.5 ± 0.1; at 6000 ms, 15.5 ± 0.1.
  - `test_mrp_youtube_seen_behind_airplay`: same burst, `app("com.google.ios.youtube")` is paused, `hasItem()` false.
  - `test_mrp_pause_play_seek`: then `paused` gives paused, 13.6 ± 0.1, and the same 10 s later; `playing` gives playing from 14.2; `seek120` gives 120.5.
  - `test_mrp_command_result`: `result_pause` is taken by its identifier with error 0; an unknown identifier is not.
  - `test_mrp_removed_client_is_idle`, `test_mrp_live_stream_has_no_duration` (hand-built messages).
  - `test_mrp_builders_wire_bytes`: `mrpConnected()` ends `D2 02 02 08 02`; seek to 120 contains `32 0D 08 2D 12 09 49 00 00 00 00 00 00 5E 40`; pause contains `32 02 08 02`.
  - `test_mrp_frames_split_and_merged`, `test_mrp_frame_too_big_fails` (size over 64 KB or under 32).
  - `test_mrp_survives_damage`: every prefix of `connect_playing`, and each byte of it flipped in turn, never crashes and never reads outside (build the suite's own run with `-fsanitize=address` once by hand with clang and note the result).
  - `test_setup_remote_bodies`: the decoded plists hold the values above.
- [ ] **Step 2: Run.** Expected: build fails, `cast_mrp_proto.h` not found.
- [ ] **Step 3: Implement.** One small reader `struct Pb { const uint8_t *p; size_t n; bool next(uint32_t &field, int &wire); ... }` over a byte range; nested messages are sub-ranges, so nothing recurses on input.
- [ ] **Step 4: Run.** Expected: all pass.
- [ ] **Step 5: Commit** `feat(cast): MRP messages and now-playing model`.

### Task 4: What to report and where to seek (pure rules)

**Files:**
- Modify: `cast_mrp_proto.h/.cpp`, the test suite

**Interfaces:**
- Produces:

```cpp
// One per TV; outlives the channel.
class YouTubeWatch {
public:
    void begin(const MrpPlaying &before, int64_t now_ms);  // the link was accepted
    void end();                                            // stop, or an ordinary link
    bool active() const;
    // p = the YouTube app's state, or nullptr when there is no MRP connection.
    CastStatus status(const MrpPlaying *p, int64_t now_ms);
};
// Absolute target in seconds, -1 when it cannot be seeked (err set).
// relative: offset is added to the position. mine = the app our link plays in.
int32_t mrpSeekTarget(const MrpPlaying &p, const char *mine, int32_t offset, bool relative, std::string &err);
```

- [ ] **Step 1: Write the failing tests**
  - `test_watch_waits_for_a_profile`: idle for 60 s: buffering, source `pick a profile on the tv`, no times; at 300 s idle and `active()` false.
  - `test_watch_reports_the_video`: title, time, paused; then stopped or no item: idle, `active()` still true (the user may start it again).
  - `test_watch_ignores_the_old_video`: `before` playing "Old" at 100 s; the same at 101 s is buffering; title "New", or "Old" at 2 s, is reported; at 5 s the old one is reported after all.
  - `test_watch_without_mrp`: buffering, `no status from the tv`.
  - `test_watch_title_is_one_line`: a title with `"`, CR and 100 characters of emoji: `castFormatStatus` gives at most 88 bytes with one CR.
  - `test_seek_target`: absolute 300; `-50` from 20 gives 0; past the end gives the duration; duration unknown, 0 or infinite gives `cannot seek this stream`; idle, or another app (`com.netflix.Netflix`), gives `nothing playing`.
- [ ] **Step 2: Run.** Expected: build fails, `YouTubeWatch` not declared.
- [ ] **Step 3: Implement.** Link `cast_command.cpp` into the suite for `castFormatStatus`.
- [ ] **Step 4: Run.** Expected: all pass.
- [ ] **Step 5: Commit** `feat(cast): YouTube status and seek rules for tvOS`.

### Task 5: MRP connection, YouTube status and controls

**Files:**
- Modify: `cast_airplay2.h/.cpp`, `cast_airplay2_remote.h/.cpp`

**Interfaces:**
- Consumes: Tasks 2-4.
- Produces:

```cpp
// Broker session, scheme "airplay2mrp", same host and port as AirPlay2MSession but its own connection.
class AirPlay2RemoteSession : public AirPlay2MSession {
public:
    static std::string getScheme() { return "airplay2mrp"; }
    CastResult openRemote(int64_t deadline_ms);            // no-op when open; never starts a PIN: "pair with the pin shown on the tv" comes from play only
    CastResult command(MrpCommand c, double position, int64_t deadline_ms); // waits for the answer
    MrpPlaying playing(int64_t deadline_ms);
    MrpPlaying app(const char *bundle_id, int64_t deadline_ms);
    bool keep_alive() override;                            // zero-wait lock: drain, answer "sync", /feedback
};
```

- `AirPlay2MSession` changes: the members and helpers the subclass needs become `protected`; `closeAll()` becomes `virtual`; `verify()` keeps the shared secret in a `protected` 32-byte member that `closeAll()` wipes. Its behaviour does not change. The constructor takes the scheme for `key`, which must be spelled as `SessionBroker::obtain()` spells it. A virtual call from the base destructor does not reach the subclass: the subclass destructor closes its own socket.
- Open sequence: connect, pair-verify, SETUP (`airplay2SetupRemoteBody`) -> `eventPort`, event connection, RECORD, SETUP (`airplay2SetupDataStreamBody`, seed random, at least 0 and under 2^63) -> `streams[0].dataPort`, data connection with `HapCipher(shared, "DataStream-Salt<seed>", "DataStream-Output-Encryption-Key", "DataStream-Input-Encryption-Key")`, device info (wait for the answer), connected, updates config (wait for the answer). First seqno random in 0x100000000-0x1FFFFFFFF, the same for every frame, as pyatv does.
- A lost remote connection is reopened once by the next command, never by `keep_alive()`.

- [ ] **Step 1: Implement the session**, draining the data channel with the pattern of `pumpEvents()` (16 reads at most per pass, 64 KB cap).
- [ ] **Step 2: Wire the driver.** A static table, under a mutex and keyed by IP, holds one `YouTubeWatch` per TV (at most 8).
  - `play` YouTube: open MRP before the launch (a failure is logged, not fatal), take `app(youtube)` as `before`, launch, `begin`.
  - `play` ordinary link or image: `end()` first. If the watch was active, send Pause to the YouTube app only when the new link fails to start by itself over it; check that in Step 5 and leave it out when it is not needed.
  - While `active()`: `status`, `pause`, `resume` go to MRP. `stop` sends Stop, and Pause when the state still reads playing after 1 s, then `end()`.
  - The driver holds the remote session for its own life and lets go in its destructor, as it does `sess_`.
- [ ] **Step 3: Run the native suites** `test_cast_appletv`, `test_cast_hap`, `test_cast`. Expected: all pass, none skipped.
- [ ] **Step 4: Build and flash lolin-d32-pro. Regression first:** Apple's bip-bop HLS link plays, status shows the time, pause, resume, stop, replace one link by another, as before this task.
- [ ] **Step 5: On the TV, with the user there** (they pick the profile): TV asleep; YouTube closed; a video already playing; then an ordinary link over a playing YouTube video. For each, note the status lines from launch to playing. Then pause, resume, stop, and the same from a channel opened for that one command. Capture the MRP messages of a playing YouTube video as `fixtures/mrp_youtube_playing.bin` (log them as hex in a debug build) and add `test_mrp_youtube_playing` with its title and duration.
- [ ] **Step 6: Commit** `feat(cast): YouTube status and controls on tvOS`.

### Task 6: Seek for every link

**Files:**
- Modify: `cast_airplay2.h/.cpp` (remove `noSeek()`)

**Interfaces:**
- Consumes: `mrpSeekTarget`, `AirPlay2RemoteSession::command(MrpCommand::SeekTo, ...)`.

- [ ] **Step 1: Implement** one private `CastResult seek(int32_t offset, bool relative)`; `seekTo` absolute, `seekBy`/`fastForward` `+n`, `rewind` `-n`. Images answer `not supported for images`. With no YouTube watch and no playback of our own: `nothing playing`, without opening MRP. The position comes from MRP; a sent target is used as the position for the next 2 s, because the TV reports a seek about 1.3 s late and two quick `ff` must add up.
- [ ] **Step 2: Write `test_seek_twice_adds_up`** against the rule, which belongs in `MrpModel` (`void seeked(double position, int64_t now_ms)`; the next reported position, or 2 s, ends it), watch it fail, then implement it.
- [ ] **Step 3: Build, flash, check on the TV** (nobody needed): on the bip-bop link `seek 300`, `seek -20`, `ff 30` twice, `rew 10`, `seek 9999`, each confirmed in the status; a live stream; nothing playing; the video still playing 60 s after the channel is closed.
- [ ] **Step 4: With the user, or left as not tested and said so:** the same on a YouTube video.
- [ ] **Step 5: Commit** `feat(cast): seek on tvOS Apple TVs`.

### Task 7: Memory, builds, docs

**Files:**
- Modify: `docs/cast-appletv.md`, `AGENTS.md`, `lib/meatloaf/AGENTS.md`, `cast_drivers.h` (protocol notes), `docs/planned-features.md`, the findings document

- [ ] **Step 1: Measure on lolin-d32-pro** with an ordinary video playing and MRP open: lowest internal free and largest block (`meminfo`), `ps` stack marks of `console_exec` and `session_broker`, and the same after everything is closed. Expected: at least 20 KB free, and back to the starting value after.
- [ ] **Step 2: Failure checks:** 10 open/seek/close rounds without loss of memory; the TV unplugged or its AirPlay switched off during a command answers within the bound; `DISABLE_AIRPLAY2` still builds.
- [ ] **Step 3: Build** `lolin-d32-pro`, `fujiloaf-rev0`, `esp32-s3-devkitc-1`. Record `.flash.text` before and after, and IRAM, per ESP32 board.
- [ ] **Step 4: Run every native suite except `test_hdd_read`.** Expected failures: only `test_strings`, `test_arc_read`, `test_EdUrlParser`.
- [ ] **Step 5: From a C64** (with the user): `cast://#<youtube link>` and castmas on the Apple TV.
- [ ] **Step 6: Docs.** User page: what YouTube does on these models, the profile step, the first-time prompt, seek; remove "YouTube links are refused" and the seek refusal. AGENTS.md: the durable facts (asleep refuses, `Idle` means waiting, the TV's clock, MRP Stop only pauses, which checks were not done). Planned features: move the row out.
- [ ] **Step 7: Commit** `docs: YouTube and seek on tvOS Apple TVs`.
