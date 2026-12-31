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

// tvOS Apple TV driver over AirPlay 2. Protocol notes are in cast_drivers.h.
// Origin: the playback session (pair-verify on the control connection, SETUP, the encrypted
// event connection and its 200 OK answers, /feedback, RECORD, the type-130 remote-control
// stream, /command, the NTP timing responder) follows node-appletv-remote
// src/airplay-playback.ts and src/raop/packets.ts, MIT, Copyright Ted Slesinski. The pairing
// order (pin-start, pair-setup M1-M6 on one connection, pair-verify) follows pyatv (MIT).
#if !defined(DISABLE_CAST) && !defined(DISABLE_AIRPLAY2) && !defined(MIN_CONFIG) // MEATLOAF-GATE

#include "cast_airplay2.h"
#include "cast_airplay2_proto.h"
#include "cast_airplay2_remote.h"
#include "cast_airplay2_store.h"
#include "cast_airplay_proto.h"
#include "cast_bplist.h"
#include "cast_hap.h"
#include "cast_hap_crypto.h"

#include "../../../../include/debug.h"
#include "fnSystem.h"
#include "meat_session.h"
#include "meatloaf.h"

#include <atomic>
#include <esp_random.h>
#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <sys/time.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <new>

#define AP2_COMMAND_MS 5000      // a control or status command
#define AP2_PLAY_MS 8000         // verify + setup + queue (and pin-start on an unpaired TV)
#define AP2_START_MS 12000       // the TV reporting playing/paused after the queue is accepted
#define AP2_PAIR_MS 15000        // pair-setup M1-M6 (two 3072-bit modexps)
#define AP2_PIN_HOLD_MS 60000    // the connection a PIN was started on
#define AP2_TEARDOWN_MS 5000     // how long a TV may still be shutting down an ended session
#define AP2_INFO_POLL_MS 2000    // playbackInfo while waiting for the start
#define AP2_KEEPALIVE_MS 1000    // broker keep-alive interval (must be <= the heartbeat)
#define AP2_PHOTO_MS 15000
#define AP2_YOUTUBE_MS 15000     // port lookup + connect + wake + launch
#define AP2_MRP_MS 5000          // of which: opening MRP
#define AP2_MRP_RETRY_MS 5000    // status polls after a failed one leave the TV alone
#define AP2_PORT_LOOKUP_MS 1500
#define AP2_PORT_WORST_MS 4000   // ... as long as such a lookup can take with slow answers
#define AP2_WATCH_MAX 8          // TVs remembered for YouTube status
#define AP2_PAIR_HEAP 65536      // free heap a pair-setup must find
#define AP2_PHOTO_CHUNK 4096
#define AP2_PIN_MSG "pair with the pin shown on the tv"
#define AP2_SEEK_SEND_MS 1500    // of a seek's budget: kept for sending it
#define AIRPLAY_APP "com.apple.TVAirPlay"

static int64_t nowMs() { return esp_timer_get_time() / 1000; }

// Until when a TV may still be shutting down the last playback session. Not a member: `stop`
// followed by `play` uses two session objects. One value for every TV: a play on a second TV
// within this time is also treated as a replacement, which costs it a second.
static std::atomic<int64_t> s_replaced_until{0};

static uint32_t leftMs(int64_t deadline_ms)
{
    int64_t l = deadline_ms - nowMs();
    return l < 100 ? 100 : (uint32_t)l;
}

static std::string hexBytes(const uint8_t *b, size_t n, const char *sep = "")
{
    static const char d[] = "0123456789ABCDEF";
    std::string s;
    for (size_t i = 0; i < n; i++)
    {
        if (i && *sep) s += sep;
        s += d[b[i] >> 4];
        s += d[b[i] & 15];
    }
    return s;
}

std::string AirPlay2MSession::makeUuid()
{
    uint8_t b[16];
    esp_fill_random(b, sizeof(b));
    b[6] = (b[6] & 0x0F) | 0x40;
    b[8] = (b[8] & 0x3F) | 0x80;
    std::string h = hexBytes(b, 16);
    return h.substr(0, 8) + "-" + h.substr(8, 4) + "-" + h.substr(12, 4) + "-" + h.substr(16, 4) + "-" + h.substr(20);
}

/********************************************************
 * Pairing store: one copy for every session, since there is one controller identity for every TV
 * and two sessions saving their own copies would lose each other's pairings.
 ********************************************************/

static std::mutex s_store_mutex;
static Airplay2Store s_store;
static bool s_store_loaded = false;

// Under s_store_mutex. False while flash or memory is not ready (retried, never replaced).
static bool storeReady()
{
    if (s_store_loaded) return true;
    Airplay2Store st;
    Airplay2Load r = airplay2StoreLoad(st);
    if (r == Airplay2Load::Retry) return false;
    // Missing (or unreadable) starts empty in RAM; the file is only written after a pairing.
    s_store = st;
    s_store_loaded = true;
    return true;
}

static Airplay2Pairing storeFind(const std::string &key, HapIdentity &me, HapPeer &peer)
{
    std::lock_guard<std::mutex> l(s_store_mutex);
    if (!storeReady()) return Airplay2Pairing::NotReady;
    auto it = s_store.tvs.find(key);
    if (it == s_store.tvs.end() || !s_store.have_me) return Airplay2Pairing::None;
    me = s_store.me;
    peer = it->second;
    return Airplay2Pairing::Found;
}

// TXT deviceid survives a DHCP change; the IP is only a fallback for a TV that has none.
static std::string pairingKey(const std::string &device_id, const std::string &ip)
{
    return device_id.empty() ? "ip:" + ip : device_id;
}

Airplay2Pairing airplay2FindPairing(const CastDevice &dev, HapIdentity &me, HapPeer &peer)
{
    return storeFind(pairingKey(dev.id, dev.ip), me, peer);
}

// Our identity, made in RAM on first need. It reaches flash with the first pairing.
static bool storeIdentity(HapIdentity &me)
{
    std::lock_guard<std::mutex> l(s_store_mutex);
    if (!storeReady()) return false;
    airplay2StoreEnsureIdentity(s_store);
    me = s_store.me;
    return true;
}

static bool storePut(const std::string &key, const HapPeer &peer)
{
    std::lock_guard<std::mutex> l(s_store_mutex);
    s_store.tvs[key] = peer;
    return airplay2StoreSave(s_store);
}

static void storeDrop(const std::string &key)
{
    std::lock_guard<std::mutex> l(s_store_mutex);
    if (s_store.tvs.erase(key) && !airplay2StoreSave(s_store))
        Debug_printv("airplay2: could not save %s after dropping %s", "/.sys/secrets/airplay.json", key.c_str());
}

static void wipe(volatile uint8_t *p, size_t n)
{
    for (size_t i = 0; i < n; i++) p[i] = 0;
}

static void wipeIdentity(HapIdentity &me) { wipe(me.seed, sizeof(me.seed)); }

/********************************************************
 * AirPlay2MSession
 ********************************************************/

AirPlay2MSession::AirPlay2MSession(std::string host, uint16_t port, const std::string &scheme) : TCPMSession(host, port)
{
    // Must be spelled exactly as SessionBroker::obtain() spells it.
    key = scheme + "://" + host + ":" + std::to_string(port);
    keep_alive_interval = AP2_KEEPALIVE_MS;
    connect_timeout_ms = AP2_REPLY_MS;
    mutex_ = xSemaphoreCreateRecursiveMutex();
    uint8_t r[8];
    esp_fill_random(r, sizeof(r));
    dacp_ = hexBytes(r, 8);
    esp_fill_random(&active_remote_, sizeof(active_remote_));
    tv_addr_ = inet_addr(this->host.c_str());
}

