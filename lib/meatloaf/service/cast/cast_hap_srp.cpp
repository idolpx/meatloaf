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
#include "cast_hap_srp.h"
#include "cast_hap_crypto.h"
#include "monocypher.h"

#include <cstring>
#include <new>
#include <mbedtls/bignum.h>

namespace {

constexpr size_t NB = 384;  // 3072 bits

// RFC 5054 appendix A, 3072-bit group; g = 5.
const char N_HEX[] =
    "FFFFFFFFFFFFFFFFC90FDAA22168C234C4C6628B80DC1CD129024E088A67CC74"
    "020BBEA63B139B22514A08798E3404DDEF9519B3CD3A431B302B0A6DF25F1437"
    "4FE1356D6D51C245E485B576625E7EC6F44C42E9A637ED6B0BFF5CB6F406B7ED"
    "EE386BFB5A899FA5AE9F24117C4B1FE649286651ECE45B3DC2007CB8A163BF05"
    "98DA48361C55D39A69163FA8FD24CF5F83655D23DCA3AD961C62F356208552BB"
    "9ED529077096966D670C354E4ABC9804F1746C08CA18217C32905E462E36CE3B"
    "E39E772C180E86039B2783A2EC07A28FB5C55DF06F4C52C9DE2BCBF695581718"
    "3995497CEA956AE515D2261898FA051015728E5A8AAAC42DAD33170D04507A33"
    "A85521ABDF1CBA64ECFB850458DBEF0A8AEA71575D060C7DB3970F85A6E1E4C7"
    "ABF5AE8CDB0933D71E8C94E04A25619DCEE3D2261AD2EE6BF12FFA06D98A0864"
    "D87602733EC86A64521F2B18177B200CBBE117577A615D6C770988C0BAD946E2"
    "08E24FA074E5AB3143DB5BFCE0FD108E4B82D120A93AD2CAFFFFFFFFFFFFFFFF";

struct Mpi {
    mbedtls_mpi m;
    Mpi() { mbedtls_mpi_init(&m); }
    ~Mpi() { mbedtls_mpi_free(&m); }
    Mpi(const Mpi &) = delete;
    Mpi &operator=(const Mpi &) = delete;
};

// Minimal big-endian bytes (zero is one 0x00 byte), as srptools' int_to_bytes.
std::vector<uint8_t> minBytes(const mbedtls_mpi *x)
{
    size_t n = mbedtls_mpi_size(x);
    if (n == 0)
        return std::vector<uint8_t>(1, 0);
    std::vector<uint8_t> v(n);
    if (mbedtls_mpi_write_binary(x, v.data(), n) != 0)
        v.assign(n, 0);  // cannot happen with an exact size; the proofs then do not match
    return v;
}

// Left-padded to NB bytes (longer values are left as they are).
std::vector<uint8_t> padBytes(const mbedtls_mpi *x)
{
    std::vector<uint8_t> v = minBytes(x);
    if (v.size() < NB)
        v.insert(v.begin(), NB - v.size(), 0);
    return v;
}

void cat(std::vector<uint8_t> &dst, const uint8_t *p, size_t n) { dst.insert(dst.end(), p, p + n); }
void cat(std::vector<uint8_t> &dst, const std::vector<uint8_t> &v) { cat(dst, v.data(), v.size()); }

}  // namespace

struct HapSrpClient {
    std::vector<uint8_t> A;
    uint8_t m1[64];
    uint8_t m2[64];
    uint8_t key[64];
};

