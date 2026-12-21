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

// Derived from pyatv (MIT), pyatv/protocols/companion.
#if !defined(DISABLE_CAST) && !defined(DISABLE_AIRPLAY2) && !defined(MIN_CONFIG) // MEATLOAF-GATE
#include "cast_companion_proto.h"
#include "cast_hap_crypto.h"
#include "cast_opack.h"
#include <cstring>
#include "monocypher.h"

namespace {
const size_t CC_BUF_CAP = 64 * 1024;

void ccCounterNonce(uint64_t c, uint8_t n[12])
{
    memset(n, 0, 12);
    for (int i = 0; i < 8; i++) n[i] = (uint8_t)(c >> (8 * i));
}
} // namespace

CompanionCodec::~CompanionCodec()
{
    crypto_wipe(wkey_, sizeof(wkey_));
    crypto_wipe(rkey_, sizeof(rkey_));
}

void CompanionCodec::setKeys(const uint8_t shared[32], const char *wr, const char *rd)
{
    hapHkdfSha512(shared, 32, "", wr, wkey_, 32);
    hapHkdfSha512(shared, 32, "", rd, rkey_, 32);
    wctr_ = rctr_ = 0;
    enc_ = true;
}
void CompanionCodec::enableEncryption(const uint8_t shared[32])
{
    setKeys(shared, "ClientEncrypt-main", "ServerEncrypt-main");
}
void CompanionCodec::enableEncryptionPeer(const uint8_t shared[32])
{
    setKeys(shared, "ServerEncrypt-main", "ClientEncrypt-main");
}

std::string CompanionCodec::seal(CompanionFrame type, const std::string &payload)
{
    bool crypt = enc_ && !payload.empty();
    size_t len = payload.size() + (crypt ? 16 : 0);
    uint8_t h[4] = {(uint8_t)type, (uint8_t)(len >> 16), (uint8_t)(len >> 8), (uint8_t)len};
    std::string o((const char *)h, 4);
    if (!crypt) return o + payload;
    uint8_t nonce[12], tag[16];
    ccCounterNonce(wctr_++, nonce);
    std::string ct(payload.size(), '\0');
    hapSeal(wkey_, nonce, h, 4, (const uint8_t *)payload.data(), payload.size(), (uint8_t *)&ct[0], tag);
    return o + ct + std::string((const char *)tag, 16);
}

bool CompanionCodec::feed(const uint8_t *p, size_t n)
{
    if (failed_) return false;
    if (n > CC_BUF_CAP || buf_.size() > CC_BUF_CAP - n) { failed_ = true; return false; }
    buf_.append((const char *)p, n);
    return true;
}

CompanionCodec::Next CompanionCodec::next(uint8_t &type, std::string &payload)
{
    if (failed_) return Next::Failed;
    if (buf_.size() < 4) return Next::None;
    const uint8_t *b = (const uint8_t *)buf_.data();
    size_t len = ((size_t)b[1] << 16) | ((size_t)b[2] << 8) | b[3];
    if (len > CC_BUF_CAP - 4) { failed_ = true; return Next::Failed; }
    if (buf_.size() - 4 < len) return Next::None;
    uint8_t h[4] = {b[0], b[1], b[2], b[3]};
    if (enc_ && len > 0) {
        if (len < 16) { failed_ = true; return Next::Failed; }
        size_t n = len - 16;
        std::string pt(n, '\0');
        uint8_t nonce[12];
        ccCounterNonce(rctr_, nonce);
        if (!hapOpen(rkey_, nonce, h, 4, b + 4, n, b + 4 + n, (uint8_t *)&pt[0])) {
            failed_ = true;
            return Next::Failed;
        }
        rctr_++;
        payload = std::move(pt);
    } else {
        payload.assign((const char *)b + 4, len);
    }
    type = h[0];
    buf_.erase(0, 4 + len);
    return Next::Frame;
}

static BValue ccEntry(BValue d, const char *k, BValue v)
{
    d.dict.emplace_back(k, std::move(v));
    return d;
}

std::string companionPairVerify(const std::string &tlv, bool first)
{
    BValue d = ccEntry(BValue::dictionary(), "_pd", BValue::data(tlv));
    if (first) d = ccEntry(d, "_auTy", BValue::integer(4));
    return opackEncode(d);
}

bool companionPairingData(const std::string &payload, std::string &tlv)
{
    BValue v;
    if (!opackDecode(payload, v)) return false;
    const BValue *pd = v.get("_pd");
    if (!pd || pd->type != BValue::Data) return false;
    tlv = pd->s;
    return true;
}

std::string companionRequest(const char *name, const BValue &content, int64_t xid)
{
    BValue d = BValue::dictionary();
    d = ccEntry(d, "_i", BValue::str(name));
    d = ccEntry(d, "_t", BValue::integer(2));
    d = ccEntry(d, "_c", content);
    d = ccEntry(d, "_x", BValue::integer(xid));
    return opackEncode(d);
}

bool companionReply(const std::string &payload, int64_t xid, BValue &content, std::string &err)
{
    BValue v;
    if (!opackDecode(payload, v) || v.type != BValue::Dict) return false;
    const BValue *t = v.get("_t"), *x = v.get("_x");
    if (!t || t->type != BValue::Int || t->i != 3) return false;
    if (!x || x->type != BValue::Int || x->i != xid) return false;
    const BValue *em = v.get("_em"), *c = v.get("_c");
    err = (em && em->type == BValue::String) ? em->s : (em ? "error" : "");
    content = c ? *c : BValue();
    return true;
}

BValue companionSystemInfo(const std::string &client_id, const std::string &mac)
{
    std::string id;
    for (char c : mac)
        if (c != ':') id += (char)((c >= 'A' && c <= 'Z') ? c + 32 : c);
    BValue d = BValue::dictionary();
    d = ccEntry(d, "_bf", BValue::integer(0));
    d = ccEntry(d, "_cf", BValue::integer(512));
    d = ccEntry(d, "_clFl", BValue::integer(128));
    d = ccEntry(d, "_i", BValue::str(id));
    d = ccEntry(d, "_idsID", BValue::data(client_id));
    d = ccEntry(d, "_pubID", BValue::str(mac));
    d = ccEntry(d, "_sf", BValue::integer(256));
    d = ccEntry(d, "_sv", BValue::str("170.18"));
    d = ccEntry(d, "model", BValue::str("iPhone10,6"));
    d = ccEntry(d, "name", BValue::str("Meatloaf"));
    return d;
}

BValue companionSessionStart(uint32_t sid)
{
    BValue d = BValue::dictionary();
    d = ccEntry(d, "_srvT", BValue::str("com.apple.tvremoteservices"));
    d = ccEntry(d, "_sid", BValue::integer(sid));
    return d;
}

BValue companionWake()
{
    BValue d = BValue::dictionary();
    d = ccEntry(d, "_hBtS", BValue::integer(2));
    d = ccEntry(d, "_hidC", BValue::integer(13));
    return d;
}

BValue companionLaunch(const std::string &url)
{
    return ccEntry(BValue::dictionary(), "_urlS", BValue::str(url));
}

bool companionHasApp(const BValue &apps, const char *bundle_id)
{
    return apps.get(bundle_id) != nullptr;
}
#endif // MEATLOAF-GATE
