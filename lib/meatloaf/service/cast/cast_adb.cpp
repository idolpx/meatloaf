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

// ADB wire protocol and Fire TV shell helpers. Pure: natively tested in test_cast.
// MEATLOAF-GATE
#if !defined(DISABLE_CAST) && !defined(MIN_CONFIG)

#include "cast_adb.h"

#include <mbedtls/asn1.h>
#include <mbedtls/bignum.h>
#include <mbedtls/pem.h>
#include <mbedtls/pk.h>

#include <cctype>
#include <cstring>
#include <cstdlib>
#include <vector>

static void adbPut32(std::string &s, uint32_t v)
{
    for (int i = 0; i < 4; i++) s.push_back((char)((v >> (8 * i)) & 0xFF));
}

static uint32_t adbGet32(const std::string &s, size_t o)
{
    return (uint32_t)(uint8_t)s[o] | ((uint32_t)(uint8_t)s[o + 1] << 8) | ((uint32_t)(uint8_t)s[o + 2] << 16) |
           ((uint32_t)(uint8_t)s[o + 3] << 24);
}

std::string adbEncode(const AdbMessage &m)
{
    uint32_t sum = 0;
    for (char c : m.data) sum += (uint8_t)c;
    std::string out;
    out.reserve(24 + m.data.size());
    adbPut32(out, m.command);
    adbPut32(out, m.arg0);
    adbPut32(out, m.arg1);
    adbPut32(out, (uint32_t)m.data.size());
    adbPut32(out, sum);
    adbPut32(out, m.command ^ 0xFFFFFFFFu);
    out += m.data;
    return out;
}

AdbTake adbTakeMessage(std::string &buf, AdbMessage &out, uint32_t max_data)
{
    if (buf.size() < 24) return AdbTake::Need;
    uint32_t cmd = adbGet32(buf, 0);
    uint32_t len = adbGet32(buf, 12);
    if (adbGet32(buf, 20) != (cmd ^ 0xFFFFFFFFu) || len > max_data) return AdbTake::Bad;
    if (buf.size() < 24 + (size_t)len) return AdbTake::Need;
    out.command = cmd;
    out.arg0 = adbGet32(buf, 4);
    out.arg1 = adbGet32(buf, 8);
    out.data = buf.substr(24, len);
    buf.erase(0, 24 + (size_t)len);
    return AdbTake::Message;
}

AdbMessage adbConnectMessage()
{
    return AdbMessage{ADB_CNXN, ADB_VERSION, ADB_MAXDATA, std::string("host::meatloaf\0", 15)};
}

uint32_t adbN0Inv(uint32_t n0)
{
    uint32_t x = n0; // Newton: each step doubles the correct low bits (n0 * n0 == 1 mod 8)
    for (int i = 0; i < 5; i++) x *= 2u - n0 * x;
    return 0u - x;
}