HapSrpClient *hapSrpStart(const uint8_t salt[16], const uint8_t *B, size_t bn,
                          const std::string &pin, const uint8_t *a)
{
    if (!salt || !B || bn == 0 || bn > 2 * NB)
        return nullptr;
    HapSrpClient *c = new (std::nothrow) HapSrpClient();
    if (!c)
        return nullptr;

    Mpi N, g, Bm, am, A, k, x, u, v, t, base, ex, S, tmp;
    uint8_t h[64];
    bool ok = false;
    do {
        if (mbedtls_mpi_read_string(&N.m, 16, N_HEX) != 0 || mbedtls_mpi_lset(&g.m, 5) != 0)
            break;
        if (mbedtls_mpi_read_binary(&Bm.m, B, bn) != 0)
            break;
        if (mbedtls_mpi_mod_mpi(&tmp.m, &Bm.m, &N.m) != 0)
            break;
        if (mbedtls_mpi_cmp_int(&tmp.m, 0) == 0)
            break;  // B mod N == 0

        uint8_t araw[32];
        if (a)
            memcpy(araw, a, 32);
        else
            hapRandom(araw, 32);
        if (mbedtls_mpi_read_binary(&am.m, araw, 32) != 0)
            break;
        crypto_wipe(araw, sizeof(araw));

        // A = g^a mod N
        if (mbedtls_mpi_exp_mod(&A.m, &g.m, &am.m, &N.m, nullptr) != 0)
            break;
        c->A = padBytes(&A.m);
        std::vector<uint8_t> Amin = minBytes(&A.m);
        std::vector<uint8_t> Bmin = minBytes(&Bm.m);

        // k = H(N | pad(g))
        std::vector<uint8_t> buf = padBytes(&N.m);
        std::vector<uint8_t> gp = padBytes(&g.m);
        cat(buf, gp);
        hapSha512(buf.data(), buf.size(), h);
        if (mbedtls_mpi_read_binary(&k.m, h, 64) != 0)
            break;

        // x = H(salt | H("Pair-Setup:" + pin))
        std::string up = "Pair-Setup:" + pin;
        uint8_t inner[64];
        hapSha512(reinterpret_cast<const uint8_t *>(up.data()), up.size(), inner);
        uint8_t xin[16 + 64];
        memcpy(xin, salt, 16);
        memcpy(xin + 16, inner, 64);
        hapSha512(xin, sizeof(xin), h);
        crypto_wipe(&up[0], up.size());
        crypto_wipe(inner, sizeof(inner));
        crypto_wipe(xin, sizeof(xin));
        int xrc = mbedtls_mpi_read_binary(&x.m, h, 64);
        crypto_wipe(h, sizeof(h));
        if (xrc != 0)
            break;

        // u = H(pad(A) | pad(B))
        buf = c->A;
        std::vector<uint8_t> Bp = padBytes(&Bm.m);
        cat(buf, Bp);
        hapSha512(buf.data(), buf.size(), h);
        if (mbedtls_mpi_read_binary(&u.m, h, 64) != 0)
            break;

        // S = (B - k*g^x) ^ (a + u*x) mod N
        if (mbedtls_mpi_exp_mod(&v.m, &g.m, &x.m, &N.m, nullptr) != 0 ||
            mbedtls_mpi_mul_mpi(&t.m, &k.m, &v.m) != 0 ||
            mbedtls_mpi_mod_mpi(&t.m, &t.m, &N.m) != 0 ||
            mbedtls_mpi_sub_mpi(&base.m, &Bm.m, &t.m) != 0 ||
            mbedtls_mpi_mod_mpi(&base.m, &base.m, &N.m) != 0 ||
            mbedtls_mpi_mul_mpi(&ex.m, &u.m, &x.m) != 0 ||
            mbedtls_mpi_add_mpi(&ex.m, &ex.m, &am.m) != 0 ||
            mbedtls_mpi_exp_mod(&S.m, &base.m, &ex.m, &N.m, nullptr) != 0)
            break;

        // K = H(S)
        std::vector<uint8_t> Smin = minBytes(&S.m);
        hapSha512(Smin.data(), Smin.size(), c->key);
        crypto_wipe(Smin.data(), Smin.size());

        // M1 = H(H(N)^H(g) | H(user) | salt | A | B | K), the XOR and H(user) as
        // minimal integers (srptools hashes ints that way).
        uint8_t hN[64], hg[64], hu[64];
        std::vector<uint8_t> Nmin = minBytes(&N.m);
        std::vector<uint8_t> gmin = minBytes(&g.m);
        hapSha512(Nmin.data(), Nmin.size(), hN);
        hapSha512(gmin.data(), gmin.size(), hg);
        for (int i = 0; i < 64; i++)
            hN[i] ^= hg[i];
        hapSha512(reinterpret_cast<const uint8_t *>("Pair-Setup"), 10, hu);
        auto strip = [](const uint8_t *p, size_t n) {
            size_t i = 0;
            while (i + 1 < n && p[i] == 0)
                i++;
            return std::vector<uint8_t>(p + i, p + n);
        };
        buf.clear();
        cat(buf, strip(hN, 64));
        cat(buf, strip(hu, 64));
        cat(buf, salt, 16);
        cat(buf, Amin);
        cat(buf, Bmin);
        cat(buf, c->key, 64);
        hapSha512(buf.data(), buf.size(), c->m1);
        crypto_wipe(buf.data(), buf.size());  // ends with K

        // expected M2 = H(A | M1 | K)
        buf.clear();
        cat(buf, Amin);
        cat(buf, c->m1, 64);
        cat(buf, c->key, 64);
        hapSha512(buf.data(), buf.size(), c->m2);
        crypto_wipe(buf.data(), buf.size());
        ok = true;
    } while (false);

    if (!ok) {
        delete c;
        return nullptr;
    }
    return c;
}

const std::vector<uint8_t> &hapSrpA(const HapSrpClient *c) { return c->A; }
const uint8_t *hapSrpProof(const HapSrpClient *c) { return c->m1; }
const uint8_t *hapSrpKey(const HapSrpClient *c) { return c->key; }

bool hapSrpVerifyServer(const HapSrpClient *c, const uint8_t *M2, size_t n)
{
    if (!c || !M2 || n != 64)
        return false;
    uint8_t d = 0;
    for (size_t i = 0; i < 64; i++)
        d |= c->m2[i] ^ M2[i];
    return d == 0;
}

void hapSrpFree(HapSrpClient *c)
{
    if (c) {
        crypto_wipe(c->key, sizeof(c->key));
        delete c;
    }
}
#endif // MEATLOAF-GATE