AirPlay2MSession::~AirPlay2MSession()
{
    if (mutex_ && xSemaphoreTakeRecursive(mutex_, portMAX_DELAY) == pdTRUE)
    {
        closeAll();
        xSemaphoreGiveRecursive(mutex_);
    }
    else
        closeAll();
    if (mutex_) vSemaphoreDelete(mutex_);
    mutex_ = nullptr;
}

bool AirPlay2MSession::lock(uint32_t wait_ms)
{
    TickType_t t = wait_ms == UINT32_MAX ? portMAX_DELAY : pdMS_TO_TICKS(wait_ms);
    return mutex_ && xSemaphoreTakeRecursive(mutex_, t) == pdTRUE;
}

void AirPlay2MSession::unlock()
{
    if (mutex_) xSemaphoreGiveRecursive(mutex_);
}

bool AirPlay2MSession::setDevice(const CastDevice &dev, int64_t deadline_ms)
{
    if (!lock(leftMs(deadline_ms))) return false;
    if (name_ != dev.name || model_ != dev.model || device_id_ != dev.id)
        Debug_printv("airplay2 %s: %s model %s id %s", host.c_str(), dev.name.c_str(),
                     dev.model.empty() ? "?" : dev.model.c_str(), dev.id.empty() ? "?" : dev.id.c_str());
    name_ = dev.name;
    model_ = dev.model;
    device_id_ = dev.id;
    unlock();
    return true;
}

std::string AirPlay2MSession::storeKey() const
{
    return pairingKey(device_id_, host);
}

bool AirPlay2MSession::open(int64_t deadline_ms)
{
    if (connected && socket()->isOpen()) return true;
    TCPMSession::disconnect();
    rx_.clear();
    ctl_.reset();
    wipe(shared_, sizeof(shared_));
    connect_timeout_ms = std::min<uint32_t>(leftMs(deadline_ms), AP2_REPLY_MS);
    bool ok = TCPMSession::connect();
    connect_timeout_ms = AP2_REPLY_MS;
    return ok;
}

bool AirPlay2MSession::connect()
{
    if (!lock(AP2_REPLY_MS)) return connected;
    // SessionBroker::obtain() sets connect_timeout_ms to what the caller has left.
    uint32_t t = connect_timeout_ms ? std::min<uint32_t>(connect_timeout_ms, AP2_REPLY_MS) : AP2_REPLY_MS;
    bool ok = open(nowMs() + t);
    unlock();
    return ok;
}

void AirPlay2MSession::disconnect()
{
    // Called by the broker under its own lock: do not wait long. A session this misses is closed
    // by its destructor when the last holder lets go.
    if (!lock(500)) return;
    closeAll();
    unlock();
}

void AirPlay2MSession::closeAll()
{
    TCPMSession::disconnect();
    rx_.clear();
    ctl_.reset();
    evc_.reset();
    wipe(shared_, sizeof(shared_));
    if (events_.isOpen()) events_.close();
    evbuf_.clear();
    if (timing_fd_ >= 0) closesocket(timing_fd_);
    timing_fd_ = -1;
    timing_port_ = 0;
    tv_timing_port_ = 0;
    stream_id_.clear();
    if (play_hold_ || started_) s_replaced_until = nowMs() + AP2_TEARDOWN_MS;
    started_ = false;
    paused_ = false;
    ended_ = false;
    pushed_.clear();
    info_wait_ = 0;
    info_got_ = false;
    source_.clear();
    if (pin_)
    {
        pin_ = false;
        unhold();
    }
    if (play_hold_)
    {
        play_hold_ = false;
        unhold();
    }
}

std::vector<std::pair<std::string, std::string>> AirPlay2MSession::headers() const
{
    return {{"Host", host + ":" + std::to_string(port)},
            {"Connection", "keep-alive"},
            {"User-Agent", "AirPlay/550.10"},
            {"DACP-ID", dacp_},
            {"Active-Remote", std::to_string(active_remote_)},
            {"Client-Instance", dacp_}};
}

bool AirPlay2MSession::sendRaw(const std::string &plain, int64_t deadline_ms)
{
    if (!connected || !socket()->isOpen() || nowMs() >= deadline_ms) return false;
    const std::string data = ctl_ ? ctl_->seal(plain) : plain;
    socket()->setPlainWriteTimeout(leftMs(deadline_ms));
    return socket()->write(data.data(), data.size()) == data.size();
}

AirPlay2MSession::Rx AirPlay2MSession::receive(int &code, std::string &body, int64_t deadline_ms)
{
    for (;;)
    {
        size_t used = 0;
        if (airplayParseResponse(rx_, code, body, used))
        {
            rx_.erase(0, used);
            return Rx::Response;
        }
        if (nowMs() >= deadline_ms) return Rx::Timeout; // also while data keeps arriving
        if (rx_.size() > AP2_BUF_MAX) return Rx::Dead;
        if (!connected || !socket()->isOpen()) return Rx::Dead;
        char buf[512];
        errno = 0;
        int n = socket()->read(buf, sizeof(buf));
        int e = errno;
        if (n > 0)
        {
            if (ctl_)
            {
                if (!ctl_->open((const uint8_t *)buf, (size_t)n, rx_)) return Rx::Dead;
            }
            else
                rx_.append(buf, (size_t)n);
            continue;
        }
        // MeatSocket reports every recv() failure as "no data"; only "try again" really is.
        if (n == (int)_MEAT_NO_DATA_AVAIL && e != 0 && e != EAGAIN && e != EWOULDBLOCK && e != EINTR)
            n = 0;
        if (n != (int)_MEAT_NO_DATA_AVAIL) return Rx::Dead; // 0 = closed by the TV
        // The TV may push events while we wait; they are answered so it never stalls on us.
        pumpEvents(deadline_ms);
        serviceTiming();
        vTaskDelay(1);
    }
}

bool AirPlay2MSession::pairingPost(const std::string &path, const std::string &body, std::string &resp,
                                   std::string &err, int64_t deadline_ms, bool may_retry)
{
    // Pairing runs in the clear, all on one connection (the TV requires it).
    for (int attempt = 0; attempt < 2; attempt++)
    {
        if (nowMs() >= deadline_ms) break;
        // A connection the TV may have closed while idle: one fresh connection is worth trying,
        // but only for the first message of a flow, before anything was said on it.
        const bool reused = connected && socket()->isOpen();
        if (!open(deadline_ms))
        {
            err = "no response";
            return false;
        }
        const std::vector<std::pair<std::string, std::string>> h = {
            {"Host", host + ":" + std::to_string(port)}, {"User-Agent", "AirPlay/320.20"},
            {"Connection", "keep-alive"}, {"X-Apple-HKP", "3"}};
        const std::string req = airplay2Request("POST", path, "HTTP/1.1", ++cseq_, h, body, "application/octet-stream");
        int code = 0;
        Rx r = sendRaw(req, deadline_ms) ? receive(code, resp, deadline_ms) : Rx::Dead;
        if (r == Rx::Response && code >= 0)
        {
            if (code / 100 == 2) return true;
            Debug_printv("airplay2 %s: POST %s -> %d", host.c_str(), path.c_str(), code);
            err = "pairing refused (http " + std::to_string(code) + ")";
            // Refused as unauthorised before any TLV: the same answer as a TLV authentication error.
            if (path == "/pair-verify" && (code == 401 || code == 403 || code == 470)) err = AP2_UNPAIRED;
            return false;
        }
        TCPMSession::disconnect();
        rx_.clear();
        if (r == Rx::Response)
        {
            err = "bad airplay response";
            return false;
        }
        if (!(r == Rx::Dead && attempt == 0 && reused && may_retry)) break;
    }
    err = "no response";
    return false;
}