std::string adbBase64(const std::string &bytes)
{
    static const char T[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    size_t i = 0;
    for (; i + 2 < bytes.size(); i += 3)
    {
        uint32_t v = ((uint8_t)bytes[i] << 16) | ((uint8_t)bytes[i + 1] << 8) | (uint8_t)bytes[i + 2];
        out += T[v >> 18]; out += T[(v >> 12) & 63]; out += T[(v >> 6) & 63]; out += T[v & 63];
    }
    size_t rest = bytes.size() - i;
    if (rest)
    {
        uint32_t v = (uint8_t)bytes[i] << 16;
        if (rest == 2) v |= (uint8_t)bytes[i + 1] << 8;
        out += T[v >> 18]; out += T[(v >> 12) & 63];
        out += rest == 2 ? T[(v >> 6) & 63] : '=';
        out += '=';
    }
    return out;
}

std::string adbPublicKeyBlob(const uint32_t n[64], const uint32_t rr[64], uint32_t e, const std::string &name)
{
    std::string raw;
    raw.reserve(524);
    adbPut32(raw, 64);
    adbPut32(raw, adbN0Inv(n[0]));
    for (int i = 0; i < 64; i++) adbPut32(raw, n[i]);
    for (int i = 0; i < 64; i++) adbPut32(raw, rr[i]);
    adbPut32(raw, e);
    std::string out = adbBase64(raw) + " " + name;
    out.push_back('\0');
    return out;
}

std::string adbShellQuote(const std::string &s)
{
    std::string out = "'";
    for (char c : s)
    {
        if (c == '\'') out += "'\\''";
        else out += c;
    }
    return out + "'";
}

std::string adbPlayCommand(const CastMedia &m, bool typed)
{
    std::string cmd = "am start -a android.intent.action.VIEW -d ";
    if (m.kind == CastMedia::YouTube) return cmd + adbShellQuote("https://www.youtube.com/watch?v=" + m.value);
    cmd += adbShellQuote(m.value);
    if (typed) cmd += " -t " + adbShellQuote(m.content_type.empty() ? "video/*" : m.content_type);
    return cmd;
}

static std::vector<std::string> adbLines(const std::string &s)
{
    std::vector<std::string> out;
    size_t pos = 0;
    while (pos < s.size())
    {
        size_t nl = s.find('\n', pos);
        if (nl == std::string::npos) nl = s.size();
        std::string line = s.substr(pos, nl - pos);
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        out.push_back(line);
        pos = nl + 1;
    }
    return out;
}

static std::string adbTrimLeft(const std::string &s)
{
    size_t i = s.find_first_not_of(" \t");
    return i == std::string::npos ? "" : s.substr(i);
}

AdbAmResult adbClassifyAmStart(const std::string &out, std::string &err)
{
    if (out.find("unable to resolve Intent") != std::string::npos) return AdbAmResult::NoActivity;
    for (const std::string &raw : adbLines(out))
    {
        std::string line = adbTrimLeft(raw);
        if (line.compare(0, 6, "Error:") != 0) continue;
        err = adbTrimLeft(line.substr(6));
        for (char &c : err) c = (char)tolower((unsigned char)c);
        return AdbAmResult::Error;
    }
    return AdbAmResult::Ok;
}

std::string adbKeyCommand(int keycode, int repeat)
{
    if (repeat < 1) repeat = 1;
    if (repeat > 25) repeat = 25;
    std::string cmd = "input keyevent";
    for (int i = 0; i < repeat; i++) cmd += " " + std::to_string(keycode);
    return cmd;
}

// The integer after `key` in `s` (e.g. "position=" -> 62000); false when absent or malformed.
static bool adbNumberAfter(const std::string &s, const char *key, long &out)
{
    size_t p = s.find(key);
    if (p == std::string::npos) return false;
    const char *start = s.c_str() + p + strlen(key);
    char *end = nullptr;
    long v = strtol(start, &end, 10);
    if (end == start) return false;
    out = v;
    return true;
}

// `cat /proc/uptime` ("700042.27 2635174.00") in milliseconds; -1 when no line is one.
static double adbUptimeMs(const std::vector<std::string> &lines)
{
    for (const std::string &l : lines)
    {
        if (l.empty() || l[0] < '0' || l[0] > '9') continue;
        char *end = nullptr;
        double up = strtod(l.c_str(), &end);
        if (end && *end == ' ' && l.find('=') == std::string::npos) return up * 1000.0;
    }
    return -1;
}

bool adbParseMediaSession(const std::string &dumpsys, CastStatus &out)
{
    // A session's record runs from its package= line to the next one.
    std::vector<std::string> lines = adbLines(dumpsys);
    const double uptime_ms = adbUptimeMs(lines);
    std::vector<std::string> blocks;
    for (const std::string &raw : lines)
    {
        std::string line = adbTrimLeft(raw);
        if (line.compare(0, 8, "package=") == 0) blocks.push_back("");
        if (!blocks.empty()) blocks.back() += line + "\n";
    }
    for (const std::string &b : blocks)
    {
        if (b.find("\nactive=true\n") == std::string::npos) continue;
        size_t ps = b.find("PlaybackState {");
        if (ps == std::string::npos) continue;
        std::string pstate = b.substr(ps);
        long st = 0;
        if (!adbNumberAfter(pstate, "state=", st)) continue;
        CastState state;
        if (st == 3) state = CastState::Playing;
        else if (st == 2) state = CastState::Paused;
        else if (st == 6) state = CastState::Buffering;
        else if (st == 7) state = CastState::Error;
        else continue;
        CastStatus s;
        s.state = state;
        long v = 0;
        if (adbNumberAfter(pstate, "position=", v) && v >= 0)
        {
            // The position is as of `updated` (elapsed-realtime ms); while playing, add what has
            // played since then.
            double pos = (double)v;
            long updated = 0;
            size_t sp = pstate.find("speed=");
            double speed = sp == std::string::npos ? 0 : strtod(pstate.c_str() + sp + 6, nullptr);
            if (state == CastState::Playing && speed > 0 && uptime_ms > 0 &&
                adbNumberAfter(pstate, "updated=", updated) && updated > 0 && uptime_ms > updated)
                pos += (uptime_ms - (double)updated) * speed;
            s.position = (int32_t)(pos / 1000);
        }
        if (adbNumberAfter(b, "duration=", v) && v >= 0) s.duration = (int32_t)(v / 1000);
        size_t pk = b.find('\n');
        s.source = b.substr(8, pk - 8);
        out = s;
        return true;
    }
    return false;
}

bool adbSilkFocused(const std::string &dumpsys_window)
{
    for (const std::string &raw : adbLines(dumpsys_window))
        if (raw.find("mCurrentFocus=") != std::string::npos && raw.find("com.amazon.cloud9") != std::string::npos)
            return true;
    return false;
}

std::string adbStopCommand(const CastStatus &st)
{
    if (st.state != CastState::Playing && st.state != CastState::Paused && st.state != CastState::Buffering)
        return "";
    std::string pkg = st.source == "browser" ? "com.amazon.cloud9" : st.source;
    if (pkg.empty()) return "";
    for (char c : pkg)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_'))
            return "";
    return "am force-stop " + pkg;
}

bool adbKeyParseNoMemory(int rc)
{
    // mbedtls returns -(high + low): the high-level part is a multiple of 0x80, the low-level
    // part is below it.
    const int low = -(-rc & 0x7F), high = rc - low;
    return low == MBEDTLS_ERR_MPI_ALLOC_FAILED || low == MBEDTLS_ERR_ASN1_ALLOC_FAILED ||
           high == MBEDTLS_ERR_PEM_ALLOC_FAILED || high == MBEDTLS_ERR_PK_ALLOC_FAILED;
}

#endif // DISABLE_CAST
