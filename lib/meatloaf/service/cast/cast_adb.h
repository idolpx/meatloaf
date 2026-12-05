// ADB (Android Debug Bridge) wire protocol and Fire TV shell helpers (pure).
#pragma once
#include "cast_driver.h"
#include <cstdint>
#include <string>

#define ADB_CNXN 0x4e584e43u
#define ADB_AUTH 0x48545541u
#define ADB_OPEN 0x4e45504fu
#define ADB_OKAY 0x59414b4fu
#define ADB_WRTE 0x45545257u
#define ADB_CLSE 0x45534c43u
#define ADB_VERSION 0x01000001u
#define ADB_MAXDATA 4096u
#define ADB_AUTH_TOKEN 1u
#define ADB_AUTH_SIGNATURE 2u
#define ADB_AUTH_RSAPUBLICKEY 3u

struct AdbMessage
{
    uint32_t command = 0, arg0 = 0, arg1 = 0;
    std::string data;
};

// 24-byte little-endian header (command, arg0, arg1, length, byte-sum checksum, ~command) + data.
std::string adbEncode(const AdbMessage &m);

enum class AdbTake { Need, Message, Bad };
// One whole message off the front of `buf`. Bad on a wrong magic or a payload over max_data.
AdbTake adbTakeMessage(std::string &buf, AdbMessage &out, uint32_t max_data);
// CNXN with our version, max payload and "host::meatloaf\0".
AdbMessage adbConnectMessage();
