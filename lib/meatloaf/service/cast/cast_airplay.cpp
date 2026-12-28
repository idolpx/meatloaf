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

// cast:// driver: AirPlay 1 (Apple TV 2nd/3rd gen, no pairing). Protocol notes are in cast_drivers.h.
// MEATLOAF-GATE
#if !defined(DISABLE_CAST) && !defined(MIN_CONFIG)

#include "cast_airplay.h"
#include "cast_airplay_proto.h"
#if !defined(DISABLE_CAST) && !defined(DISABLE_AIRPLAY2) && !defined(MIN_CONFIG) // MEATLOAF-GATE
#include "cast_airplay2.h"
#endif
#include "cast_drivers.h"

#include "../../../../include/debug.h"
#include "meat_session.h"
#include "meatloaf.h"

#include <esp_random.h>
#include <esp_timer.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>

#define AIRPLAY_REPLY_MS 3000     // one reply
#define AIRPLAY_COMMAND_MS 5000   // a control or status command
#define AIRPLAY_PLAY_MS 9000      // connect + /play + waiting for the load to start
#define AIRPLAY_PLAY_POLL_MS 500
#define AIRPLAY_KEEPALIVE_MS 4000 // shorter than the receiver's HTTP idle timeout
#define AIRPLAY_RX_MAX 16384
#define AIRPLAY_PHOTO_MS 15000    // sending a photo to the receiver and its reply; starts once the image is open
#define AIRPLAY_PHOTO_CHUNK 4096

static int64_t nowMs() { return esp_timer_get_time() / 1000; }

static uint32_t leftMs(int64_t deadline_ms)
{
    int64_t l = deadline_ms - nowMs();
    return l < 100 ? 100 : (uint32_t)l;
}

static std::string makeUuid()
{
    uint8_t b[16];
    esp_fill_random(b, sizeof(b));
    b[6] = (b[6] & 0x0F) | 0x40; // version 4
    b[8] = (b[8] & 0x3F) | 0x80; // variant 1
    char s[37];
    snprintf(s, sizeof(s), "%02X%02X%02X%02X-%02X%02X-%02X%02X-%02X%02X-%02X%02X%02X%02X%02X%02X",
             b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7], b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
    return s;
}

/********************************************************
 * AirPlayMSession
 ********************************************************/

AirPlayMSession::AirPlayMSession(std::string host, uint16_t port) : TCPMSession(host, port)
{
    // Must be spelled exactly as SessionBroker::obtain() spells it.
    key = getScheme() + "://" + host + ":" + std::to_string(port);
    keep_alive_interval = AIRPLAY_KEEPALIVE_MS;
    connect_timeout_ms = AIRPLAY_REPLY_MS;
    mutex_ = xSemaphoreCreateRecursiveMutex();
    session_id_ = makeUuid();
}

AirPlayMSession::~AirPlayMSession()
{
    if (mutex_ && xSemaphoreTakeRecursive(mutex_, portMAX_DELAY) == pdTRUE)
    {
        drop();
        xSemaphoreGiveRecursive(mutex_);
    }
    else
        drop();
    if (mutex_) vSemaphoreDelete(mutex_);
    mutex_ = nullptr;
}

bool AirPlayMSession::lock(uint32_t wait_ms)
{
    TickType_t t = wait_ms == UINT32_MAX ? portMAX_DELAY : pdMS_TO_TICKS(wait_ms);
    return mutex_ && xSemaphoreTakeRecursive(mutex_, t) == pdTRUE;
}

void AirPlayMSession::unlock()
{
    if (mutex_) xSemaphoreGiveRecursive(mutex_);
}

void AirPlayMSession::setLabel(const std::string &name, const std::string &model)
{
    if (!lock(AIRPLAY_REPLY_MS)) return;
    if (name_ != name || model_ != model)
        Debug_printv("airplay %s: %s model %s", host.c_str(), name.c_str(), model.empty() ? "?" : model.c_str());
    name_ = name;
    model_ = model;
    unlock();
}

void AirPlayMSession::drop()
{
    TCPMSession::disconnect();
    rx_.clear();
}

