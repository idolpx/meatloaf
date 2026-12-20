// Meatloaf - A Commodore 64/128 multi-device emulator
// https://github.com/idolpx/meatloaf
// Copyright(C) 2026 James Johnston
//
// Meatloaf is free software : you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// Meatloaf is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with Meatloaf. If not, see <http://www.gnu.org/licenses/>.

// tvOS Apple TV driver (Apple TV HD and every 4K): AirPlay 2 HAP pairing from a PIN shown on the
// TV, then URL playback through the remote-control play queue. Protocol notes are in cast_drivers.h.
// Origin: the session flow (pair-verify, SETUP, event channel, /feedback, RECORD, the type-130
// stream, /command, the NTP timing responder) follows node-appletv-remote src/airplay-playback.ts,
// MIT, Copyright Ted Slesinski; pairing order follows pyatv (MIT).
#if !defined(DISABLE_CAST) && !defined(DISABLE_AIRPLAY2) && !defined(MIN_CONFIG) // MEATLOAF-GATE
#pragma once
#include "cast_driver.h"
#include "cast_hap.h"
#include "network/tcp.h"

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include <memory>
#include <string>
#include <utility>
#include <vector>

#define AP2_REPLY_MS 3000          // one reply
#define AP2_FEEDBACK_MS 2000       // heartbeat while a session lives
#define AP2_BUF_MAX 65536          // plaintext of one connection waiting to be parsed
#define AP2_BPLIST "application/x-apple-binary-plist"
#define AP2_UNPAIRED "tv no longer paired"

class AirPlay2RemoteSession;
class MStream;

// The stored pairing of a TV, for the other connections to it. The caller wipes me.seed.
enum class Airplay2Pairing { Found, None, NotReady };
Airplay2Pairing airplay2FindPairing(const CastDevice &dev, HapIdentity &me, HapPeer &peer);

// One receiver. Commands run on the IEC (or console) task, keep_alive()/disconnect() on the broker
// task, so everything that touches a socket or the state below takes the session's RECURSIVE
// mutex. Deadlines are absolute, in esp_timer milliseconds.
//
// The session owns three things the playback depends on: the control connection (port 7000,
// encrypted once pair-verify succeeds), the event connection the TV opens a port for in SETUP,
// and a UDP timing socket. The TV stops playback when they close, so the session holds itself
// (MSession::hold) from a confirmed start until stop, a reported end or a dead connection.
//
// A PIN started with /pair-pin-start lives on the control connection, which the session also
// holds for 60 s, so `pair <pin>` works from a channel opened after the one that started it.
//
// The broker task never runs pair-setup, pair-verify or SRP: keep_alive() only sends the 2 s
// /feedback heartbeat and drains and answers the event connection, with frame crypto only.
class AirPlay2MSession : public TCPMSession
{
public:
    // scheme: the getScheme() of the class made, for the broker's key.
    AirPlay2MSession(std::string host, uint16_t port = 7000, const std::string &scheme = getScheme());
    ~AirPlay2MSession() override;

    static std::string getScheme() { return "airplay2"; }

    bool lock(uint32_t wait_ms);
    void unlock();
    // Name, model and the TXT deviceid that keys the pairing store (the IP when it has none).
    // False when the session stayed busy until the deadline.
    bool setDevice(const CastDevice &dev, int64_t deadline_ms);

    bool connect() override;
    void disconnect() override;
    bool keep_alive() override;

    // POST /pair-pin-start on a fresh connection and hold it 60 s. Fails with the PIN message on
    // success, so the command answers it.
    CastResult startPin(int64_t deadline_ms);
    // Pair-setup M1-M6 with the PIN on the held connection; stores the TV on success.
    CastResult finishPair(const std::string &pin, int64_t deadline_ms);
    // Verify (or start a PIN when unpaired), set up, queue the link and wait for the start.
    CastResult play(const std::string &url, int64_t deadline_ms);
    // A JPEG shown with PUT /photo on a verified connection; the body is streamed from `body`.
    CastResult photo(MStream &body, size_t length, const uint8_t *first, size_t first_len, int64_t deadline_ms);
    CastResult setRate(double rate, int64_t deadline_ms);
    CastResult info(CastStatus &st, int64_t deadline_ms);
    // Ends the playback session: the TV stops when it closes.
    CastResult stop(int64_t deadline_ms);
    // Why the last playback ended badly, empty if it did not; reported by info() until a command.
    std::string lastError(int64_t deadline_ms);
    void setLastError(const std::string &e, int64_t deadline_ms);
    // Whether a link of ours plays or is paused on the TV now; false when the session stayed busy.
    bool ownPlayback(bool &yes, int64_t deadline_ms);

protected:
    enum class Rx { Response, Timeout, Dead };
    enum class Verify { Ok, NeedPin, Failed };