bool AirPlay2MSession::request(const std::string &method, const std::string &uri, const char *proto,
                               const std::vector<std::pair<std::string, std::string>> &extra,
                               const std::string &body, const std::string &content_type, int &code,
                               std::string &resp, std::string &err, int64_t deadline_ms)
{
    std::vector<std::pair<std::string, std::string>> h = headers();
    h.insert(h.end(), extra.begin(), extra.end());
    const std::string req = airplay2Request(method, uri, proto, ++cseq_, h, body, content_type);
    Rx r = sendRaw(req, deadline_ms) ? receive(code, resp, deadline_ms) : Rx::Dead;
    if (r == Rx::Response && code >= 0) return true;
    // The connection's state is unknown now, and playback cannot outlive it.
    err = r == Rx::Response ? "bad airplay response" : "apple tv connection lost";
    Debug_printv("airplay2 %s: %s %s: %s", host.c_str(), method.c_str(), uri.c_str(), err.c_str());
    const bool was_playing = !stream_id_.empty();
    closeAll();
    if (was_playing) error_ = err;
    return false;
}

bool AirPlay2MSession::command(const std::string &plist, std::string &err, int64_t deadline_ms)
{
    int code = 0;
    std::string resp;
    if (!request("POST", "/command", "HTTP/1.1",
                 {{"X-Apple-ProtocolVersion", "1"}, {"X-Apple-Session-ID", session_uuid_}, {"X-Apple-StreamID", stream_id_}},
                 plist, AP2_BPLIST, code, resp, err, deadline_ms))
        return false;
    if (code / 100 != 2)
    {
        err = "apple tv refused the command (http " + std::to_string(code) + ")";
        return false;
    }
    return true;
}

bool AirPlay2MSession::heartbeat(int64_t deadline_ms)
{
    if (stream_id_.empty() || nowMs() - last_feedback_ < AP2_FEEDBACK_MS) return true;
    last_feedback_ = nowMs();
    int code = 0;
    std::string resp, err;
    if (!request("POST", "/feedback", "RTSP/1.0", {}, "", "", code, resp, err, deadline_ms)) return false;
    if (code / 100 == 2) return true;
    Debug_printv("airplay2 %s: /feedback -> %d, session lost", host.c_str(), code);
    closeAll();
    error_ = "apple tv connection lost";
    return false;
}

AirPlay2MSession::Verify AirPlay2MSession::verify(std::string &err, int64_t deadline_ms)
{
    HapIdentity me;
    HapPeer peer;
    switch (storeFind(storeKey(), me, peer))
    {
    case Airplay2Pairing::NotReady: err = "pairing store not ready, try again"; return Verify::Failed;
    case Airplay2Pairing::None: return Verify::NeedPin;
    case Airplay2Pairing::Found: break;
    }
    HapPairVerify *pv = new (std::nothrow) HapPairVerify(me, peer);
    wipeIdentity(me);
    if (!pv)
    {
        err = "out of memory";
        return Verify::Failed;
    }
    std::string resp, m3;
    bool ok = pairingPost("/pair-verify", pv->m1(), resp, err, deadline_ms, true) && pv->m2(resp, m3, err) &&
              pairingPost("/pair-verify", m3, resp, err, deadline_ms, false) && pv->m4(resp, err);
    if (ok && !rx_.empty())
    {
        // Leftover plaintext would be read as if it had been authenticated.
        err = "unexpected data from the apple tv";
        ok = false;
    }
    if (ok)
    {
        ctl_.reset(new (std::nothrow) HapCipher(pv->shared(), "Control-Salt", "Control-Write-Encryption-Key",
                                                "Control-Read-Encryption-Key"));
        // The event connection is the TV's: it writes with Events-Write, so we read with it.
        evc_.reset(new (std::nothrow) HapCipher(pv->shared(), "Events-Salt", "Events-Read-Encryption-Key",
                                                "Events-Write-Encryption-Key"));
        if (!ctl_ || !evc_)
        {
            err = "out of memory";
            ok = false;
        }
        else
            memcpy(shared_, pv->shared(), sizeof(shared_));
    }
    delete pv;
    if (ok) return Verify::Ok;
    TCPMSession::disconnect();
    rx_.clear();
    ctl_.reset();
    evc_.reset();
    if (err == AP2_UNPAIRED)
    {
        Debug_printv("airplay2 %s: the tv no longer knows us, dropping its pairing", host.c_str());
        storeDrop(storeKey());
        return Verify::NeedPin;
    }
    if (err == "unknown tv" || err == "bad signature from the tv")
    {
        // Perhaps a reset TV, perhaps not the TV we paired with: ask for a PIN, but keep the stored
        // entry until a new pairing succeeds and replaces it.
        Debug_printv("airplay2 %s: %s, pairing again", host.c_str(), err.c_str());
        return Verify::NeedPin;
    }
    return Verify::Failed;
}

CastResult AirPlay2MSession::startPinLocked(int64_t deadline_ms)
{
    closeAll();
    std::string resp, err;
    if (!open(deadline_ms)) return CastResult::Fail("no response");
    if (!pairingPost("/pair-pin-start", "", resp, err, deadline_ms, true))
    {
        closeAll();
        return CastResult::Fail(err);
    }
    pin_ = true;
    pin_expiry_ = nowMs() + AP2_PIN_HOLD_MS;
    hold();
    Debug_printv("airplay2 %s: pin shown, held %d s", host.c_str(), AP2_PIN_HOLD_MS / 1000);
    return CastResult::Fail(AP2_PIN_MSG);
}

CastResult AirPlay2MSession::startPin(int64_t deadline_ms)
{
    if (!lock(leftMs(deadline_ms))) return CastResult::Fail("busy");
    error_.clear();
    CastResult r = startPinLocked(deadline_ms);
    unlock();
    return r;
}

CastResult AirPlay2MSession::finishPair(const std::string &pin, int64_t deadline_ms)
{
    if (!lock(leftMs(deadline_ms))) return CastResult::Fail("busy");
    if (!pin_ || nowMs() >= pin_expiry_ || !connected || !socket()->isOpen())
    {
        if (pin_) closeAll(); // with no PIN pending a running playback is left alone
        unlock();
        return CastResult::Fail("pin expired, play again");
    }
    // The standard containers the pairing uses reboot the board when memory runs out.
    if (heap_caps_get_free_size(MALLOC_CAP_8BIT) < AP2_PAIR_HEAP)
    {
        unlock();
        return CastResult::Fail("out of memory");
    }
    error_.clear();
    HapIdentity me;
    if (!storeIdentity(me))
    {
        unlock();
        return CastResult::Fail("pairing store not ready, try again");
    }
    HapPairSetup *ps = new (std::nothrow) HapPairSetup(me, pin);
    wipeIdentity(me);
    if (!ps)
    {
        unlock();
        return CastResult::Fail("out of memory");
    }
    std::string resp, m3, m5, err;
    HapPeer peer;
    const int64_t t0 = nowMs();
    // The held connection may have been closed by the TV, which then has dropped the PIN too.
    bool ok = pairingPost("/pair-setup", ps->m1(), resp, err, deadline_ms, false);
    if (!ok && err == "no response") err = "pin expired, play again";
    ok = ok && ps->m2(resp, m3, err) && pairingPost("/pair-setup", m3, resp, err, deadline_ms, false) &&
         ps->m4(resp, m5, err) && pairingPost("/pair-setup", m5, resp, err, deadline_ms, false) &&
         ps->m6(resp, peer, err);
    delete ps;
    Debug_printv("airplay2 %s: pair-setup %s in %d ms", host.c_str(), ok ? "ok" : err.c_str(), (int)(nowMs() - t0));
    // The PIN is spent either way: a wrong one means the next play starts a new PIN.
    closeAll();
    if (!ok)
    {
        unlock();
        return CastResult::Fail(err);
    }
    bool saved = storePut(storeKey(), peer);
    unlock();
    if (!saved) return CastResult::Fail("paired, but the pairing could not be saved");
    return CastResult::Ok();
}

