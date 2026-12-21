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

// ADB RSA key: load, generate in the background, sign, public blob.
// MEATLOAF-GATE
#if !defined(DISABLE_CAST) && !defined(MIN_CONFIG)

#include "cast_adb_key.h"
#include "cast_adb.h"

#include "../../../../include/debug.h"
#include "fsFlash.h"

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <esp_timer.h>

#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/pk.h>
#include <mbedtls/rsa.h>

#include <sys/stat.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

#define ADB_KEY_DIR "/.sys"
#define ADB_KEY_PATH "/.sys/adbkey"
#define ADB_KEY_BITS 2048
#define ADB_KEY_EXPONENT 65537
#define ADB_KEY_GEN_STACK 6144
#define ADB_KEY_PEM_MAX 2048

static std::mutex s_key_mutex;
static mbedtls_pk_context *s_pk = nullptr; // set once Ready, never freed
static AdbKeyState s_state = AdbKeyState::Failed;
static bool s_loaded_once = false;
static bool s_generating = false;
static std::string s_blob;

static const char *ADB_PERS = "meatloaf-adb";

// A seeded DRBG on the heap. Caller frees with adbDrbgFree.
struct AdbDrbg
{
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context drbg;
};

static AdbDrbg *adbDrbgNew()
{
    AdbDrbg *d = (AdbDrbg *)malloc(sizeof(AdbDrbg));
    if (!d) return nullptr;
    mbedtls_entropy_init(&d->entropy);
    mbedtls_ctr_drbg_init(&d->drbg);
    if (mbedtls_ctr_drbg_seed(&d->drbg, mbedtls_entropy_func, &d->entropy, (const unsigned char *)ADB_PERS,
                              strlen(ADB_PERS)) != 0)
    {
        mbedtls_ctr_drbg_free(&d->drbg);
        mbedtls_entropy_free(&d->entropy);
        free(d);
        return nullptr;
    }
    return d;
}

static void adbDrbgFree(AdbDrbg *d)
{
    if (!d) return;
    mbedtls_ctr_drbg_free(&d->drbg);
    mbedtls_entropy_free(&d->entropy);
    free(d);
}

static bool adbKeyIsRsa2048(mbedtls_pk_context *pk)
{
    return mbedtls_pk_get_type(pk) == MBEDTLS_PK_RSA && mbedtls_pk_get_bitlen(pk) == ADB_KEY_BITS;
}

enum class AdbLoad { Loaded, Missing, Retry };

// Reads /.sys/adbkey from internal flash. Missing = absent or unusable (make a new key);
// Retry = flash not up, out of memory or a failed read, which must NOT replace a key that is fine.
static AdbLoad adbKeyLoad(mbedtls_pk_context **out)
{
    *out = nullptr;
    if (!fsFlash.running()) return AdbLoad::Retry;
    errno = 0;
    FILE *f = fopen(ADB_KEY_PATH, "r"); // not fsFlash, which refuses key files (private_files.h)
    if (!f)
    {
        int err = errno;
        if (castKeyFileMissing(err)) return AdbLoad::Missing;
        Debug_printv("adb: cannot open %s errno[%d]", ADB_KEY_PATH, err);
        return AdbLoad::Retry;
    }
    struct stat st;
    char *pem = fstat(fileno(f), &st) == 0 ? (char *)malloc(ADB_KEY_PEM_MAX + 1) : nullptr;
    if (!pem)
    {
        fclose(f);
        return AdbLoad::Retry;
    }
    // a file over ADB_KEY_PEM_MAX is cut short, fails to parse and so reads as Missing
    size_t want = (size_t)st.st_size < ADB_KEY_PEM_MAX ? (size_t)st.st_size : ADB_KEY_PEM_MAX;
    size_t n = fread(pem, 1, ADB_KEY_PEM_MAX, f);
    bool failed = ferror(f) || n < want;
    fclose(f);
    if (failed)
    {
        free(pem);
        return AdbLoad::Retry;
    }
    pem[n] = '\0';
    mbedtls_pk_context *pk = (mbedtls_pk_context *)malloc(sizeof(mbedtls_pk_context));
    AdbDrbg *d = pk ? adbDrbgNew() : nullptr;
    if (!pk || !d)
    {
        adbDrbgFree(d);
        free(pk);
        free(pem);
        return AdbLoad::Retry;
    }
    mbedtls_pk_init(pk);
    int rc = mbedtls_pk_parse_key(pk, (const unsigned char *)pem, n + 1, nullptr, 0, mbedtls_ctr_drbg_random,
                                  &d->drbg);
    adbDrbgFree(d);
    free(pem);
    if (adbKeyParseNoMemory(rc))
    {
        mbedtls_pk_free(pk);
        free(pk);
        return AdbLoad::Retry;
    }
    if (rc != 0 || !adbKeyIsRsa2048(pk))
    {
        Debug_printv("adb: %s unreadable (rc %d), making a new key", ADB_KEY_PATH, rc);
        mbedtls_pk_free(pk);
        free(pk);
        return AdbLoad::Missing;
    }
    *out = pk;
    return AdbLoad::Loaded;
}

