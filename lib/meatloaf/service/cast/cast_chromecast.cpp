// cast:// driver: Chromecast (CastV2 over TLS). Protocol notes are in cast_drivers.h.
// MEATLOAF-GATE
#if !defined(DISABLE_CAST) && !defined(MIN_CONFIG)

#include "cast_chromecast.h"
#include "cast_drivers.h"

#include "../../../../include/debug.h"

#include <esp_timer.h>

#include <algorithm>

#define CC_PORT 8009
#define CC_REPLY_MS 3000   // every wait for one reply
#define CC_COMMAND_MS 5000 // a control or status command, all steps together
#define CC_PLAY_MS 9000    // play: connect, launch the receiver app, load
#define CC_KEEPALIVE_MS 5000
#define CC_SILENCE_MS 15000 // the receiver PINGs every 5 s; three missed means it is gone

static int64_t nowMs() { return esp_timer_get_time() / 1000; }

// One reply wait: never past the command's deadline, never more than CC_REPLY_MS.
static int64_t replyBy(int64_t deadline_ms) { return std::min(deadline_ms, nowMs() + CC_REPLY_MS); }

static uint32_t leftMs(int64_t deadline_ms)
{
    int64_t l = deadline_ms - nowMs();
    return l < 100 ? 100 : (uint32_t)l;
}

/********************************************************
 * ChromecastMSession
 ********************************************************/

ChromecastMSession::ChromecastMSession(std::string host, uint16_t port) : TCPSMSession(host, port)
{
    // Must be spelled exactly as SessionBroker::obtain() spells it.
    key = getScheme() + "://" + host + ":" + std::to_string(port);
    keep_alive_interval = CC_KEEPALIVE_MS;
    connect_timeout_ms = CC_REPLY_MS;
    mutex_ = xSemaphoreCreateRecursiveMutex();
}

