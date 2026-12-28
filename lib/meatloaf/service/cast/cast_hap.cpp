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

#if !defined(DISABLE_CAST) && !defined(DISABLE_AIRPLAY2) && !defined(MIN_CONFIG) // MEATLOAF-GATE
#include "cast_hap.h"
#include "cast_hap_crypto.h"
#include "cast_hap_srp.h"

#include <cstring>

#include "monocypher.h"

namespace {

enum : uint8_t { T_METHOD = 0, T_ID = 1, T_SALT = 2, T_PK = 3, T_PROOF = 4, T_ENC = 5,
                 T_STATE = 6, T_ERROR = 7, T_SIG = 10, T_NAME = 17 };

// OPACK {"name": "Meatloaf"} (dict of 1, 4-char string, 8-char string), as pyatv
// sends in pair-setup M5; without it the Apple TV lists the pairing as "Unknown".
static const char kPairName[] = "\xE1\x44name\x48Meatloaf";

std::string one(uint8_t b) { return std::string(1, (char)b); }
std::string bytes(const uint8_t *p, size_t n) { return std::string((const char *)p, n); }

// Pairing messages carry either an error TLV or the expected state.
// authMsg is what error 2 (authentication) means for the caller.
bool checkReply(const std::map<uint8_t, std::string> &t, uint8_t state, std::string &err,
                const char *authMsg = "wrong pin")
{
    auto e = t.find(T_ERROR);
    if (e != t.end()) {
        uint8_t n = e->second.empty() ? 0 : (uint8_t)e->second[0];
        err = (n == 2) ? authMsg : "pairing failed " + std::to_string(n);
        return false;
    }
    auto s = t.find(T_STATE);
    if (s == t.end() || s->second.size() != 1 || (uint8_t)s->second[0] != state) {
        err = "unexpected pairing reply";
        return false;
    }
    return true;
}

// ciphertext || 16-byte tag, nonce "<4 zero bytes><label>"
std::string sealLabel(const uint8_t key[32], const char *label, const std::string &plain)
{
    uint8_t nonce[12];
    hapNonce(label, nonce);
    std::string out(plain.size() + 16, '\0');
    hapSeal(key, nonce, nullptr, 0, (const uint8_t *)plain.data(), plain.size(),
            (uint8_t *)&out[0], (uint8_t *)&out[plain.size()]);
    return out;
}

bool openLabel(const uint8_t key[32], const char *label, const std::string &in, std::string &plain)
{
    if (in.size() < 16) return false;
    uint8_t nonce[12];
    hapNonce(label, nonce);
    size_t n = in.size() - 16;
    plain.assign(n, '\0');
    return hapOpen(key, nonce, nullptr, 0, (const uint8_t *)in.data(), n,
                   (const uint8_t *)in.data() + n, (uint8_t *)&plain[0]);
}

void derive(const uint8_t *ikm, size_t n, const char *salt, const char *info, uint8_t out[32])
{
    hapHkdfSha512(ikm, n, salt, info, out, 32);
}

}  // namespace

std::string tlv8Encode(const std::vector<std::pair<uint8_t, std::string>> &items)
{
    std::string out;
    for (const auto &it : items) {
        const std::string &v = it.second;
        size_t pos = 0;
        do {
            size_t n = v.size() - pos > 255 ? 255 : v.size() - pos;
            out += (char)it.first;
            out += (char)n;
            out.append(v, pos, n);
            pos += n;
        } while (pos < v.size());
    }
    return out;
}

bool tlv8Decode(const std::string &in, std::map<uint8_t, std::string> &out)
{
    out.clear();
    size_t i = 0;
    int prev = -1;
    bool skip = false;
    while (i < in.size()) {
        if (i + 2 > in.size()) return false;
        uint8_t t = (uint8_t)in[i], n = (uint8_t)in[i + 1];
        i += 2;
        if (i + n > in.size()) return false;
        // Only fragments that follow each other are one value; of a type seen again later, the
        // first value counts.
        if (t != prev) skip = out.count(t) != 0;
        prev = t;
        if (!skip) out[t].append(in, i, n);
        i += n;
    }
    return true;
}

// ---- pair-setup ------------------------------------------------------------

HapPairSetup::HapPairSetup(const HapIdentity &me, const std::string &pin) : me_(me), pin_(pin) {}

HapPairSetup::~HapPairSetup()
{
    if (srp_) hapSrpFree(srp_);
    crypto_wipe(sessionKey_, sizeof(sessionKey_));
    crypto_wipe(controllerX_, sizeof(controllerX_));
    crypto_wipe(accessoryX_, sizeof(accessoryX_));
    crypto_wipe(me_.seed, sizeof(me_.seed));
    if (!pin_.empty()) crypto_wipe((uint8_t *)&pin_[0], pin_.size());
}

std::string HapPairSetup::m1()
{
    return tlv8Encode({{T_METHOD, one(0)}, {T_STATE, one(1)}});
}