bool AirPlay2MSession::openTiming()
{
    int fd = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (fd < 0) return false;
    struct sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    a.sin_port = 0;
    socklen_t len = sizeof(a);
    if (bind(fd, (struct sockaddr *)&a, sizeof(a)) != 0 || getsockname(fd, (struct sockaddr *)&a, &len) != 0)
    {
        closesocket(fd);
        return false;
    }
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0) fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    timing_fd_ = fd;
    timing_port_ = ntohs(a.sin_port);
    return true;
}

static void writeNtp(uint8_t *p)
{
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    uint32_t sec = (uint32_t)tv.tv_sec + 0x83AA7E80u; // 1900 -> 1970
    uint32_t frac = (uint32_t)(((uint64_t)tv.tv_usec << 32) / 1000000u);
    p[0] = sec >> 24; p[1] = sec >> 16; p[2] = sec >> 8; p[3] = sec;
    p[4] = frac >> 24; p[5] = frac >> 16; p[6] = frac >> 8; p[7] = frac;
}

void AirPlay2MSession::serviceTiming()
{
    // Answers the TV's 32-byte RTP timing requests (node-appletv-remote timingReply()): bounded,
    // non-blocking, and only to the TV (and its announced timing port).
    for (int i = 0; timing_fd_ >= 0 && i < 8; i++)
    {
        uint8_t b[64];
        struct sockaddr_in from;
        socklen_t fl = sizeof(from);
        int n = recvfrom(timing_fd_, b, sizeof(b), MSG_DONTWAIT, (struct sockaddr *)&from, &fl);
        if (n <= 0) break;
        if (from.sin_addr.s_addr != tv_addr_) continue;
        if (tv_timing_port_ && ntohs(from.sin_port) != tv_timing_port_) continue;
        if (n != 32 || (b[1] & 0x7F) != 0x52) continue;
        uint8_t r[32] = {0};
        r[0] = b[0];
        r[1] = 0xD3;
        r[3] = 7;
        memcpy(r + 8, b + 24, 8); // their transmit time is our origin time
        writeNtp(r + 16);
        writeNtp(r + 24);
        sendto(timing_fd_, r, sizeof(r), 0, (struct sockaddr *)&from, fl);
    }
}

bool AirPlay2MSession::pumpEvents(int64_t deadline_ms)
{
    if (!evc_ || !events_.isOpen()) return true;
    bool dead = false;
    for (int i = 0; i < 16 && !dead; i++)
    {
        char buf[512];
        errno = 0;
        int n = events_.read(buf, sizeof(buf));
        int e = errno;
        if (n > 0)
        {
            if (!evc_->open((const uint8_t *)buf, (size_t)n, evbuf_) || evbuf_.size() > AP2_BUF_MAX) dead = true;
            continue;
        }
        if (n == (int)_MEAT_NO_DATA_AVAIL && (e == 0 || e == EAGAIN || e == EWOULDBLOCK || e == EINTR)) break;
        dead = true; // closed by the TV, reset, or not open
    }
    std::string body, reply;
    while (!dead && airplay2NextEvent(evbuf_, body, reply))
    {
        const std::string out = evc_->seal(reply);
        events_.setPlainWriteTimeout(std::min<uint32_t>(leftMs(deadline_ms), AP2_REPLY_MS));
        if (events_.write(out.data(), out.size()) != out.size())
        {
            dead = true;
            break;
        }
        Airplay2Event ev = airplay2ParseEvent(body);
        switch (ev.kind)
        {
        case Airplay2Event::State:
            if (ev.state != pushed_) Debug_printv("airplay2 %s: state %s", host.c_str(), ev.state.c_str());
            pushed_ = ev.state;
            if (ev.state == "playing" || ev.state == "paused") started_ = true;
            if (ev.state == "paused") paused_ = true;
            else if (ev.state == "stopped" && started_) ended_ = true; // a reported end
            break;
        case Airplay2Event::InfoResponse:
            if (ev.message_id == info_wait_)
            {
                info_ = ev.status;
                info_got_ = true;
            }
            if (ev.status.state == CastState::Playing || ev.status.state == CastState::Paused)
            {
                started_ = true;
                pushed_ = ev.status.state == CastState::Playing ? "playing" : "paused";
            }
            break;
        case Airplay2Event::Error:
            Debug_printv("airplay2 %s: %s", host.c_str(), ev.error.c_str());
            error_ = ev.error;
            ended_ = true;
            break;
        case Airplay2Event::None: break;
        }
    }
    if (dead)
    {
        Debug_printv("airplay2 %s: event connection lost", host.c_str());
        if (error_.empty()) error_ = "apple tv connection lost";
        ended_ = true;
        events_.close();
        evbuf_.clear();
        return false;
    }
    return true;
}

CastResult AirPlay2MSession::setupSession(bool remote_only, int64_t deadline_ms)
{
    std::string err, resp;
    int code = 0;
    rtsp_uri_ = "rtsp://" + fnSystem.Net.get_ip4_address_str() + "/" + std::to_string(active_remote_);
    uint8_t m[6];
    esp_fill_random(m, sizeof(m));
    const std::string mac = hexBytes(m, 6, ":");

    // The TV answers with its event port (and maybe its timing port).
    if (!request("SETUP", rtsp_uri_, "RTSP/1.0", {},
                 remote_only ? airplay2SetupRemoteBody(mac, makeUuid())
                             : airplay2SetupSessionBody(mac, makeUuid(), timing_port_),
                 AP2_BPLIST, code, resp, err, deadline_ms))
        return CastResult::Fail(err);
    BValue v;
    if (code / 100 != 2) return CastResult::Fail("apple tv refused setup (http " + std::to_string(code) + ")");
    if (!bplistDecode(resp, v)) return CastResult::Fail("bad apple tv setup reply");
    const BValue *ep = v.get("eventPort"), *tp = v.get("timingPort");
    if (!ep || ep->type != BValue::Int || ep->i < 1 || ep->i > 65535) return CastResult::Fail("bad apple tv setup reply");
    if (tp && tp->type == BValue::Int && tp->i >= 1 && tp->i <= 65535) tv_timing_port_ = (uint16_t)tp->i;

    // The event connection is encrypted from its first byte.
    if (!events_.open(host.c_str(), (u16_t)ep->i, std::min<uint32_t>(leftMs(deadline_ms), AP2_REPLY_MS)))
        return CastResult::Fail("cannot reach the apple tv event port");
    return CastResult::Ok();
}