bool AirPlayMSession::open(int64_t deadline_ms)
{
    if (connected && socket()->isOpen()) return true;
    drop();
    connect_timeout_ms = std::min<uint32_t>(leftMs(deadline_ms), AIRPLAY_REPLY_MS);
    bool ok = TCPMSession::connect();
    connect_timeout_ms = AIRPLAY_REPLY_MS;
    return ok;
}

bool AirPlayMSession::connect()
{
    if (!lock(AIRPLAY_REPLY_MS)) return connected;
    // SessionBroker::obtain() sets connect_timeout_ms to what the caller has left.
    uint32_t t = connect_timeout_ms ? std::min<uint32_t>(connect_timeout_ms, AIRPLAY_REPLY_MS) : AIRPLAY_REPLY_MS;
    bool ok = open(nowMs() + t);
    unlock();
    return ok;
}

void AirPlayMSession::disconnect()
{
    // Called by the broker under its own lock: do not wait long. A session this misses is closed
    // by its destructor when the last holder lets go.
    if (!lock(500)) return;
    drop();
    unlock();
}

void AirPlayMSession::playing(bool on, const std::string &source)
{
    // Bounded: a keep-alive holds the lock for at most one reply.
    if (!lock(AIRPLAY_REPLY_MS + 500)) return;
    failed_.clear();
    if (on)
    {
        loaded_ = false;
        source_ = source;
        if (!playing_) { hold(); playing_ = true; }
    }
    else if (playing_) { unhold(); playing_ = false; }
    unlock();
}

std::string AirPlayMSession::source()
{
    if (!lock(AIRPLAY_REPLY_MS + 500)) return "";
    std::string s = source_;
    unlock();
    return s;
}

void AirPlayMSession::settle(CastStatus &st)
{
    if (!lock(AIRPLAY_REPLY_MS + 500)) return;
    if (playing_)
    {
        if (st.duration != -1 || st.state == CastState::Playing || st.state == CastState::Paused)
            loaded_ = true;
        CastState r = airplayResolveState(st.state, loaded_);
        if (r == CastState::Idle) playing(false);
        if (r == CastState::Error)
        {
            playing(false);
            failed_ = AIRPLAY_LOAD_FAILED;
        }
    }
    if (!failed_.empty() && st.state == CastState::Idle)
    {
        st.state = CastState::Error;
        st.error = failed_;
    }
    unlock();
}

bool AirPlayMSession::keep_alive()
{
    // A command is using the connection, which proves it alive.
    if (!lock(0)) return true;
    if (playing_)
    {
        // Keeps the connection (and so the video) alive, and notices the end of playback.
        int code = 0;
        std::string body, err;
        CastStatus st;
        if (request("GET", "/playback-info", "", "", code, body, err, nowMs() + AIRPLAY_REPLY_MS) &&
            code / 100 == 2 && airplayParsePlaybackInfo(body, st))
            settle(st);
    }
    if (connected) updateActivity();
    unlock();
    // A dropped session is still "healthy": the broker disposes it (!isConnected) once nothing
    // holds it, and the next command obtains a fresh one.
    return true;
}

AirPlayMSession::Rx AirPlayMSession::receive(int &code, std::string &body, int64_t deadline_ms)
{
    for (;;)
    {
        size_t used = 0;
        if (airplayParseResponse(rx_, code, body, used))
        {
            rx_.erase(0, used);
            return Rx::Response;
        }
        if (rx_.size() > AIRPLAY_RX_MAX)
        {
            Debug_printv("airplay %s: response too large, dropping", host.c_str());
            drop();
            return Rx::Dead;
        }
        if (!connected || !socket()->isOpen())
        {
            drop();
            return Rx::Dead;
        }
        char buf[512];
        errno = 0;
        int n = socket()->read(buf, sizeof(buf));
        int e = errno;
        if (n > 0)
        {
            rx_.append(buf, (size_t)n);
            continue;
        }
        // MeatSocket reports every recv() failure as "no data"; only "try again" really is.
        if (n == (int)_MEAT_NO_DATA_AVAIL && e != 0 && e != EAGAIN && e != EWOULDBLOCK && e != EINTR)
            n = 0;
        if (n == (int)_MEAT_NO_DATA_AVAIL)
        {
            if (nowMs() >= deadline_ms) return Rx::Timeout;
            vTaskDelay(1);
            continue;
        }
        drop(); // 0 = closed by the receiver, anything else = not open
        return Rx::Dead;
    }
}