static bool adbKeySave(mbedtls_pk_context *pk)
{
    unsigned char *pem = (unsigned char *)malloc(ADB_KEY_PEM_MAX);
    if (!pem) return false;
    bool ok = mbedtls_pk_write_key_pem(pk, pem, ADB_KEY_PEM_MAX) == 0;
    if (ok)
    {
        fsFlash.create_path(ADB_KEY_DIR);
        FILE *f = fopen(ADB_KEY_PATH, "w");
        size_t len = strlen((const char *)pem);
        ok = f && fwrite(pem, 1, len, f) == len;
        if (f) fclose(f);
    }
    free(pem);
    return ok;
}

static void adbKeyGenTask(void *)
{
    int64_t t0 = esp_timer_get_time();
    mbedtls_pk_context *pk = (mbedtls_pk_context *)malloc(sizeof(mbedtls_pk_context));
    AdbDrbg *d = pk ? adbDrbgNew() : nullptr;
    bool ok = false;
    if (pk && d)
    {
        mbedtls_pk_init(pk);
        ok = mbedtls_pk_setup(pk, mbedtls_pk_info_from_type(MBEDTLS_PK_RSA)) == 0 &&
             mbedtls_rsa_gen_key(mbedtls_pk_rsa(*pk), mbedtls_ctr_drbg_random, &d->drbg, ADB_KEY_BITS,
                                 ADB_KEY_EXPONENT) == 0;
        if (ok && !adbKeySave(pk)) Debug_printv("adb: key made but %s could not be written", ADB_KEY_PATH);
    }
    adbDrbgFree(d);
    if (!ok && pk)
    {
        mbedtls_pk_free(pk);
        free(pk);
        pk = nullptr;
    }
    Debug_printv("adb: key generation %s in %lld ms, stack free %u", ok ? "done" : "FAILED",
                 (esp_timer_get_time() - t0) / 1000, (unsigned)uxTaskGetStackHighWaterMark(nullptr));
    {
        std::lock_guard<std::mutex> g(s_key_mutex);
        s_pk = pk;
        s_state = ok ? AdbKeyState::Ready : AdbKeyState::Failed;
        s_generating = false;
    }
    vTaskDelete(nullptr);
}

AdbKeyState adbKeyEnsure()
{
    std::lock_guard<std::mutex> g(s_key_mutex);
    if (s_pk) return AdbKeyState::Ready;
    if (s_generating) return AdbKeyState::Generating;
    if (!s_loaded_once)
    {
        AdbLoad l = adbKeyLoad(&s_pk);
        if (l == AdbLoad::Retry)
        {
            Debug_printv("adb: could not read %s now (flash or memory), will retry", ADB_KEY_PATH);
            s_state = AdbKeyState::Failed;
            return s_state;
        }
        s_loaded_once = true;
        if (l == AdbLoad::Loaded)
        {
            s_state = AdbKeyState::Ready;
            return s_state;
        }
    }
    s_generating = true;
    if (xTaskCreatePinnedToCore(adbKeyGenTask, "adb_keygen", ADB_KEY_GEN_STACK, nullptr, 3, nullptr, 0) != pdPASS)
    {
        Debug_printv("adb: could not start key generation task");
        s_generating = false;
        s_state = AdbKeyState::Failed;
        return s_state;
    }
    s_state = AdbKeyState::Generating;
    return s_state;
}

bool adbKeySign(const std::string &token, std::string &sig)
{
    std::lock_guard<std::mutex> g(s_key_mutex);
    if (!s_pk || token.size() != 20) return false;
    AdbDrbg *d = adbDrbgNew();
    if (!d) return false;
    unsigned char out[ADB_KEY_BITS / 8];
    int rc = mbedtls_rsa_pkcs1_sign(mbedtls_pk_rsa(*s_pk), mbedtls_ctr_drbg_random, &d->drbg, MBEDTLS_MD_SHA1, 20,
                                    (const unsigned char *)token.data(), out);
    adbDrbgFree(d);
    if (rc != 0) return false;
    sig.assign((const char *)out, sizeof(out));
    return true;
}

// n or rr as 64 little-endian 32-bit words, word 0 least significant.
static bool adbMpiWords(const mbedtls_mpi *x, uint32_t w[64])
{
    unsigned char be[256];
    if (mbedtls_mpi_write_binary(x, be, sizeof(be)) != 0) return false;
    for (int i = 0; i < 64; i++)
    {
        const unsigned char *p = be + 256 - 4 * (i + 1);
        w[i] = ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
    }
    return true;
}

std::string adbKeyPublicBlob()
{
    std::lock_guard<std::mutex> g(s_key_mutex);
    if (!s_pk) return "";
    if (!s_blob.empty()) return s_blob;
    mbedtls_mpi n, rr;
    mbedtls_mpi_init(&n);
    mbedtls_mpi_init(&rr);
    uint32_t nw[64], rw[64];
    bool ok = mbedtls_rsa_export(mbedtls_pk_rsa(*s_pk), &n, nullptr, nullptr, nullptr, nullptr) == 0 &&
              mbedtls_mpi_lset(&rr, 1) == 0 && mbedtls_mpi_shift_l(&rr, 4096) == 0 &&
              mbedtls_mpi_mod_mpi(&rr, &rr, &n) == 0 && adbMpiWords(&n, nw) && adbMpiWords(&rr, rw);
    mbedtls_mpi_free(&n);
    mbedtls_mpi_free(&rr);
    if (ok) s_blob = adbPublicKeyBlob(nw, rw, ADB_KEY_EXPONENT, "meatloaf@cast");
    return s_blob;
}

#endif // DISABLE_CAST