CastResult AirPlay2MSession::setupAndQueue(const std::string &url, int64_t deadline_ms)
{
    std::string err, resp;
    int code = 0;
    if (!openTiming()) return CastResult::Fail("cannot open the timing port");
    session_uuid_ = makeUuid();

    // 1. SETUP the session, 2. the event connection.
    CastResult r = setupSession(false, deadline_ms);
    if (!r.ok) return r;

    // 3. /feedback, RECORD.
    if (!request("POST", "/feedback", "RTSP/1.0", {}, "", "", code, resp, err, deadline_ms)) return CastResult::Fail(err);
    if (code / 100 != 2) return CastResult::Fail("apple tv refused feedback (http " + std::to_string(code) + ")");
    if (!request("RECORD", rtsp_uri_, "RTSP/1.0", {}, "", "", code, resp, err, deadline_ms)) return CastResult::Fail(err);
    if (code / 100 != 2) return CastResult::Fail("apple tv refused record (http " + std::to_string(code) + ")");

    // 4. The type-130 remote-control stream addresses every /command.
    if (!request("SETUP", rtsp_uri_, "RTSP/1.0", {}, airplay2SetupStreamBody(makeUuid(), makeUuid()), AP2_BPLIST,
                 code, resp, err, deadline_ms))
        return CastResult::Fail(err);
    BValue s;
    const BValue *streams = nullptr, *id = nullptr;
    if (code / 100 == 2 && bplistDecode(resp, s)) streams = s.get("streams");
    if (streams && streams->type == BValue::Array && !streams->arr.empty()) id = streams->arr[0].get("streamID");
    if (id && id->type == BValue::Int) stream_id_ = std::to_string(id->i);
    else if (id && id->type == BValue::String && !id->s.empty()) stream_id_ = id->s;
    else return CastResult::Fail("apple tv gave no remote-control stream");

    // 5. Queue the link, keep it at its end, and play.
    last_feedback_ = nowMs();
    if (!command(airplay2Command(airplay2InsertItem(url, makeUuid())), err, deadline_ms) ||
        !command(airplay2Command(airplay2ActionAtItemEnd()), err, deadline_ms) ||
        !command(airplay2Command(airplay2SetRate(1.0)), err, deadline_ms))
        return CastResult::Fail(err);
    return CastResult::Ok();
}