bool AirPlayMSession::request(const std::string &method, const std::string &path, const std::string &body,
                              const std::string &content_type, int &code, std::string &resp,
                              std::string &err, int64_t deadline_ms)
{
    if (!lock(leftMs(deadline_ms)))
    {
        err = "busy";
        return false;
    }
    bool ok = false;
    err = "no response";
    const std::string req = airplayRequest(method, path, session_id_, body, content_type);
    // A receiver may close an idle connection, and a request sent on it just as it closes is lost
    // unread: one fresh connection is worth trying then. A POST on a connection we had just
    // opened may already have been acted on, so only a GET is retried there.
    const bool idempotent = method == "GET";
    for (int attempt = 0; attempt < 2 && nowMs() < deadline_ms; attempt++)
    {
        const bool reused = connected && socket()->isOpen();
        if (!open(deadline_ms)) break;
        rx_.clear();
        size_t n = socket()->write(req.data(), req.size());
        if (n != req.size())
        {
            drop();
            continue;
        }
        Rx r = receive(code, resp, deadline_ms);
        if (r == Rx::Response && code < 0)
        {
            err = "bad airplay response";
            drop();
            break;
        }
        if (r == Rx::Response) { ok = true; break; }
        if (r == Rx::Timeout) { drop(); break; } // the connection's state is unknown now
        // Dead: closed before the reply arrived; retry on a new connection only if safe.
        if (!reused && !idempotent) break;
    }
    if (ok) updateActivity();
    unlock();
    return ok;
}

bool AirPlayMSession::requestStream(const std::string &method, const std::string &path,
                                    const std::string &content_type, MStream &body, size_t length,
                                    const uint8_t *first, size_t first_len, int &code, std::string &resp,
                                    std::string &err, int64_t deadline_ms)
{
    uint8_t *buf = (uint8_t *)malloc(AIRPLAY_PHOTO_CHUNK);
    if (!buf)
    {
        err = "out of memory";
        return false;
    }
    if (!lock(leftMs(deadline_ms)))
    {
        free(buf);
        err = "busy";
        return false;
    }
    bool ok = false;
    err = "no response";
    const std::string head = airplayRequestHead(method, path, session_id_, length, content_type);
    for (int attempt = 0; attempt < 2 && nowMs() < deadline_ms; attempt++)
    {
        const bool reused = connected && socket()->isOpen();
        if (!open(deadline_ms)) break;
        rx_.clear();
        // Every write is bounded by what is left of the deadline: a receiver that stops reading
        // mid-photo would otherwise block send(), and the IEC task, until lwIP gives up.
        socket()->setPlainWriteTimeout(leftMs(deadline_ms));
        if (socket()->write(head.data(), head.size()) != head.size())
        {
            drop();
            if (reused) continue; // the receiver had closed an idle connection: nothing sent yet
            break;
        }
        // From here the body is consumed and cannot be sent again.
        socket()->setPlainWriteTimeout(leftMs(deadline_ms));
        bool sent = first_len == 0 || socket()->write(first, first_len) == first_len;
        size_t done = first_len;
        while (sent && done < length)
        {
            if (nowMs() >= deadline_ms)
            {
                err = "image send timed out";
                sent = false;
                break;
            }
            uint32_t want = (uint32_t)std::min<size_t>(AIRPLAY_PHOTO_CHUNK, length - done);
            uint32_t n = body.read(buf, want);
            if (n == 0 || n > want)
            {
                err = "image read failed";
                sent = false;
                break;
            }
            socket()->setPlainWriteTimeout(leftMs(deadline_ms));
            if (socket()->write(buf, n) != n)
            {
                err = "image send failed";
                sent = false;
                break;
            }
            done += n;
        }
        if (!sent)
        {
            drop();
            break;
        }
        socket()->setPlainWriteTimeout(0); // the session's other requests keep the default
        Rx r = receive(code, resp, deadline_ms);
        if (r == Rx::Response && code < 0) err = "bad airplay response";
        if (r == Rx::Response && code >= 0) ok = true;
        else drop();
        break;
    }
    if (ok) updateActivity();
    unlock();
    free(buf);
    return ok;
}