bool HapPairSetup::m2(const std::string &body, std::string &m3, std::string &err)
{
    std::map<uint8_t, std::string> t;
    if (!tlv8Decode(body, t)) { err = "unexpected pairing reply"; return false; }
    if (!checkReply(t, 2, err)) return false;
    if (t[T_SALT].size() != 16 || t[T_PK].empty()) { err = "unexpected pairing reply"; return false; }
    uint8_t a[32];
    hapRandom(a, 32);
    if (srp_) hapSrpFree(srp_);
    srp_ = hapSrpStart((const uint8_t *)t[T_SALT].data(), (const uint8_t *)t[T_PK].data(),
                       t[T_PK].size(), pin_, a);
    memset(a, 0, sizeof(a));
    if (!srp_) { err = "bad tv public key"; return false; }
    const uint8_t *K = hapSrpKey(srp_);
    derive(K, 64, "Pair-Setup-Encrypt-Salt", "Pair-Setup-Encrypt-Info", sessionKey_);
    derive(K, 64, "Pair-Setup-Controller-Sign-Salt", "Pair-Setup-Controller-Sign-Info", controllerX_);
    derive(K, 64, "Pair-Setup-Accessory-Sign-Salt", "Pair-Setup-Accessory-Sign-Info", accessoryX_);
    const std::vector<uint8_t> &A = hapSrpA(srp_);
    m3 = tlv8Encode({{T_STATE, one(3)}, {T_PK, bytes(A.data(), A.size())},
                     {T_PROOF, bytes(hapSrpProof(srp_), 64)}});
    step_ = 2;
    return true;
}

bool HapPairSetup::m4(const std::string &body, std::string &m5, std::string &err)
{
    std::map<uint8_t, std::string> t;
    if (step_ != 2 || !srp_) { err = "pairing out of order"; return false; }
    if (!tlv8Decode(body, t)) { err = "unexpected pairing reply"; return false; }
    if (!checkReply(t, 4, err)) return false;
    if (!hapSrpVerifyServer(srp_, (const uint8_t *)t[T_PROOF].data(), t[T_PROOF].size())) {
        err = "tv proof mismatch";
        return false;
    }
    std::string info = bytes(controllerX_, 32) + me_.id + bytes(me_.pk, 32);
    uint8_t sig[64];
    hapEd25519Sign(me_.seed, (const uint8_t *)info.data(), info.size(), sig);
    std::string inner = tlv8Encode({{T_ID, me_.id}, {T_PK, bytes(me_.pk, 32)}, {T_SIG, bytes(sig, 64)},
                                  {T_NAME, std::string(kPairName, sizeof(kPairName) - 1)}});
    m5 = tlv8Encode({{T_STATE, one(5)}, {T_ENC, sealLabel(sessionKey_, "PS-Msg05", inner)}});
    step_ = 4;
    return true;
}

bool HapPairSetup::m6(const std::string &body, HapPeer &peer, std::string &err)
{
    std::map<uint8_t, std::string> t, in;
    if (step_ != 4) { err = "pairing out of order"; return false; }
    if (!tlv8Decode(body, t)) { err = "unexpected pairing reply"; return false; }
    if (!checkReply(t, 6, err)) return false;
    std::string plain;
    if (!openLabel(sessionKey_, "PS-Msg06", t[T_ENC], plain) || !tlv8Decode(plain, in)) {
        err = "cannot decrypt the tv's answer";
        return false;
    }
    if (in[T_PK].size() != 32 || in[T_SIG].size() != 64 || in[T_ID].empty()) {
        err = "unexpected pairing reply";
        return false;
    }
    std::string info = bytes(accessoryX_, 32) + in[T_ID] + in[T_PK];
    if (!hapEd25519Verify((const uint8_t *)in[T_PK].data(), (const uint8_t *)info.data(), info.size(),
                          (const uint8_t *)in[T_SIG].data())) {
        err = "bad signature from the tv";
        return false;
    }
    peer.id = in[T_ID];
    memcpy(peer.pk, in[T_PK].data(), 32);
    return true;
}

// ---- pair-verify -----------------------------------------------------------

HapPairVerify::HapPairVerify(const HapIdentity &me, const HapPeer &peer) : me_(me), peer_(peer) {}

HapPairVerify::~HapPairVerify()
{
    crypto_wipe(sk_, sizeof(sk_));
    crypto_wipe(shared_, sizeof(shared_));
    crypto_wipe(me_.seed, sizeof(me_.seed));
}

std::string HapPairVerify::m1()
{
    hapRandom(sk_, 32);
    hapX25519Public(sk_, pub_);
    return tlv8Encode({{T_STATE, one(1)}, {T_PK, bytes(pub_, 32)}});
}