CastResult AirPlay2MSession::play(const std::string &url, int64_t deadline_ms)
{
    if (!lock(leftMs(deadline_ms))) return CastResult::Fail("busy");
    // One playback session at a time: a new link replaces the old one.
    if (ctl_ || pin_ || events_.isOpen() || !stream_id_.empty()) closeAll();
    const bool replacing = nowMs() < s_replaced_until;
    error_.clear();
    std::string err;
    Verify v = verify(err, deadline_ms);
    if (v == Verify::NeedPin)
    {
        CastResult r = startPinLocked(deadline_ms);
        unlock();
        return r;
    }
    if (v == Verify::Failed)
    {
        closeAll();
        unlock();
        return CastResult::Fail(err);
    }
    CastResult r = setupAndQueue(url, deadline_ms);
    if (!r.ok)
    {
        closeAll();
        error_.clear(); // the command answers it
        unlock();
        return r;
    }
    source_ = url;

    // The queue was accepted; the start is confirmed only by the TV reporting playing or paused
    // (and, when it replaces a video, by that holding).
    const int64_t start_deadline = nowMs() + AP2_START_MS;
    int64_t next_poll = nowMs() + 1000;
    Airplay2StartGate gate(replacing);
    for (;;)
    {
        // Each command gets a whole reply time, even past the window: one cut short there would end
        // a video that plays.
        if (!pumpEvents(nowMs() + AP2_REPLY_MS) || ended_ || pushed_ == "stopped" || stream_id_.empty()) break;
        Airplay2StartGate::Step go = gate.step(started_, pushed_, paused_, nowMs());
        paused_ = false;
        if (nowMs() >= start_deadline)
        {
            if (!started_) break;
            go = Airplay2StartGate::Started; // it did start, but never settled: leave it running
        }
        if (go == Airplay2StartGate::Resume)
        {
            Debug_printv("airplay2 %s: paused by the session it replaced, resuming", host.c_str());
            if (!command(airplay2Command(airplay2SetRate(1.0)), err, nowMs() + AP2_REPLY_MS) && stream_id_.empty()) break;
            continue; // at most one slow reply between two looks at the window
        }
        if (go == Airplay2StartGate::Started)
        {
            play_hold_ = true;
            hold();
            Debug_printv("airplay2 %s: playing %s", host.c_str(), url.c_str());
            unlock();
            return CastResult::Ok();
        }
        serviceTiming();
        if (!heartbeat(nowMs() + AP2_REPLY_MS)) break;
        if (nowMs() >= start_deadline) continue;
        if (nowMs() >= next_poll)
        {
            info_wait_ = ++info_id_;
            info_got_ = false;
            // A refused poll is not a failed start; a lost connection (which closed the session) is.
            if (!command(airplay2Command(airplay2PlaybackInfoRequest(info_wait_)), err, nowMs() + AP2_REPLY_MS) && stream_id_.empty())
                break;
            next_poll = nowMs() + AP2_INFO_POLL_MS;
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    // A clip shorter than the second a replacement has to hold did play: an OK, and idle after it.
    const bool played = started_ && pushed_ == "stopped" && error_.empty();
    if (!played) Debug_printv("airplay2 %s: not started (state %s%s%s)", host.c_str(), pushed_.empty() ? "?" : pushed_.c_str(),
                 error_.empty() ? "" : ", ", error_.c_str());
    closeAll();
    error_.clear();
    unlock();
    return played ? CastResult::Ok() : CastResult::Fail(airplay2StartFailure(url));
}

CastResult AirPlay2MSession::photo(MStream &body, size_t length, const uint8_t *first, size_t first_len,
                                   int64_t deadline_ms)
{
    uint8_t *buf = (uint8_t *)malloc(AP2_PHOTO_CHUNK);
    if (!buf) return CastResult::Fail("out of memory");
    if (!lock(leftMs(deadline_ms)))
    {
        free(buf);
        return CastResult::Fail("busy");
    }
    if (ctl_ || pin_ || events_.isOpen() || !stream_id_.empty()) closeAll();
    error_.clear();
    std::string err;
    CastResult result = CastResult::Ok();
    Verify v = verify(err, deadline_ms);
    if (v == Verify::NeedPin) result = startPinLocked(deadline_ms);
    else if (v == Verify::Failed) result = CastResult::Fail(err);
    else
    {
        std::string head = "PUT /photo HTTP/1.1\r\nCSeq: " + std::to_string(++cseq_) + "\r\n";
        for (auto &h : headers()) head += h.first + ": " + h.second + "\r\n";
        head += "X-Apple-Session-ID: " + makeUuid() + "\r\nContent-Type: image/jpeg\r\nContent-Length: " +
                std::to_string(length) + "\r\n\r\n";
        bool sent = sendRaw(head, deadline_ms) &&
                    (first_len == 0 || sendRaw(std::string((const char *)first, first_len), deadline_ms));
        bool read_failed = false;
        size_t done = first_len;
        while (sent && done < length)
        {
            if (nowMs() >= deadline_ms)
            {
                sent = false;
                break;
            }
            uint32_t want = (uint32_t)std::min<size_t>(AP2_PHOTO_CHUNK, length - done);
            uint32_t n = body.read(buf, want);
            if (n == 0 || n > want)
            {
                err = "image read failed";
                read_failed = true;
                sent = false;
                break;
            }
            if (!sendRaw(std::string((const char *)buf, n), deadline_ms)) sent = false;
            done += n;
        }
        if (!sent && err.empty()) err = nowMs() >= deadline_ms ? "image send timed out" : "image send failed";
        int code = 0;
        std::string resp;
        // A TV that refuses the photo may answer, and stop reading or close, before the whole body
        // went out: that answer is then already here, so it only gets a short wait.
        const bool got = !read_failed && receive(code, resp, sent ? deadline_ms : nowMs() + 300) == Rx::Response && code >= 0;
        if (!sent && (!got || code / 100 == 2)) result = CastResult::Fail(err);
        else if (!got) result = CastResult::Fail("no response");
        else if (code / 100 != 2)
        {
            Debug_printv("airplay2 %s: PUT /photo -> %d", host.c_str(), code);
            result = CastResult::Fail("not supported on this apple tv");
        }
        // A shown photo keeps the verified connection open; the next command replaces it.
        if (!result.ok) closeAll();
    }
    if (!result.ok && v != Verify::NeedPin) closeAll();
    unlock();
    free(buf);
    return result;
}

CastResult AirPlay2MSession::setRate(double rate, int64_t deadline_ms)
{
    if (!lock(leftMs(deadline_ms))) return CastResult::Fail("busy");
    pumpEvents(deadline_ms);
    if (ended_) closeAll();
    // A C64 polling the status keeps the session too busy for the broker's keep_alive().
    const bool alive = heartbeat(std::min<int64_t>(deadline_ms, nowMs() + AP2_REPLY_MS));
    if (stream_id_.empty() || !ctl_)
    {
        const std::string why = alive ? "nothing playing" : error_;
        unlock();
        return CastResult::Fail(why);
    }
    std::string err;
    bool ok = command(airplay2Command(airplay2SetRate(rate)), err, deadline_ms);
    unlock();
    return ok ? CastResult::Ok() : CastResult::Fail(err);
}

CastResult AirPlay2MSession::info(CastStatus &st, int64_t deadline_ms)
{
    st = CastStatus();
    if (!lock(leftMs(deadline_ms))) return CastResult::Fail("busy");
    pumpEvents(deadline_ms);
    if (ended_) closeAll();
    // A C64 polling the status keeps the session too busy for the broker's keep_alive().
    heartbeat(std::min<int64_t>(deadline_ms, nowMs() + AP2_REPLY_MS));
    if (stream_id_.empty() || !ctl_)
    {
        if (!error_.empty())
        {
            st.state = CastState::Error;
            st.error = error_;
        }
        unlock();
        return CastResult::Ok();
    }
    std::string err;
    info_wait_ = ++info_id_;
    info_got_ = false;
    if (!command(airplay2Command(airplay2PlaybackInfoRequest(info_wait_)), err, deadline_ms))
    {
        unlock();
        return CastResult::Fail(err);
    }
    while (!info_got_ && !ended_ && nowMs() < deadline_ms)
    {
        if (!pumpEvents(deadline_ms)) break;
        serviceTiming();
        if (!heartbeat(std::min<int64_t>(deadline_ms, nowMs() + AP2_REPLY_MS))) break;
        if (!info_got_) vTaskDelay(pdMS_TO_TICKS(20));
    }
    if (info_got_) st = info_;
    else if (pushed_ == "playing") st.state = CastState::Playing;   // no answer: the last pushed state
    else if (pushed_ == "paused") st.state = CastState::Paused;
    else if (pushed_ == "stopped") st.state = CastState::Idle;
    else st.state = CastState::Buffering;
    if (ended_ || stream_id_.empty())
    {
        // A reported end or a lost connection: the session (and its hold) ends here.
        closeAll();
        st = CastStatus();
        if (!error_.empty())
        {
            st.state = CastState::Error;
            st.error = error_;
        }
    }
    else if (started_ && st.state == CastState::Idle)
    {
        closeAll();
        st = CastStatus();
    }
    else
        st.source = source_;
    unlock();
    return CastResult::Ok();
}

std::string AirPlay2MSession::lastError(int64_t deadline_ms)
{
    if (!lock(leftMs(deadline_ms))) return "";
    std::string e = error_;
    unlock();
    return e;
}

void AirPlay2MSession::setLastError(const std::string &e, int64_t deadline_ms)
{
    if (!lock(leftMs(deadline_ms))) return;
    if (error_.empty() && stream_id_.empty()) error_ = e;
    unlock();
}

bool AirPlay2MSession::ownPlayback(bool &yes, int64_t deadline_ms)
{
    if (!lock(leftMs(deadline_ms))) return false;
    yes = !stream_id_.empty() && ctl_ && started_ && !ended_;
    unlock();
    return true;
}

CastResult AirPlay2MSession::stop(int64_t deadline_ms)
{
    if (!lock(leftMs(deadline_ms))) return CastResult::Fail("busy");
    closeAll(); // the TV stops when the session ends
    error_.clear();
    unlock();
    return CastResult::Ok();
}

bool AirPlay2MSession::keep_alive()
{
    // A command is using the connections, which proves them alive.
    if (!lock(0)) return true;
    if (pin_ && nowMs() >= pin_expiry_)
    {
        Debug_printv("airplay2 %s: pin expired", host.c_str());
        closeAll();
    }
    else if (!stream_id_.empty())
    {
        const int64_t deadline = nowMs() + AP2_REPLY_MS;
        pumpEvents(deadline);
        serviceTiming();
        if (!ended_) heartbeat(deadline); // a failure ends the session itself
        if (!stream_id_.empty() && !ended_) pumpEvents(deadline);
        if (ended_)
        {
            Debug_printv("airplay2 %s: playback ended%s%s", host.c_str(), error_.empty() ? "" : ": ", error_.c_str());
            closeAll();
        }
    }
    // No updateActivity() here: the broker then calls this every second (keep_alive_interval)
    // while the session is held, which the 2 s heartbeat needs.
    unlock();
    // A closed session is still "healthy": the broker disposes it (!isConnected) once nothing
    // holds it, and the next command obtains a fresh one. Never reconnect here: that would need
    // pair-verify on the broker task.
    return true;
}

/********************************************************
 * AppleTvOsDriver
 ********************************************************/

AppleTvOsDriver::~AppleTvOsDriver()
{
    if (sess_) sess_->unhold();
    if (remote_) remote_->unhold();
}

CastResult AppleTvOsDriver::acquire(int64_t deadline_ms)
{
    auto s = SessionBroker::obtain<AirPlay2MSession>(dev_.ip, dev_.port ? dev_.port : 7000,
                                                     std::min<uint32_t>(leftMs(deadline_ms), AP2_REPLY_MS));
    if (!s) return CastResult::Fail("no response");
    if (s != sess_)
    {
        s->hold();
        if (sess_)
        {
            // The broker disposes a session that ended; why it ended is still to be reported.
            s->setLastError(sess_->lastError(deadline_ms), deadline_ms);
            sess_->unhold();
        }
        sess_ = s;
    }
    // The device id keys the pairing store, so a command cannot go on without it.
    if (!s->setDevice(dev_, deadline_ms)) return CastResult::Fail("busy");
    return CastResult::Ok();
}

// A command that answered busy did nothing, so a picture the TV shows is still there.
static bool stillBusy(const CastResult &r) { return !r.ok && r.error == "busy"; }

CastResult AppleTvOsDriver::showPhoto(const CastMedia &m)
{
    // Streamed from an MStream to the TV as it arrives, as the AirPlay 1 driver does.
    std::unique_ptr<MFile> f(MFSOwner::File(m.value));
    if (!f) return CastResult::Fail("image not found");
    auto s = f->getSourceStream(std::ios_base::in);
    if (!s || !s->isOpen()) return CastResult::Fail("image not found");
    struct Sequential
    {
        MStream *s;
        ~Sequential() { s->setSequentialAccess(false); }
    } sequential{s.get()};
    s->setSequentialAccess(true);
    const size_t length = s->size();
    if (length == 0) return CastResult::Fail("image size unknown");
    uint8_t *first = (uint8_t *)malloc(AP2_PHOTO_CHUNK);
    if (!first) return CastResult::Fail("out of memory");
    const uint32_t n = s->read(first, (uint32_t)std::min<size_t>(AP2_PHOTO_CHUNK, length));
    if (!airplayIsJpeg(first, n))
    {
        free(first);
        return CastResult::Fail("airplay shows jpeg images only");
    }
    const int64_t deadline = nowMs() + AP2_PHOTO_MS;
    CastResult r = acquire(deadline);
    if (r.ok)
    {
        sess_->acquireIO();
        r = sess_->photo(*s, length, first, n, deadline);
        sess_->releaseIO();
    }
    free(first);
    if (!stillBusy(r)) last_image_ = r.ok; // a photo that failed has ended the old one too
    if (r.ok) last_image_src_ = m.value;
    return r;
}

// What became of the YouTube link last opened on each TV. Kept here because a program may open one
// channel for every command.
static std::mutex s_watch_mutex;
static std::map<std::string, YouTubeWatch> s_watches;

static bool watching(const std::string &ip)
{
    std::lock_guard<std::mutex> l(s_watch_mutex);
    auto it = s_watches.find(ip);
    return it != s_watches.end() && it->second.active();
}

static void beginWatch(const std::string &ip, const MrpPlaying &before)
{
    std::lock_guard<std::mutex> l(s_watch_mutex);
    if (!s_watches.count(ip) && s_watches.size() >= AP2_WATCH_MAX)
    {
        auto it = std::find_if(s_watches.begin(), s_watches.end(),
                               [](const std::pair<const std::string, YouTubeWatch> &w) { return !w.second.active(); });
        s_watches.erase(it == s_watches.end() ? s_watches.begin() : it);
    }
    s_watches[ip].begin(before, nowMs());
}

// True when its video had been seen.
static bool endWatch(const std::string &ip)
{
    std::lock_guard<std::mutex> l(s_watch_mutex);
    auto it = s_watches.find(ip);
    if (it == s_watches.end()) return false;
    const bool seen = it->second.seen();
    s_watches.erase(it);
    return seen;
}

// When the status may try again to reach a TV whose MRP connection could not be opened: a program
// that polls would otherwise wait for a failing attempt every time.
static std::map<std::string, int64_t> s_mrp_retry; // under s_watch_mutex

static bool mrpWaits(const std::string &ip)
{
    std::lock_guard<std::mutex> l(s_watch_mutex);
    auto it = s_mrp_retry.find(ip);
    return it != s_mrp_retry.end() && nowMs() < it->second;
}

static void mrpOpened(const std::string &ip, const CastResult &r)
{
    if (stillBusy(r)) return;
    std::lock_guard<std::mutex> l(s_watch_mutex);
    if (r.ok) s_mrp_retry.erase(ip);
    else s_mrp_retry[ip] = nowMs() + AP2_MRP_RETRY_MS;
}

static CastStatus watchStatus(const std::string &ip, const MrpPlaying *p)
{
    std::lock_guard<std::mutex> l(s_watch_mutex);
    auto it = s_watches.find(ip);
    return it == s_watches.end() ? CastStatus() : it->second.status(p, nowMs());
}

static bool youtubeInFront(const MrpPlaying &p)
{
    // At the profile picker the app says paused, with no video.
    return p.app == YOUTUBE_APP && p.hasItem() && (p.state == CastState::Playing || p.state == CastState::Paused);
}

// The Companion port per TV. It changes when the TV restarts, so a failed connection drops it.
static std::mutex s_port_mutex;
static std::map<std::string, uint16_t> s_companion_ports;

static uint16_t companionPort(const std::string &ip, int64_t deadline_ms)
{
    {
        std::lock_guard<std::mutex> l(s_port_mutex);
        auto it = s_companion_ports.find(ip);
        if (it != s_companion_ports.end()) return it->second;
    }
    if (nowMs() + AP2_PORT_WORST_MS >= deadline_ms) return 0;
    const uint16_t port = castFindServicePort("_companion-link", ip, AP2_PORT_LOOKUP_MS);
    if (!port) return 0;
    std::lock_guard<std::mutex> l(s_port_mutex);
    s_companion_ports[ip] = port;
    return port;
}

static void forgetCompanionPort(const std::string &ip)
{
    std::lock_guard<std::mutex> l(s_port_mutex);
    s_companion_ports.erase(ip);
}

CastResult AppleTvOsDriver::openRemote(int64_t deadline_ms)
{
    auto s = SessionBroker::obtain<AirPlay2RemoteSession>(dev_.ip, dev_.port ? dev_.port : 7000,
                                                          std::min<uint32_t>(leftMs(deadline_ms), AP2_REPLY_MS));
    if (!s)
    {
        const CastResult r = CastResult::Fail("no response");
        mrpOpened(dev_.ip, r);
        return r;
    }
    if (s != remote_)
    {
        s->hold();
        if (remote_) remote_->unhold();
        remote_ = s;
    }
    if (!s->setDevice(dev_, deadline_ms)) return CastResult::Fail("busy");
    const CastResult r = s->openRemote(deadline_ms);
    mrpOpened(dev_.ip, r);
    return r;
}

CastResult AppleTvOsDriver::playYouTube(const std::string &id)
{
    const int64_t deadline = nowMs() + AP2_YOUTUBE_MS;
    CastResult r = acquire(deadline);
    if (!r.ok) return r;
    HapIdentity me;
    HapPeer peer;
    const Airplay2Pairing pairing = airplay2FindPairing(dev_, me, peer);
    if (pairing == Airplay2Pairing::NotReady) return CastResult::Fail("pairing store not ready, try again");
    bool paired = pairing == Airplay2Pairing::Found;
    MrpPlaying before;
    if (paired)
    {
        if (!companionPort(dev_.ip, deadline))
        {
            wipeIdentity(me);
            return CastResult::Fail(COMPANION_NOT_OPENED);
        }
        // Open before the link is, so that no status is missed. Only its pair-verify can tell that
        // the TV has forgotten us; without MRP for another reason the link opens all the same.
        const int64_t by = std::min<int64_t>(deadline, nowMs() + AP2_MRP_MS);
        r = openRemote(by);
        paired = r.ok || r.error != AP2_UNPAIRED;
        if (r.ok) remote_->app(YOUTUBE_APP, before, by);
    }
    if (!paired)
    {
        wipeIdentity(me);
        sess_->acquireIO();
        r = sess_->startPin(deadline);
        sess_->releaseIO();
        if (!stillBusy(r))
        {
            last_image_ = false;
            endWatch(dev_.ip);
        }
        return r;
    }
    r = CastResult::Fail(COMPANION_NOT_OPENED);
    for (int attempt = 0; attempt < 2 && nowMs() < deadline; attempt++)
    {
        const uint16_t port = companionPort(dev_.ip, deadline);
        if (!port) break;
        CompanionLink link(dev_.ip, port);
        std::string err;
        if (link.open(me, peer, err, deadline))
        {
            r = sess_->stop(deadline); // our own video or picture would stay in front
            if (!r.ok) break;
            last_image_ = false;
            r = link.openYouTube(id, deadline);
            if (r.ok) beginWatch(dev_.ip, before);
            break;
        }
        // A refusal here never touches the stored pairing: only AirPlay's own verify drops it.
        r = CastResult::Fail(err);
        forgetCompanionPort(dev_.ip);
        if (link.connected()) break; // not a stale port; another lookup waits for the next play
    }
    wipeIdentity(me);
    return r;
}

CastResult AppleTvOsDriver::youtubeRate(bool play)
{
    const int64_t deadline = nowMs() + AP2_COMMAND_MS;
    CastResult r = openRemote(deadline);
    MrpPlaying p;
    if (r.ok) r = remote_->playing(p, deadline);
    if (!r.ok) return r;
    // A command goes to the app in front, which may be another one by now.
    if (!youtubeInFront(p)) return CastResult::Fail("nothing playing");
    return remote_->send(play ? MrpCommand::Play : MrpCommand::Pause, -1, deadline);
}

CastResult AppleTvOsDriver::youtubeStop()
{
    const int64_t deadline = nowMs() + AP2_COMMAND_MS;
    auto runs = [](const MrpPlaying &p) { return youtubeInFront(p) && p.state == CastState::Playing; };
    MrpPlaying p;
    CastResult r = openRemote(deadline);
    if (r.ok) r = remote_->playing(p, deadline);
    const bool ran = r.ok && runs(p);
    // At the picker, or paused, there is nothing to stop.
    if (ran)
    {
        // The YouTube app of tvOS 27.4 refuses Stop, so it is paused.
        r = remote_->send(MrpCommand::Stop, -1, deadline);
        const int64_t until = std::min<int64_t>(deadline, nowMs() + 1000);
        while (r.ok && runs(p) && nowMs() < until)
        {
            vTaskDelay(pdMS_TO_TICKS(100));
            r = remote_->playing(p, deadline);
        }
        if (r.ok ? runs(p) : r.error == MRP_REFUSED) r = remote_->send(MrpCommand::Pause, -1, deadline);
        if (!r.ok && r.error == MRP_REFUSED) return r;
    }
    if (stillBusy(r)) return r;
    // Without a connection the watch ends too, or nothing could free the channel from it. The error
    // says that a video may still play; when none was seen there is nothing to tell.
    const bool seen = endWatch(dev_.ip) || ran;
    return r.ok || seen ? r : CastResult::Ok();
}

CastResult AppleTvOsDriver::seek(int64_t offset, bool relative)
{
    if (last_image_) return CastResult::Fail("not supported for images");
    const int64_t deadline = nowMs() + AP2_COMMAND_MS;
    const char *mine = YOUTUBE_APP;
    CastResult r;
    if (!watching(dev_.ip))
    {
        r = acquire(deadline);
        if (!r.ok) return r;
        bool own = false;
        if (!sess_->ownPlayback(own, deadline)) return CastResult::Fail("busy");
        if (!own) return CastResult::Fail("nothing playing");
        mine = AIRPLAY_APP;
    }
    r = openRemote(deadline);
    MrpPlaying p;
    if (r.ok) r = remote_->playing(p, deadline);
    // A connection just opened may not have told the app's time yet.
    const int64_t wait_until = deadline - AP2_SEEK_SEND_MS;
    // An app in front with no video (profile picker, still loading) will not
    // get one by waiting: answer "nothing playing" at once.
    while (r.ok && nowMs() < wait_until && !(p.app == mine && strcmp(mine, YOUTUBE_APP) == 0 && !p.hasItem()) &&
           !(p.app == mine && (p.state == CastState::Playing || p.state == CastState::Paused) && p.duration != -1 &&
             (!relative || p.position >= 0)))
    {
        vTaskDelay(pdMS_TO_TICKS(100));
        r = remote_->playing(p, deadline);
    }
    if (!r.ok) return r;
    std::string err;
    const int32_t target = mrpSeekTarget(p, mine, (int32_t)std::max<int64_t>(INT32_MIN, std::min<int64_t>(INT32_MAX, offset)),
                                         relative, err);
    if (target < 0) return CastResult::Fail(err);
    Debug_printv("airplay2 %s: seek %s to %d", dev_.ip.c_str(), mine, (int)target);
    return remote_->send(MrpCommand::SeekTo, target, deadline);
}

CastResult AppleTvOsDriver::play(const CastMedia &m)
{
    notice_.clear();
    if (m.kind == CastMedia::YouTube) return playYouTube(m.value);
    if (m.media == CastKind::Image)
    {
        CastResult r = showPhoto(m);
        if (r.ok) endWatch(dev_.ip); // one that failed may not have reached the TV
        return r;
    }
    const int64_t deadline = nowMs() + AP2_PLAY_MS;
    CastResult r = acquire(deadline);
    if (r.ok)
    {
        sess_->acquireIO();
        r = sess_->play(m.value, deadline);
        sess_->releaseIO();
    }
    if (!stillBusy(r))
    {
        last_image_ = false;
        endWatch(dev_.ip);
    }
    return r;
}

CastResult AppleTvOsDriver::pause()
{
    if (watching(dev_.ip)) return youtubeRate(false);
    if (last_image_) return CastResult::Fail("not supported for images");
    const int64_t deadline = nowMs() + AP2_COMMAND_MS;
    CastResult r = acquire(deadline);
    if (!r.ok) return r;
    sess_->acquireIO();
    r = sess_->setRate(0.0, deadline);
    sess_->releaseIO();
    return r;
}

CastResult AppleTvOsDriver::resume()
{
    if (watching(dev_.ip)) return youtubeRate(true);
    if (last_image_) return CastResult::Fail("not supported for images");
    const int64_t deadline = nowMs() + AP2_COMMAND_MS;
    CastResult r = acquire(deadline);
    if (!r.ok) return r;
    sess_->acquireIO();
    r = sess_->setRate(1.0, deadline);
    sess_->releaseIO();
    return r;
}

CastResult AppleTvOsDriver::stop()
{
    notice_.clear();
    if (watching(dev_.ip)) return youtubeStop();
    const int64_t deadline = nowMs() + AP2_COMMAND_MS;
    CastResult r = acquire(deadline);
    if (r.ok) r = sess_->stop(deadline);
    if (!stillBusy(r)) last_image_ = false;
    return r;
}

CastResult AppleTvOsDriver::status(CastStatus &st)
{
    if (!notice_.empty())
    {
        st = CastStatus();
        st.source = notice_;
        notice_.clear();
        return CastResult::Ok();
    }
    if (watching(dev_.ip))
    {
        const int64_t deadline = nowMs() + AP2_COMMAND_MS;
        CastResult r = mrpWaits(dev_.ip) ? CastResult::Fail("no response") : openRemote(deadline);
        MrpPlaying p;
        if (r.ok) r = remote_->app(YOUTUBE_APP, p, deadline);
        if (stillBusy(r)) return r;
        st = watchStatus(dev_.ip, r.ok ? &p : nullptr);
        return CastResult::Ok();
    }
    if (last_image_)
    {
        st = CastStatus();
        st.state = CastState::Playing;
        st.source = last_image_src_;
        return CastResult::Ok();
    }
    const int64_t deadline = nowMs() + AP2_COMMAND_MS;
    CastResult r = acquire(deadline);
    if (!r.ok) return r;
    sess_->acquireIO();
    r = sess_->info(st, deadline);
    sess_->releaseIO();
    return r;
}

CastResult AppleTvOsDriver::pair(const std::string &pin)
{
    notice_.clear();
    // pin-start shares the play budget; M1-M6 (two 3072-bit modexps) get their own.
    const int64_t deadline = nowMs() + (pin.empty() ? AP2_PLAY_MS : AP2_PAIR_MS);
    CastResult r = acquire(deadline);
    if (!r.ok) return r;
    sess_->acquireIO();
    r = pin.empty() ? sess_->startPin(deadline) : sess_->finishPair(pin, deadline);
    sess_->releaseIO();
    // A pair that was turned away before it used the connection leaves the picture up.
    if (pin.empty() ? !stillBusy(r) : !sess_->isConnected()) last_image_ = false;
    if (r.ok) notice_ = "paired";
    return r;
}

std::shared_ptr<CastDriver> makeAppleTvOsDriver(const CastDevice &dev)
{
    return std::make_shared<AppleTvOsDriver>(dev);
}

#endif // MEATLOAF-GATE