/********************************************************
 * AirPlayDriver
 ********************************************************/

AirPlayDriver::~AirPlayDriver()
{
    if (sess_) sess_->unhold();
}

CastResult AirPlayDriver::acquire(int64_t deadline_ms)
{
    auto s = SessionBroker::obtain<AirPlayMSession>(dev_.ip, dev_.port ? dev_.port : 7000,
                                                    std::min<uint32_t>(leftMs(deadline_ms), AIRPLAY_REPLY_MS));
    if (!s) return CastResult::Fail("no response");
    if (s != sess_)
    {
        s->setLabel(dev_.name, dev_.model);
        s->hold();
        if (sess_) sess_->unhold();
        sess_ = s;
    }
    return CastResult::Ok();
}

CastResult AirPlayDriver::refused(int code, const std::string &path)
{
#if !defined(DISABLE_CAST) && !defined(DISABLE_AIRPLAY2) && !defined(MIN_CONFIG) // MEATLOAF-GATE
    // An unknown model that wants pairing is a tvOS Apple TV: toTvos() then switches to AirPlay 2.
    if ((code == 401 || code == 403 || code == 470) && dev_.model.empty()) want_tvos_ = true;
#endif
    return CastResult::Fail(airplayHttpError(code, path));
}

CastResult AirPlayDriver::call(const std::string &method, const std::string &path, int64_t deadline_ms,
                               std::string *resp, const std::string &body, const std::string &content_type)
{
    CastResult r = acquire(deadline_ms);
    if (!r.ok) return r;
    sess_->acquireIO();
    int code = 0;
    std::string out, err;
    bool ok = sess_->request(method, path, body, content_type, code, out, err, deadline_ms);
    sess_->releaseIO();
    if (!ok) return CastResult::Fail(err);
    if (code / 100 != 2)
    {
        Debug_printv("airplay %s: %s %s -> %d", dev_.ip.c_str(), method.c_str(), path.c_str(), code);
        return refused(code, path);
    }
    if (resp) *resp = out;
    return CastResult::Ok();
}

CastResult AirPlayDriver::info(CastStatus &st, int64_t deadline_ms)
{
    std::string body;
    CastResult r = call("GET", "/playback-info", deadline_ms, &body);
    if (!r.ok) return r;
    if (!airplayParsePlaybackInfo(body, st)) return CastResult::Fail("bad airplay status");
    if (sess_) sess_->settle(st);
    return CastResult::Ok();
}

CastResult AirPlayDriver::showPhoto(const CastMedia &m)
{
    // The image is read through an MStream and copied to the receiver as it arrives: never saved
    // to flash or SD, never held whole in RAM.
    std::unique_ptr<MFile> f(MFSOwner::File(m.value));
    if (!f) return CastResult::Fail("image not found");
    auto s = f->getSourceStream(std::ios_base::in);
    if (!s || !s->isOpen()) return CastResult::Fail("image not found");
    // One open-ended request for the whole image. Without it an HTTP stream fetches every chunk with
    // its own range request, which over HTTPS used up the 15 s budget on a 125 KB photo. The HTTP
    // client is shared per host, so the setting is put back on every way out.
    struct Sequential
    {
        MStream *s;
        ~Sequential() { s->setSequentialAccess(false); }
    } sequential{s.get()};
    s->setSequentialAccess(true);
    const size_t length = s->size();
    if (length == 0) return CastResult::Fail("image size unknown"); // no Content-Length: nothing to announce
    uint8_t *first = (uint8_t *)malloc(AIRPLAY_PHOTO_CHUNK);
    if (!first) return CastResult::Fail("out of memory");
    const uint32_t n = s->read(first, (uint32_t)std::min<size_t>(AIRPLAY_PHOTO_CHUNK, length));
    if (!airplayIsJpeg(first, n))
    {
        free(first);
        return CastResult::Fail("airplay shows jpeg images only");
    }
    // The budget is for the receiver, so it starts once the image is open and its first chunk is
    // in hand. Opening it is one blocking call the deadline never bounded (the HTTP client's own
    // timeouts do); counting it left a slow image server too little time to send: a Wikimedia
    // redirect over two TLS connections took 9 s of the 15.
    const int64_t deadline = nowMs() + AIRPLAY_PHOTO_MS;
    CastResult r = acquire(deadline);
    if (!r.ok)
    {
        free(first);
        return r;
    }
    const int64_t t0 = nowMs();
    int code = 0;
    std::string out, err;
    sess_->acquireIO();
    bool ok = sess_->requestStream("PUT", "/photo", "image/jpeg", *s, length, first, n, code, out, err, deadline);
    sess_->releaseIO();
    free(first);
    Debug_printv("airplay %s: photo %u bytes in %d ms: %s", dev_.ip.c_str(), (unsigned)length,
                 (int)(nowMs() - t0), ok ? std::to_string(code).c_str() : err.c_str());
    if (!ok) return CastResult::Fail(err);
    if (code / 100 != 2) return refused(code, "/photo");
    if (sess_) sess_->playing(false);
    last_image_ = true;
    last_image_src_ = m.value;
    return CastResult::Ok();
}