    bool open(int64_t deadline_ms);
    // Every connection and cipher; releases the play and PIN holds. Keeps error_ for the next status.
    // Virtual calls do not reach a subclass from this class's destructor: its own closes first.
    virtual void closeAll();
    bool request(const std::string &method, const std::string &uri, const char *proto,
                 const std::vector<std::pair<std::string, std::string>> &extra, const std::string &body,
                 const std::string &content_type, int &code, std::string &resp, std::string &err,
                 int64_t deadline_ms);
    // A plain HTTP POST of a pairing message. may_retry: the first message of a flow, which may
    // be resent once on a fresh connection when a reused one turns out closed.
    bool pairingPost(const std::string &path, const std::string &body, std::string &resp, std::string &err,
                     int64_t deadline_ms, bool may_retry);
    bool command(const std::string &plist, std::string &err, int64_t deadline_ms);
    bool sendRaw(const std::string &plain, int64_t deadline_ms);
    Rx receive(int &code, std::string &body, int64_t deadline_ms);
    Verify verify(std::string &err, int64_t deadline_ms); // Ok leaves shared_ set
    CastResult startPinLocked(int64_t deadline_ms);
    // The session SETUP and the event connection it answers with.
    CastResult setupSession(bool remote_only, int64_t deadline_ms);
    CastResult setupAndQueue(const std::string &url, int64_t deadline_ms);
    bool openTiming();
    void serviceTiming();
    bool pumpEvents(int64_t deadline_ms);   // false when the event connection is dead or broken
    bool heartbeat(int64_t deadline_ms);
    std::vector<std::pair<std::string, std::string>> headers() const;
    std::string storeKey() const;
    static std::string makeUuid();

    SemaphoreHandle_t mutex_ = nullptr;
    std::string name_, model_, device_id_;

    std::string rx_;                    // control plaintext not yet parsed
    std::unique_ptr<HapCipher> ctl_;    // control frames, after pair-verify
    std::unique_ptr<HapCipher> evc_;    // event frames
    uint8_t shared_[32] = {0};          // pair-verify's secret; more connections derive keys from it
    MeatSocket events_;
    std::string evbuf_;                 // event plaintext not yet parsed (capped)
    int timing_fd_ = -1;
    uint16_t timing_port_ = 0;          // ours
    uint16_t tv_timing_port_ = 0;       // the TV's, from SETUP (0 = any)
    uint32_t tv_addr_ = 0;

    int cseq_ = 0;
    std::string session_uuid_, dacp_, rtsp_uri_, stream_id_;
    uint32_t active_remote_ = 0;

    bool pin_ = false;                  // a PIN connection is held
    int64_t pin_expiry_ = 0;
    bool play_hold_ = false;
    bool started_ = false;              // the TV reported playing or paused
    bool paused_ = false;               // ... and pushed a pause since play() last looked
    bool ended_ = false;                // a reported end, an error, or a dead connection
    std::string pushed_;                // last playbackState, pushed or polled
    std::string error_;                 // why the session last ended badly (for status)
    std::string source_;
    int64_t last_feedback_ = 0;
    int64_t info_id_ = 0, info_wait_ = 0;
    bool info_got_ = false;
    CastStatus info_;
};

class AppleTvOsDriver : public CastDriver
{
public:
    explicit AppleTvOsDriver(CastDevice dev) : dev_(std::move(dev)) {}
    ~AppleTvOsDriver() override;

    CastResult play(const CastMedia &m) override;
    CastResult pause() override;
    CastResult resume() override;
    CastResult stop() override;
    CastResult seekTo(int32_t s) override { return seek(s, false); }
    CastResult seekBy(int32_t s) override { return seek(s, true); }
    CastResult fastForward(int32_t s) override { return seek(s, true); }
    CastResult rewind(int32_t s) override { return seek(-(int64_t)s, true); }
    CastResult status(CastStatus &st) override;
    CastResult pair(const std::string &pin) override;

private:
    CastResult seek(int64_t offset, bool relative);
    CastResult acquire(int64_t deadline_ms);
    CastResult showPhoto(const CastMedia &m);
    CastResult playYouTube(const std::string &id);
    // MRP for this channel: held until the driver goes, reopened when the TV closed it.
    CastResult openRemote(int64_t deadline_ms);
    CastResult youtubeRate(bool play);
    CastResult youtubeStop();

    CastDevice dev_;
    std::shared_ptr<AirPlay2MSession> sess_; // held while this driver lives
    std::shared_ptr<AirPlay2RemoteSession> remote_; // the same, once YouTube needed it
    bool last_image_ = false;
    std::string last_image_src_;
    std::string notice_; // reported once by the next status ("paired")
};

std::shared_ptr<CastDriver> makeAppleTvOsDriver(const CastDevice &dev);

#endif // MEATLOAF-GATE