bool HapPairVerify::m2(const std::string &body, std::string &m3, std::string &err)
{
    std::map<uint8_t, std::string> t, in;
    if (!tlv8Decode(body, t)) { err = "unexpected pairing reply"; return false; }
    // error 2 here means the TV no longer has our pairing, not a bad PIN
    if (!checkReply(t, 2, err, "tv no longer paired")) return false;
    if (t[T_PK].size() != 32) { err = "unexpected pairing reply"; return false; }
    memcpy(tvPub_, t[T_PK].data(), 32);
    if (!hapX25519Shared(sk_, tvPub_, shared_)) { err = "bad tv public key"; return false; }
    uint8_t skey[32];
    derive(shared_, 32, "Pair-Verify-Encrypt-Salt", "Pair-Verify-Encrypt-Info", skey);
    std::string plain;
    bool opened = openLabel(skey, "PV-Msg02", t[T_ENC], plain) && tlv8Decode(plain, in);
    if (!opened) {
        crypto_wipe(skey, sizeof(skey));
        err = "cannot decrypt the tv's answer";
        return false;
    }
    if (in[T_ID] != peer_.id) { crypto_wipe(skey, sizeof(skey)); err = "unknown tv"; return false; }
    if (in[T_SIG].size() != 64) { crypto_wipe(skey, sizeof(skey)); err = "unexpected pairing reply"; return false; }
    std::string info = bytes(tvPub_, 32) + in[T_ID] + bytes(pub_, 32);
    if (!hapEd25519Verify(peer_.pk, (const uint8_t *)info.data(), info.size(),
                          (const uint8_t *)in[T_SIG].data())) {
        crypto_wipe(skey, sizeof(skey));
        err = "bad signature from the tv";
        return false;
    }
    std::string mine = bytes(pub_, 32) + me_.id + bytes(tvPub_, 32);
    uint8_t sig[64];
    hapEd25519Sign(me_.seed, (const uint8_t *)mine.data(), mine.size(), sig);
    std::string inner = tlv8Encode({{T_ID, me_.id}, {T_SIG, bytes(sig, 64)}});
    m3 = tlv8Encode({{T_STATE, one(3)}, {T_ENC, sealLabel(skey, "PV-Msg03", inner)}});
    crypto_wipe(skey, sizeof(skey));
    gotM2_ = true;
    return true;
}

bool HapPairVerify::m4(const std::string &body, std::string &err)
{
    std::map<uint8_t, std::string> t;
    if (!gotM2_) { err = "pairing out of order"; return false; }
    if (!tlv8Decode(body, t)) { err = "unexpected pairing reply"; return false; }
    return checkReply(t, 4, err, "tv no longer paired");
}

// ---- frame cipher ----------------------------------------------------------

HapCipher::HapCipher(const uint8_t *shared, const char *salt, const char *writeInfo, const char *readInfo,
                     size_t maxFrame)
    : maxFrame_(maxFrame)
{
    hapHkdfSha512(shared, 32, salt, writeInfo, wkey_, 32);
    hapHkdfSha512(shared, 32, salt, readInfo, rkey_, 32);
}

HapCipher::~HapCipher()
{
    crypto_wipe(wkey_, sizeof(wkey_));
    crypto_wipe(rkey_, sizeof(rkey_));
}

std::string HapCipher::seal(const std::string &plain)
{
    std::string out;
    size_t pos = 0;
    while (pos < plain.size()) {
        size_t n = plain.size() - pos > 1024 ? 1024 : plain.size() - pos;
        uint8_t aad[2] = {(uint8_t)(n & 0xFF), (uint8_t)(n >> 8)};
        uint8_t nonce[12];
        hapCounterNonce(wcount_++, nonce);
        size_t at = out.size();
        out.append((const char *)aad, 2);
        out.resize(at + 2 + n + 16);
        hapSeal(wkey_, nonce, aad, 2, (const uint8_t *)plain.data() + pos, n,
                (uint8_t *)&out[at + 2], (uint8_t *)&out[at + 2 + n]);
        pos += n;
    }
    return out;
}

bool HapCipher::open(const uint8_t *data, size_t n, std::string &out)
{
    if (failed_) return false;
    pending_.append((const char *)data, n);
    size_t used = 0;
    while (pending_.size() - used >= 2) {
        const uint8_t *p = (const uint8_t *)pending_.data() + used;
        size_t len = p[0] | (size_t)p[1] << 8;
        if (len > maxFrame_) { failed_ = true; pending_.clear(); return false; }
        if (pending_.size() - used < 2 + len + 16) break;
        uint8_t nonce[12];
        hapCounterNonce(rcount_, nonce);
        size_t at = out.size();
        out.resize(at + len);
        if (!hapOpen(rkey_, nonce, p, 2, p + 2, len, p + 2 + len, (uint8_t *)&out[at])) {
            out.resize(at);
            failed_ = true;
            pending_.clear();
            return false;
        }
        rcount_++;
        used += 2 + len + 16;
    }
    pending_.erase(0, used);
    return true;
}
#endif // MEATLOAF-GATE