CastResult AirPlayDriver::playV1(const CastMedia &m)
{
    if (m.kind == CastMedia::YouTube) return CastResult::Fail("youtube not supported on airplay");
    if (m.media == CastKind::Image) return showPhoto(m);
    last_image_ = false;
    const int64_t deadline = nowMs() + AIRPLAY_PLAY_MS;
    CastResult r = call("POST", "/play", deadline, nullptr, airplayPlayBody(m.value), "text/parameters");
    if (!r.ok) return r;
    if (sess_) sess_->playing(true, m.value);
    // The load has started once a duration appears; a slow one is not an error, but an item the
    // receiver dropped (idle) is a refused link. Every poll keeps a full reply budget: a timed-out
    // request drops the connection, which would stop the video.
    while (deadline - nowMs() >= AIRPLAY_PLAY_POLL_MS + AIRPLAY_REPLY_MS)
    {
        vTaskDelay(pdMS_TO_TICKS(AIRPLAY_PLAY_POLL_MS));
        CastStatus st;
        std::string body;
        if (!call("GET", "/playback-info", deadline, &body).ok) break;
        if (!airplayParsePlaybackInfo(body, st)) continue;
        if (st.duration != -1 || st.state == CastState::Playing) break; // loaded, or a live stream
        if (st.state == CastState::Idle)
        {
            if (sess_) sess_->playing(false);
            return CastResult::Fail(AIRPLAY_LOAD_FAILED);
        }
    }
    return CastResult::Ok();
}

CastResult AirPlayDriver::pauseV1()
{
    if (last_image_) return CastResult::Fail("not supported for images");
    return call("POST", "/rate?value=0.000000", nowMs() + AIRPLAY_COMMAND_MS);
}

CastResult AirPlayDriver::resumeV1()
{
    if (last_image_) return CastResult::Fail("not supported for images");
    return call("POST", "/rate?value=1.000000", nowMs() + AIRPLAY_COMMAND_MS);
}

CastResult AirPlayDriver::stopV1()
{
    CastResult r = call("POST", "/stop", nowMs() + AIRPLAY_COMMAND_MS);
    if (r.ok && sess_) sess_->playing(false);
    if (r.ok) last_image_ = false;
    return r;
}

CastResult AirPlayDriver::seekToV1(int32_t sec)
{
    if (last_image_) return CastResult::Fail("not supported for images");
    // Absolute = relative to the current position, so a live stream is refused the same way.
    const int64_t deadline = nowMs() + AIRPLAY_COMMAND_MS;
    std::string body;
    CastResult r = call("GET", "/scrub", deadline, &body);
    if (!r.ok) return r;
    double duration = 0, position = 0;
    if (!airplayParseScrub(body, duration, position)) return CastResult::Fail("bad airplay position");
    int32_t target = airplaySeekTarget(0, duration, sec < 0 ? 0 : sec);
    if (target < 0) return CastResult::Fail("cannot seek this stream");
    return call("POST", "/scrub?position=" + std::to_string(target) + ".000000", deadline);
}

