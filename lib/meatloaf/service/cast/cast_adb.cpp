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

#endif // DISABLE_CAST
