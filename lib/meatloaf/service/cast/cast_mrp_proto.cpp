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

// Derived from pyatv (MIT), pyatv/protocols/mrp and protocols/airplay/channels.py.
#if !defined(DISABLE_CAST) && !defined(DISABLE_AIRPLAY2) && !defined(MIN_CONFIG) // MEATLOAF-GATE
#include "cast_mrp_proto.h"
#include "cast_bplist.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
const size_t MRP_HEADER = 32;
const size_t MRP_FRAME_MAX = 64 * 1024;
const size_t MRP_MESSAGES_MAX = 256; // per frame
const size_t MRP_PLAYERS_MAX = 16;
const size_t MRP_RESULTS_MAX = 8;
const int64_t MRP_SEEK_HOLD_MS = 3000; // the TV reports a seek 1.7-2.3 s after it
const size_t MRP_STRING_MAX = 256;
const double MRP_DISTANT_FUTURE = 63113904000.0; // Apple's "never", in seconds since 2001
const double MRP_SECONDS_MAX = 1e9;              // callers use int32_t

bool validTime(double tv_time) { return tv_time >= 0 && tv_time < MRP_DISTANT_FUTURE; }
bool validSeconds(double s) { return s >= 0 && s <= MRP_SECONDS_MAX; }

bool readVarint(const uint8_t *&p, size_t &n, uint64_t &v)
{
    v = 0;
    for (int i = 0; i < 10 && n > 0; i++) {
        uint8_t b = *p++;
        n--;
        v |= (uint64_t)(b & 0x7F) << (7 * i);
        if (!(b & 0x80)) return true;
    }
    return false;
}

std::string pbVarint(uint64_t v)
{
    std::string o;
    for (; v > 0x7F; v >>= 7) o += (char)(v | 0x80);
    return o + (char)v;
}
std::string pbInt(uint32_t field, uint64_t v) { return pbVarint(field << 3) + pbVarint(v); }
std::string pbBytes(uint32_t field, const std::string &s)
{
    return pbVarint(field << 3 | 2) + pbVarint(s.size()) + s;
}
std::string pbDouble(uint32_t field, double d)
{
    return pbVarint(field << 3 | 1) + std::string((const char *)&d, 8);
}

// Type 1, identifier 2, unique identifier 85, then the body.
std::string pbMessage(int type, const std::string &id, uint32_t field, const std::string &body)
{
    std::string o = pbInt(1, type);
    if (!id.empty()) o += pbBytes(2, id) + pbBytes(85, id);
    return o + pbBytes(field, body);
}

std::string header(size_t size, const char *type, const char *command, uint64_t seqno)
{
    std::string h(MRP_HEADER, '\0');
    for (int i = 0; i < 4; i++) h[i] = (char)(size >> (24 - 8 * i));
    memcpy(&h[4], type, 4);
    memcpy(&h[16], command, 4);
    for (int i = 0; i < 8; i++) h[20 + i] = (char)(seqno >> (56 - 8 * i));
    return h;
}

void splitMessages(const std::string &data, std::vector<std::string> &out)
{
    const uint8_t *p = (const uint8_t *)data.data();
    size_t n = data.size();
    while (n > 0 && out.size() < MRP_MESSAGES_MAX) {
        uint64_t len = n;
        // A message starts with its type, 08. No message is 8 bytes long, so
        // this is one without a length in front.
        if (*p != 0x08 && (!readVarint(p, n, len) || len > n)) return;
        if (len > 0) out.emplace_back((const char *)p, (size_t)len);
        p += len;
        n -= (size_t)len;
    }
}

CastState stateOf(uint64_t v)
{
    switch (v) {
    case 1: // playing
    case 5: return CastState::Playing; // seeking
    case 2: // paused
    case 4: return CastState::Paused; // interrupted
    default: return CastState::Idle;
    }
}
} // namespace

// Reads the fields of one protobuf message.
struct MrpModel::Pb {
    const uint8_t *p = nullptr;
    size_t n = 0;
    // The last field read: a varint, or the bytes of any other kind.
    uint64_t v = 0;
    const uint8_t *s = nullptr;
    size_t len = 0;