CastResult AirPlayDriver::seekByV1(int32_t sec)
{
    if (last_image_) return CastResult::Fail("not supported for images");
    const int64_t deadline = nowMs() + AIRPLAY_COMMAND_MS;
    std::string body;
    CastResult r = call("GET", "/scrub", deadline, &body);
    if (!r.ok) return r;
    double duration = 0, position = 0;
    if (!airplayParseScrub(body, duration, position)) return CastResult::Fail("bad airplay position");
    int32_t target = airplaySeekTarget(position, duration, sec);
    if (target < 0) return CastResult::Fail("cannot seek this stream");
    return call("POST", "/scrub?position=" + std::to_string(target) + ".000000", deadline);
}

CastResult AirPlayDriver::statusV1(CastStatus &st)
{
    CastResult r = info(st, nowMs() + AIRPLAY_COMMAND_MS);
    if (!r.ok) return r;
    if (st.state == CastState::Idle && last_image_)
    {
        // A photo is not playback: /playback-info reads idle while it shows.
        st = CastStatus();
        st.state = CastState::Playing;
        st.source = last_image_src_;
        return CastResult::Ok();
    }
    if (st.state != CastState::Idle && sess_) st.source = sess_->source();
    return CastResult::Ok();
}

bool AirPlayDriver::toTvos()
{
#if !defined(DISABLE_CAST) && !defined(DISABLE_AIRPLAY2) && !defined(MIN_CONFIG) // MEATLOAF-GATE
    if (!tvos_ && want_tvos_)
    {
        Debug_printv("airplay %s: needs pairing, switching to airplay 2", dev_.ip.c_str());
        tvos_ = makeAppleTvOsDriver(dev_);
        if (sess_) sess_->unhold();
        sess_.reset();
    }
#endif
    return tvos_ != nullptr;
}

// Every call: forward once switched; otherwise AirPlay 1, forwarding the same call when it is the
// one that found out the receiver needs pairing.
#define AIRPLAY_ROUTE(v1, fwd)       \
    do                               \
    {                                \
        if (toTvos()) return tvos_->fwd; \
        CastResult r_ = v1;          \
        if (toTvos()) return tvos_->fwd; \
        return r_;                   \
    } while (0)

CastResult AirPlayDriver::play(const CastMedia &m) { AIRPLAY_ROUTE(playV1(m), play(m)); }
CastResult AirPlayDriver::pause() { AIRPLAY_ROUTE(pauseV1(), pause()); }
CastResult AirPlayDriver::resume() { AIRPLAY_ROUTE(resumeV1(), resume()); }
CastResult AirPlayDriver::stop() { AIRPLAY_ROUTE(stopV1(), stop()); }
CastResult AirPlayDriver::seekTo(int32_t sec) { AIRPLAY_ROUTE(seekToV1(sec), seekTo(sec)); }
CastResult AirPlayDriver::seekBy(int32_t sec) { AIRPLAY_ROUTE(seekByV1(sec), seekBy(sec)); }
CastResult AirPlayDriver::status(CastStatus &st) { AIRPLAY_ROUTE(statusV1(st), status(st)); }

CastResult AirPlayDriver::pair(const std::string &pin)
{
#if !defined(DISABLE_CAST) && !defined(DISABLE_AIRPLAY2) && !defined(MIN_CONFIG) // MEATLOAF-GATE
    // A receiver with no model may be a tvOS Apple TV; one announced as an Apple TV 2/3 is not.
    if (dev_.model.empty()) want_tvos_ = true;
#endif
    if (toTvos()) return tvos_->pair(pin);
    return CastResult::Fail("not supported");
}

std::shared_ptr<CastDriver> makeAppleTvDriver(const CastDevice &dev)
{
#if !defined(DISABLE_CAST) && !defined(DISABLE_AIRPLAY2) && !defined(MIN_CONFIG) // MEATLOAF-GATE
    if (appleTvIsTvos(dev.model)) return makeAppleTvOsDriver(dev);
#endif
    return std::make_shared<AirPlayDriver>(dev);
}

#endif // DISABLE_CAST