ChromecastMSession::~ChromecastMSession()
{
    // Nothing else can reach a session being destroyed, so the wait is immediate.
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

bool ChromecastMSession::lock(uint32_t wait_ms)
{
    TickType_t t = wait_ms == UINT32_MAX ? portMAX_DELAY : pdMS_TO_TICKS(wait_ms);
    return mutex_ && xSemaphoreTakeRecursive(mutex_, t) == pdTRUE;
}

void ChromecastMSession::unlock()
{
    if (mutex_) xSemaphoreGiveRecursive(mutex_);
}

void ChromecastMSession::resetProtocol()
{
    rx_.clear();
    receiver_open_ = false;
    joined_.clear();
    last_rx_ms_ = nowMs();
}

void ChromecastMSession::drop()
{
    TCPMSession::disconnect();
    resetProtocol();
}

bool ChromecastMSession::connect()
{
    if (!lock(CC_REPLY_MS)) return connected;
    bool ok = connected;
    if (!ok)
    {
        resetProtocol();
        ok = TCPSMSession::connect();
        last_rx_ms_ = nowMs();
        // A command may have shortened the bound to what it had left; the broker's own
        // reconnects (keep-alive failure) must not inherit that.
        connect_timeout_ms = CC_REPLY_MS;
    }
    unlock();
    return ok;
}

void ChromecastMSession::disconnect()
{
    // Called by the broker while it holds its own lock: do not wait long. A session this misses
    // is closed by its destructor when the last holder lets go.
    if (!lock(500)) return;
    drop();
    unlock();
}

bool ChromecastMSession::keep_alive()
{
    // A command is using the connection, which proves it alive.
    if (!lock(0)) return true;
    // A session that has dropped is NOT reconnected from here: this runs on the
    // 8 KB broker task, which cannot hold a TLS handshake. Reporting it healthy
    // lets the broker's next pass dispose it (!isConnected), and the next command
    // obtains a fresh one on the IEC task.
    if (!connected)
    {
        unlock();
        return true;
    }
    bool ok = false;
    if (connected && socket()->isOpen())
    {
        const int64_t until = nowMs() + 1000;
        ok = true;
        // After a (re)connect nothing has opened the virtual connection yet; a PING outside one
        // is ignored and the receiver would go silent until the silence check drops us again.
        if (!receiver_open_)
        {
            CastV2Message c{SENDER, RECEIVER, CC_NS_CONNECTION, ccTypePayload("CONNECT")};
            ok = send(c, until);
            receiver_open_ = ok;
        }
        CastV2Message ping{SENDER, RECEIVER, CC_NS_HEARTBEAT, ccTypePayload("PING")};
        if (ok) ok = send(ping, until);
        // Drain what is waiting, bounded even if frames keep arriving.
        const int64_t drain_until = nowMs() + 200;
        CastV2Message m;
        while (ok && nowMs() < drain_until && receive(m, 0) == Rx::Frame) {}
        if (connected && nowMs() - last_rx_ms_ > CC_SILENCE_MS)
        {
            Debug_printv("chromecast %s: no traffic for %lld ms, dropping", host.c_str(),
                         (long long)(nowMs() - last_rx_ms_));
            drop();
        }
        // Dropped above: still "healthy" to the broker (see top), which disposes it.
        ok = true;
    }
    else
    {
        drop(); // socket gone behind our back; let the broker dispose it
        ok = true;
    }
    if (ok && connected) updateActivity();
    unlock();
    return ok;
}

int32_t ChromecastMSession::nextRequestId()
{
    int32_t id = next_id_.load(std::memory_order_relaxed);
    int32_t next;
    do
        next = id >= INT32_MAX - 1 ? 1 : id + 1;
    while (!next_id_.compare_exchange_weak(id, next, std::memory_order_relaxed));
    return id;
}

bool ChromecastMSession::send(const CastV2Message &msg, int64_t deadline_ms)
{
    if (!lock(leftMs(deadline_ms))) return false;
    bool ok = false;
    if (connected && socket()->isOpen())
    {
        std::string bytes = castV2Encode(msg);
        socket()->setTLSWriteTimeout(leftMs(deadline_ms));
        size_t n = socket()->write(bytes.data(), bytes.size());
        ok = (n == bytes.size());
        if (!ok) drop();
    }
    unlock();
    return ok;
}

void ChromecastMSession::handle(const CastV2Message &m, int64_t deadline_ms)
{
    if (m.ns == CC_NS_HEARTBEAT)
    {
        if (ccMessageType(m.payload) == "PING")
        {
            CastV2Message pong{m.dest, m.source, CC_NS_HEARTBEAT, ccTypePayload("PONG")};
            send(pong, std::min(nowMs() + 1000, deadline_ms));
        }
    }
    else if (m.ns == CC_NS_CONNECTION)
    {
        if (ccMessageType(m.payload) == "CLOSE")
        {
            if (m.source == RECEIVER) receiver_open_ = false;
            if (m.source == joined_) joined_.clear();
        }
    }
}

ChromecastMSession::Rx ChromecastMSession::receive(CastV2Message &out, int64_t deadline_ms)
{
    if (!lock(leftMs(deadline_ms))) return Rx::Timeout;
    Rx r = Rx::Timeout;
    for (;;)
    {
        int f = castV2TakeFrame(rx_, out);
        if (f < 0)
        {
            Debug_printv("chromecast %s: bad frame, dropping", host.c_str());
            drop();
            r = Rx::Dead;
            break;
        }
        if (f == 1)
        {
            last_rx_ms_ = nowMs();
            handle(out, deadline_ms);
            r = Rx::Frame;
            break;
        }
        if (!connected || !socket()->isOpen())
        {
            drop();
            r = Rx::Dead;
            break;
        }
        char buf[512];
        int n = socket()->read(buf, sizeof(buf));
        if (n > 0)
        {
            rx_.append(buf, (size_t)n);
            continue;
        }
        if (n == (int)_MEAT_NO_DATA_AVAIL)
        {
            if (nowMs() >= deadline_ms) break; // Timeout
            vTaskDelay(1);
            continue;
        }
        drop(); // 0 = closed by the peer, anything else = not open
        r = Rx::Dead;
        break;
    }
    unlock();
    return r;
}

bool ChromecastMSession::request(const CastV2Message &msg, int32_t request_id, std::string &reply,
                                 int64_t deadline_ms)
{
    last_error_ = "no response";
    if (!lock(leftMs(deadline_ms))) return false;
    bool ok = send(msg, deadline_ms);
    while (ok)
    {
        // Frames that are not the reply must not keep the wait going past its deadline.
        if (nowMs() >= deadline_ms)
        {
            ok = false;
            break;
        }
        CastV2Message m;
        if (receive(m, deadline_ms) != Rx::Frame)
        {
            ok = false;
            break;
        }
        int k = ccMatchReply(msg, request_id, m);
        if (k < 0)
        {
            last_error_ = msg.dest == RECEIVER ? "receiver closed" : "app closed";
            ok = false;
            break;
        }
        if (k > 0)
        {
            reply = m.payload;
            last_error_.clear();
            break;
        }
    }
    unlock();
    return ok;
}

bool ChromecastMSession::ensureReceiver(int64_t deadline_ms)
{
    if (!lock(leftMs(deadline_ms))) return false;
    bool ok = true;
    if (!connected)
    {
        connect_timeout_ms = leftMs(deadline_ms);
        ok = connect();
    }
    if (ok && !receiver_open_)
    {
        CastV2Message c{SENDER, RECEIVER, CC_NS_CONNECTION, ccTypePayload("CONNECT")};
        ok = send(c, deadline_ms);
        receiver_open_ = ok;
    }
    unlock();
    return ok;
}

bool ChromecastMSession::join(const std::string &transport, int64_t deadline_ms)
{
    if (!lock(leftMs(deadline_ms))) return false;
    bool ok = true;
    if (joined_ != transport)
    {
        CastV2Message c{SENDER, transport, CC_NS_CONNECTION, ccTypePayload("CONNECT")};
        ok = send(c, deadline_ms);
        if (ok) joined_ = transport;
    }
    unlock();
    return ok;
}

/********************************************************
 * ChromecastDriver
 ********************************************************/

// Holds the session for one whole command: the lock (so the keep-alive drain cannot swallow a
// reply this command waits for) and the I/O count (so the broker neither keep-alives nor
// disconnects it meanwhile).
class ChromecastDriver::Guard
{
public:
    Guard(ChromecastMSession *s, int64_t deadline_ms) : s_(s)
    {
        if (s_)
        {
            s_->acquireIO();
            ok_ = s_->lock(leftMs(deadline_ms));
            if (!ok_) s_->releaseIO();
        }
    }
    ~Guard()
    {
        if (ok_)
        {
            s_->unlock();
            s_->releaseIO();
        }
    }
    bool ok() const { return ok_; }

private:
    ChromecastMSession *s_;
    bool ok_ = false;
};

ChromecastDriver::~ChromecastDriver()
{
    if (sess_) sess_->unhold();
}

CastResult ChromecastDriver::acquire(int64_t deadline_ms)
{
    auto s = SessionBroker::obtain<ChromecastMSession>(dev_.ip, dev_.port ? dev_.port : CC_PORT,
                                                       std::min<uint32_t>(leftMs(deadline_ms), CC_REPLY_MS));
    if (!s) return CastResult::Fail("no response");
    // The broker may not have disposed a dropped session yet; bring it back here.
    if (!s->isConnected())
    {
        s->connect_timeout_ms = std::min<uint32_t>(leftMs(deadline_ms), CC_REPLY_MS);
        if (!s->connect()) return CastResult::Fail("no response");
    }
    if (s != sess_)
    {
        s->hold();
        if (sess_) sess_->unhold();
        sess_ = s;
    }
    return CastResult::Ok();
}

CastResult ChromecastDriver::receiverStatus(CcReceiver &r, int64_t deadline_ms)
{
    int32_t id = sess_->nextRequestId();
    CastV2Message m{ChromecastMSession::SENDER, ChromecastMSession::RECEIVER, CC_NS_RECEIVER, ccGetStatusPayload(id)};
    std::string reply;
    if (!sess_->request(m, id, reply, replyBy(deadline_ms))) return CastResult::Fail(sess_->lastError());
    std::string err = ccReplyError(reply);
    if (!err.empty()) return CastResult::Fail(err);
    if (!ccParseReceiverStatus(reply, r)) return CastResult::Fail("bad response");
    return CastResult::Ok();
}

// Receiver status, then the running app's media status. A phone's cast is joined and reported
// like our own; only a receiver with no media application reports idle.
CastResult ChromecastDriver::mediaStatus(CastStatus &st, int64_t deadline_ms)
{
    CcReceiver r;
    CastResult res = receiverStatus(r, deadline_ms);
    if (!res.ok) return res;
    if (r.idle || !r.media || r.transport_id.empty())
    {
        transport_.clear();
        media_session_id_ = -1;
        st = CastStatus();
        return CastResult::Ok();
    }
    transport_ = r.transport_id;
    if (!sess_->join(transport_, deadline_ms)) return CastResult::Fail("no response");
    int32_t id = sess_->nextRequestId();
    CastV2Message m{ChromecastMSession::SENDER, transport_, CC_NS_MEDIA, ccMediaPayload("GET_STATUS", id, -1)};
    std::string reply;
    if (!sess_->request(m, id, reply, replyBy(deadline_ms))) return CastResult::Fail(sess_->lastError());
    std::string err = ccReplyError(reply);
    if (!err.empty()) return CastResult::Fail(err);
    CastStatus s;
    if (!ccUpdateMedia(reply, s, media_session_id_)) return CastResult::Fail("bad response");
    st = s;
    return CastResult::Ok();
}

CastResult ChromecastDriver::status(CastStatus &st)
{
    const int64_t deadline = nowMs() + CC_COMMAND_MS;
    CastResult r = acquire(deadline);
    if (!r.ok) return r;
    Guard g(sess_.get(), deadline);
    if (!g.ok()) return CastResult::Fail("busy");
    if (!sess_->ensureReceiver(deadline)) return CastResult::Fail("no response");
    return mediaStatus(st, deadline);
}

CastResult ChromecastDriver::control(const char *type, bool relative, int32_t sec)
{
    const int64_t deadline = nowMs() + CC_COMMAND_MS;
    CastResult r = acquire(deadline);
    if (!r.ok) return r;
    Guard g(sess_.get(), deadline);
    if (!g.ok()) return CastResult::Fail("busy");
    if (!sess_->ensureReceiver(deadline)) return CastResult::Fail("no response");

    // Always ask first: the media session may have ended or been replaced by another sender
    // since the last command, and a relative seek needs the position as it is now.
    CastStatus st;
    r = mediaStatus(st, deadline);
    if (!r.ok) return r;
    if (media_session_id_ < 0) return CastResult::Fail("nothing playing");

    int32_t id = sess_->nextRequestId();
    std::string payload;
    if (relative)
    {
        if (st.position < 0) return CastResult::Fail("position unknown");
        payload = ccSeekPayload(id, media_session_id_, ccSeekTarget(st.position, sec, st.duration));
    }
    else if (std::string(type) == "NEXT" || std::string(type) == "PREV")
        payload = ccQueueJumpPayload(id, media_session_id_, std::string(type) == "NEXT" ? 1 : -1);
    else if (std::string(type) == "SEEK")
        payload = ccSeekPayload(id, media_session_id_, sec);
    else
        payload = ccMediaPayload(type, id, media_session_id_);

    CastV2Message m{ChromecastMSession::SENDER, transport_, CC_NS_MEDIA, payload};
    std::string reply;
    if (!sess_->request(m, id, reply, replyBy(deadline))) return CastResult::Fail(sess_->lastError());
    std::string err = ccReplyError(reply);
    if (!err.empty()) return CastResult::Fail(err);
    CastStatus after;
    ccUpdateMedia(reply, after, media_session_id_);
    return CastResult::Ok();
}

// The receiver's volume is the device's own (not the media's), so it needs no media session.
CastResult ChromecastDriver::receiverCommand(const std::string &payload, int32_t id, int64_t deadline_ms)
{
    CastV2Message m{ChromecastMSession::SENDER, ChromecastMSession::RECEIVER, CC_NS_RECEIVER, payload};
    std::string reply;
    if (!sess_->request(m, id, reply, replyBy(deadline_ms))) return CastResult::Fail(sess_->lastError());
    std::string err = ccReplyError(reply);
    return err.empty() ? CastResult::Ok() : CastResult::Fail(err);
}

CastResult ChromecastDriver::volume(bool relative, int32_t v)
{
    const int64_t deadline = nowMs() + CC_COMMAND_MS;
    CastResult r = acquire(deadline);
    if (!r.ok) return r;
    Guard g(sess_.get(), deadline);
    if (!g.ok()) return CastResult::Fail("busy");
    if (!sess_->ensureReceiver(deadline)) return CastResult::Fail("no response");
    int32_t level = v;
    if (relative)
    {
        CcReceiver rs;
        r = receiverStatus(rs, deadline);
        if (!r.ok) return r;
        if (rs.volume < 0) return CastResult::Fail("volume unknown");
        level = rs.volume + v;
    }
    int32_t id = sess_->nextRequestId();
    return receiverCommand(ccVolumePayload(id, level), id, deadline);
}

CastResult ChromecastDriver::setMuted(bool muted)
{
    const int64_t deadline = nowMs() + CC_COMMAND_MS;
    CastResult r = acquire(deadline);
    if (!r.ok) return r;
    Guard g(sess_.get(), deadline);
    if (!g.ok()) return CastResult::Fail("busy");
    if (!sess_->ensureReceiver(deadline)) return CastResult::Fail("no response");
    int32_t id = sess_->nextRequestId();
    return receiverCommand(ccMutePayload(id, muted), id, deadline);
}

CastResult ChromecastDriver::play(const CastMedia &media)
{
    if (media.kind == CastMedia::YouTube) return CastResult::Fail("youtube not supported on chromecast yet");

    const int64_t deadline = nowMs() + CC_PLAY_MS;
    CastResult res = acquire(deadline);
    if (!res.ok) return res;
    Guard g(sess_.get(), deadline);
    if (!g.ok()) return CastResult::Fail("busy");
    if (!sess_->ensureReceiver(replyBy(deadline))) return CastResult::Fail("no response");

    CcReceiver r;
    res = receiverStatus(r, deadline);
    if (!res.ok) return res;

    if (r.app_id != CC_APP_DEFAULT_MEDIA || r.transport_id.empty())
    {
        int32_t id = sess_->nextRequestId();
        CastV2Message m{ChromecastMSession::SENDER, ChromecastMSession::RECEIVER, CC_NS_RECEIVER,
                        ccLaunchPayload(id, CC_APP_DEFAULT_MEDIA)};
        std::string reply;
        if (!sess_->request(m, id, reply, replyBy(deadline))) return CastResult::Fail(sess_->lastError());
        std::string err = ccReplyError(reply);
        if (!err.empty()) return CastResult::Fail(err);
        if (!ccParseReceiverStatus(reply, r)) return CastResult::Fail("bad response");
        // The reply can arrive before the app has a transport; later RECEIVER_STATUS
        // broadcasts carry it. That wait gets its own reply bound, still inside the play budget.
        const int64_t until = replyBy(deadline);
        while (r.app_id != CC_APP_DEFAULT_MEDIA || r.transport_id.empty())
        {
            if (nowMs() >= until) return CastResult::Fail("launch failed");
            CastV2Message f;
            if (sess_->receive(f, until) != ChromecastMSession::Rx::Frame) return CastResult::Fail("launch failed");
            if (f.ns == CC_NS_RECEIVER && ccMessageType(f.payload) == "RECEIVER_STATUS")
            {
                CcReceiver n;
                if (ccParseReceiverStatus(f.payload, n)) r = n;
            }
        }
    }

    transport_ = r.transport_id;
    if (!sess_->join(transport_, deadline)) return CastResult::Fail("no response");

    std::string ct = media.content_type;
    if (ct.empty()) ct = media.audio ? "audio/mpeg" : "video/mp4";
    int32_t id = sess_->nextRequestId();
    CastV2Message m{ChromecastMSession::SENDER, transport_, CC_NS_MEDIA,
                    ccLoadPayload(id, r.session_id, media.value, ct)};
    std::string reply;
    if (!sess_->request(m, id, reply, replyBy(deadline))) return CastResult::Fail(sess_->lastError());
    std::string err = ccReplyError(reply);
    if (!err.empty()) return CastResult::Fail(err);
    CastStatus st;
    if (!ccUpdateMedia(reply, st, media_session_id_) || media_session_id_ < 0)
        return CastResult::Fail("load failed");
    // The reply usually says LOADING; a fetch that fails (404, bad format) only shows up after it,
    // and the receiver then drops the session, so a later status would just read idle. Wait for the
    // outcome within the play budget; a load still running at the deadline counts as started.
    int k = ccLoadProgress(reply, id, err);
    while (k == 0 && nowMs() < deadline)
    {
        CastV2Message f;
        if (sess_->receive(f, deadline) != ChromecastMSession::Rx::Frame) break;
        if (f.ns == CC_NS_MEDIA) k = ccLoadProgress(f.payload, id, err);
    }
    if (k < 0)
    {
        media_session_id_ = -1;
        return CastResult::Fail(err);
    }
    return CastResult::Ok();
}

std::shared_ptr<CastDriver> makeChromecastDriver(const CastDevice &dev)
{
    return std::make_shared<ChromecastDriver>(dev);
}

#endif // DISABLE_CAST