    Pb() {}
    Pb(const uint8_t *data, size_t size) : p(data), n(size) {}

    // False at the end, and at the first thing that is not a field.
    bool next(uint32_t &field, int &wire)
    {
        uint64_t tag, size = 0;
        if (!readVarint(p, n, tag) || tag > UINT32_MAX || tag < 8) return false;
        field = (uint32_t)tag >> 3;
        wire = tag & 7;
        if (wire == 0) return readVarint(p, n, v);
        if (wire == 1) size = 8;
        else if (wire == 5) size = 4;
        else if (wire != 2 || !readVarint(p, n, size)) return false;
        if (size > n) return false;
        s = p;
        len = (size_t)size;
        p += len;
        n -= len;
        return true;
    }
    Pb sub() const { return Pb(s, len); }
    bool find(uint32_t field, Pb &out) const
    {
        Pb r(p, n);
        uint32_t f;
        int w;
        while (r.next(f, w))
            if (f == field && w == 2) { out = r.sub(); return true; }
        return false;
    }
    std::string find(uint32_t field) const
    {
        Pb r;
        return find(field, r) ? r.text() : "";
    }
    // This whole range as a string, cut between characters.
    std::string text() const
    {
        size_t k = n;
        if (k > MRP_STRING_MAX)
            for (k = MRP_STRING_MAX; k > 0 && (p[k] & 0xC0) == 0x80;) k--;
        return std::string((const char *)p, k);
    }
    double f64() const { double d; memcpy(&d, s, 8); return d; }
    float f32() const { float d; memcpy(&d, s, 4); return d; }
};

std::string mrpFrame(const std::string &protobuf, uint64_t seqno)
{
    BValue data = BValue::dictionary(), params = BValue::dictionary();
    data.dict.emplace_back("data", BValue::data(pbVarint(protobuf.size()) + protobuf));
    params.dict.emplace_back("params", std::move(data));
    std::string body = bplistEncode(params);
    return header(MRP_HEADER + body.size(), "sync", "comm", seqno) + body;
}

std::string mrpFrameReply(uint64_t seqno)
{
    return header(MRP_HEADER, "rply", "\0\0\0", seqno);
}

MrpNext mrpNextFrame(std::string &buf, std::vector<std::string> &messages, bool &is_sync, uint64_t &seqno)
{
    messages.clear();
    if (buf.size() < 4) return MrpNext::None;
    const uint8_t *b = (const uint8_t *)buf.data();
    uint32_t size = (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3];
    if (size < MRP_HEADER || size > MRP_FRAME_MAX) return MrpNext::Failed;
    if (buf.size() < size) return MrpNext::None;
    is_sync = memcmp(b + 4, "sync", 4) == 0;
    seqno = 0;
    for (int i = 0; i < 8; i++) seqno = seqno << 8 | b[20 + i];
    BValue v;
    if (size > MRP_HEADER && bplistDecode(buf.substr(MRP_HEADER, size - MRP_HEADER), v)) {
        const BValue *params = v.get("params");
        const BValue *data = params ? params->get("data") : nullptr;
        if (data && data->type == BValue::Data) splitMessages(data->s, messages);
    }
    buf.erase(0, size);
    return MrpNext::Frame;
}

std::string mrpDeviceInfo(const std::string &client_id, const std::string &id)
{
    static const struct { uint8_t field; const char *text; uint8_t value; } fields[] = {
        {2, "Meatloaf", 0},
        {3, "iPhone", 0},
        {4, "18G82", 0},
        {5, "com.apple.TVRemote", 0},
        {6, "344.28", 0},
        {7, nullptr, 1},   // protocol version
        {8, nullptr, 108}, // last supported message type
        {9, nullptr, 1},   // supports system pairing
        {10, nullptr, 1},  // allows pairing
        {12, "com.apple.TVMusic", 0},
        {13, nullptr, 1},  // ACL
        {14, nullptr, 1},  // shared queue
        {15, nullptr, 1},  // extended motion
        {17, nullptr, 2},  // shared queue version
        {21, nullptr, 1},  // device class: iPhone
        {22, nullptr, 1},  // logical devices
    };
    std::string b = pbBytes(1, client_id);
    for (auto &f : fields) b += f.text ? pbBytes(f.field, f.text) : pbInt(f.field, f.value);
    return pbMessage(15, id, 20, b);
}

