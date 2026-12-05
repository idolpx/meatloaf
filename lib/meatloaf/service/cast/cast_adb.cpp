// ADB wire protocol and Fire TV shell helpers. Pure: natively tested in test_cast.
// MEATLOAF-GATE
#if !defined(DISABLE_CAST) && !defined(MIN_CONFIG)

#include "cast_adb.h"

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

#endif // DISABLE_CAST