std::string mrpConnected()
{
    return pbMessage(38, "", 42, pbInt(1, 2));
}

std::string mrpUpdatesConfig(const std::string &id)
{
    std::string b = pbInt(1, 1);
    for (int i = 2; i <= 5; i++) b += pbInt(i, 0);
    return pbMessage(16, id, 21, b);
}

std::string mrpCommand(MrpCommand c, const std::string &id, double position)
{
    std::string b = pbInt(1, (int)c);
    if (position >= 0) b += pbBytes(2, pbDouble(9, position));
    return pbMessage(1, id, 6, b);
}

MrpModel::Player &MrpModel::touch(const std::string &app, const std::string &id)
{
    for (auto it = players_.begin(); it != players_.end(); ++it)
        if (it->app == app && it->id == id) {
            std::rotate(it, it + 1, players_.end());
            return players_.back();
        }
    if (players_.size() >= MRP_PLAYERS_MAX) players_.erase(players_.begin());
    players_.emplace_back();
    players_.back().app = app;
    players_.back().id = id;
    return players_.back();
}

MrpModel::Player &MrpModel::touch(Pb path)
{
    Pb client, player;
    path.find(2, client);
    path.find(3, player);
    return touch(client.find(2), player.find(1));
}

// A message that carries the TV's time T says it is at least T there now. The
// fastest message so far is the best estimate.
void MrpModel::clock(double tv_time, int64_t now_ms)
{
    if (!validTime(tv_time)) return;
    double c = tv_time - now_ms / 1000.0;
    if (!clock_set_ || c > clock_) clock_ = c;
    clock_set_ = true;
}

// Where a playing item is at that TV time.
double MrpModel::positionAt(const Item &it, double tv_time)
{
    double pos = it.elapsed;
    if (pos >= 0 && validTime(it.stamp)) {
        double ran = it.rate * (tv_time - it.stamp);
        if (ran > 0 && validSeconds(pos + ran)) pos += ran;
    }
    return it.duration > 0 && pos > it.duration ? it.duration : pos;
}

void MrpModel::merge(Item &item, Pb md, int64_t now_ms)
{
    uint32_t f;
    int w;
    bool reported = false, stamped = false;
    while (md.next(f, w)) {
        if (f == 1 && w == 2) item.title = md.sub().text();
        else if (f == 14 && w == 1) item.duration = validSeconds(md.f64()) || md.f64() == INFINITY ? md.f64() : -1;
        else if (f == 35 && w == 1) {
            item.elapsed = validSeconds(md.f64()) ? md.f64() : -1;
            reported = true;
        }
        else if (f == 39 && w == 5) {
            item.rate = std::isfinite(md.f32()) ? md.f32() : 0;
            item.rate_zero = md.f32() == 0;
        }
        else if (f == 74 && w == 1) {
            item.stamp = md.f64();
            clock(item.stamp, now_ms);
            stamped = true;
        }
    }
    // A report sent before the seek reached the TV says nothing about it. No margin: seek_tv comes
    // from a clock that is never ahead of the TV's.
    if (reported && (!stamped || item.seek_tv < 0 || item.stamp >= item.seek_tv)) item.seek = -1;
}

void MrpModel::message(const std::string &protobuf, int64_t now_ms)
{
    // Message type and the field that holds its body
    static const uint8_t bodies[][2] = {{2, 7}, {4, 9}, {46, 50}, {47, 51}, {53, 57},
                                        {54, 58}, {56, 60}, {104, 86}, {105, 87}};
    const Pb msg((const uint8_t *)protobuf.data(), protobuf.size());
    Pb r = msg, body, x;
    uint32_t f, field = 0;
    int w;
    uint64_t type = 0;
    while (type == 0 && r.next(f, w))
        if (f == 1 && w == 0) type = r.v;
    for (auto &b : bodies)
        if (b[0] == type) field = b[1];
    if (field == 0 || !msg.find(field, body)) return;

    switch (type) {
    case 2: { // SEND_COMMAND_RESULT
        std::string id = msg.find(2);
        int error = 0;
        while (body.next(f, w))
            if ((f == 1 || f == 2) && w == 0 && error == 0) error = body.v > INT32_MAX ? -1 : (int)body.v;
        if (results_.size() >= MRP_RESULTS_MAX) results_.erase(results_.begin());
        results_.emplace_back(std::move(id), error);
        break;
    }
    case 4: { // SET_STATE
        body.find(9, x);
        Player &pl = touch(x);
        const bool was_playing = pl.state == CastState::Playing;
        bool new_queue = false;
        double when = -1;
        while (body.next(f, w)) {
            if (f == 6 && w == 0) pl.state = stateOf(body.v);
            else if (f == 11 && w == 1) {
                when = body.f64();
                clock(when, now_ms);
            } else if (f == 3 && w == 2) {
                new_queue = true;
                Pb queue = body.sub();
                uint64_t location = 0, i = 0;
                Pb q = queue;
                while (q.next(f, w))
                    if (f == 1 && w == 0) location = q.v;
                pl.item = Item();
                pl.has_item = false;
                while (!pl.has_item && queue.next(f, w))
                    if (f == 2 && w == 2 && i++ == location) {
                        pl.has_item = true;
                        pl.item.id = queue.sub().find(1);
                        if (queue.sub().find(2, x)) merge(pl.item, x, now_ms);
                    }
            }
        }
        // The item's new position comes later, or never: stop or start its time here.
        if (!new_queue && pl.item.elapsed >= 0 && clock_set_ && was_playing != (pl.state == CastState::Playing)) {
            if (!validTime(when) || when < pl.item.stamp) when = clock_ + now_ms / 1000.0;
            if (was_playing) pl.item.elapsed = positionAt(pl.item, when);
            pl.item.stamp = when;
        }
        break;
    }
    case 46: // SET_NOW_PLAYING_CLIENT
        body.find(1, x);
        active_ = x.find(2);
        break;
    case 47: { // SET_NOW_PLAYING_PLAYER
        body.find(1, x);
        Player &pl = touch(x);
        for (auto &o : players_)
            if (o.app == pl.app) o.announced = false;
        pl.announced = true;
        break;
    }
    case 53:   // REMOVE_CLIENT: all its players
    case 54: { // REMOVE_PLAYER
        Pb client, player;
        body.find(1, x);
        if (type == 53) client = x;
        else if (x.find(2, client)) x.find(3, player);
        const std::string app = client.find(2), id = player.find(1);
        for (size_t i = players_.size(); i-- > 0;)
            if (players_[i].app == app && (type == 53 || players_[i].id == id)) players_.erase(players_.begin() + i);
        if (type == 53 && active_ == app) active_.clear();
        break;
    }
    case 56: { // UPDATE_CONTENT_ITEM
        body.find(2, x);
        Player &pl = touch(x);
        while (body.next(f, w))
            if (f == 1 && w == 2 && pl.has_item && body.sub().find(1) == pl.item.id && body.sub().find(2, x))
                merge(pl.item, x, now_ms);
        break;
    }
    case 104: // PLAYER_CLIENT_PROPERTIES
    case 105: // ORIGIN_CLIENT_PROPERTIES
        while (body.next(f, w))
            if (f == (type == 104 ? 2u : 1u) && w == 1) clock(body.f64(), now_ms);
        break;
    }
}

MrpPlaying MrpModel::playing(int64_t now_ms) const
{
    return active_.empty() ? MrpPlaying() : app(active_.c_str(), now_ms);
}

const MrpModel::Player *MrpModel::find(const std::string &app) const
{
    const Player *pl = nullptr;
    int best = 0;
    for (auto &c : players_) {
        if (c.app != app) continue;
        int rank = c.announced ? 3 : c.id == "MediaRemote-DefaultPlayer" ? 2 : 1;
        if (rank >= best) { best = rank; pl = &c; }
    }
    return pl;
}

MrpPlaying MrpModel::app(const char *bundle_id, int64_t now_ms) const
{
    MrpPlaying o;
    o.app = bundle_id;
    const Player *pl = find(o.app);
    if (!pl) return o;
    o.state = pl->state;
    if (!pl->has_item) return o;
    const Item &it = pl->item;
    o.title = it.title;
    o.duration = it.duration;
    o.rate_zero = it.rate_zero;
    o.position = o.state == CastState::Playing ? positionAt(it, clock_ + now_ms / 1000.0) : it.elapsed;
    if (it.seek >= 0 && now_ms - it.seek_at < MRP_SEEK_HOLD_MS) {
        o.position = it.seek;
        if (o.state == CastState::Playing && it.rate > 0) o.position += it.rate * (now_ms - it.seek_at) / 1000.0;
        if (it.duration > 0 && o.position > it.duration) o.position = it.duration;
    }
    return o;
}

void MrpModel::seeked(double position, int64_t now_ms)
{
    const Player *pl = active_.empty() ? nullptr : find(active_);
    if (!pl || !pl->has_item || !validSeconds(position)) return;
    Item &it = const_cast<Player *>(pl)->item;
    it.seek = position;
    it.seek_at = now_ms;
    it.seek_tv = clock_set_ ? clock_ + now_ms / 1000.0 : -1;
}

bool MrpModel::takeResult(const std::string &id, Result &r)
{
    for (auto it = results_.begin(); it != results_.end(); ++it)
        if (it->first == id) {
            r.got = true;
            r.error = it->second;
            results_.erase(it);
            return true;
        }
    return false;
}
static bool shows(const MrpPlaying &p)
{
    return (p.state == CastState::Playing || p.state == CastState::Paused) && p.hasItem();
}

static int32_t wholeSeconds(double s)
{
    return s >= 0 && s < 2147483647.0 ? (int32_t)s : -1; // also -1 for NaN and INFINITY
}

void YouTubeWatch::begin(const MrpPlaying &before, int64_t now_ms)
{
    active_ = true;
    seen_ = false;
    begun_ = now_ms;
    before_ = before;
}

void YouTubeWatch::end()
{
    active_ = false;
}

CastStatus YouTubeWatch::status(const MrpPlaying *p, int64_t now_ms)
{
    CastStatus st;
    if (!active_) return st;
    if (!p) { // unknown is not idle
        st.state = CastState::Buffering;
        st.source = "no status from the tv";
        return st;
    }
    if (!seen_) {
        // An app that was closed first says paused without a title, while it loads.
        bool fresh = shows(*p) && (p->state == CastState::Playing || !p->title.empty());
        if (fresh && shows(before_) && p->title == before_.title && now_ms - begun_ < 5000 &&
            !(p->position >= 0 && before_.position >= 0 && p->position < before_.position - 1))
            fresh = false; // still the old video
        if (!fresh) {
            if (now_ms - begun_ >= 300000) { active_ = false; return st; }
            st.state = CastState::Buffering;
            st.source = "pick a profile on the tv";
            return st;
        }
        seen_ = true;
    }
    if (!shows(*p)) return st;
    // While YouTube buffers, the TV still says playing, with a rate of 0.
    st.state = p->state == CastState::Playing && p->rate_zero ? CastState::Buffering : p->state;
    st.source = p->title;
    st.position = wholeSeconds(p->position);
    st.duration = p->duration > 0 ? wholeSeconds(p->duration) : -1;
    return st;
}

int32_t mrpSeekTarget(const MrpPlaying &p, const char *mine, int32_t offset, bool relative, std::string &err)
{
    // YouTube in front with no video is at its profile picker or still loading. A live
    // AirPlay stream also has no title or length, but it is playing: not this rule.
    const bool youtube_empty = strcmp(mine, YOUTUBE_APP) == 0 && !p.hasItem();
    if ((p.state != CastState::Playing && p.state != CastState::Paused) || p.app != mine || youtube_empty) {
        err = "nothing playing";
        return -1;
    }
    if (!(p.duration > 0) || std::isinf(p.duration) || (relative && !(p.position >= 0))) {
        err = "cannot seek this stream";
        return -1;
    }
    double t = (relative ? p.position : 0) + offset;
    if (t < 0) t = 0;
    if (t > p.duration) t = p.duration;
    return (int32_t)t;
}
#endif // MEATLOAF-GATE
