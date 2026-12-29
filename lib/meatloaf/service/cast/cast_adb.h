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

// -(n0^-1) mod 2^32 for the least significant (odd) modulus word.
uint32_t adbN0Inv(uint32_t n0);
std::string adbBase64(const std::string &bytes);
// Android's public-key text: base64 of {64, n0inv, n[64], rr[64], e} (little-endian words, word 0
// least significant) then " <name>\0". rr = 2^4096 mod n.
std::string adbPublicKeyBlob(const uint32_t n[64], const uint32_t rr[64], uint32_t e, const std::string &name);

// True when a mbedtls_pk_parse_key() error is an allocation failure, alone or added to a
// high-level code: the key may be fine.
bool adbKeyParseNoMemory(int rc);

// Where the RSA key is kept on internal flash, and the file it is written to first. Both must be
// listed in PRIVATE_KEY_FILES.
#define ADB_KEY_PATH "/.sys/adbkey"
#define ADB_KEY_TMP ADB_KEY_PATH ".tmp"

// Writes pem to tmp and renames tmp over path (LittleFS rename replaces atomically), so a power
// cut or a full flash leaves the old file intact. On failure tmp is removed.
bool adbKeyWriteFile(const char *path, const char *tmp, const char *pem);

// Android key codes sent with `input keyevent`.
#define ADB_KEY_PLAY 126
#define ADB_KEY_PAUSE 127
#define ADB_KEY_STOP 86
#define ADB_KEY_FF 90
#define ADB_KEY_REW 89
#define ADB_KEY_NEXT 87
#define ADB_KEY_PREV 88
#define ADB_KEY_VOL_UP 24
#define ADB_KEY_VOL_DOWN 25
#define ADB_KEY_MUTE 164

// One shell argument: '...' with each ' written as '\''.
std::string adbShellQuote(const std::string &s);
// `am start` VIEW of a YouTube watch URL, or of a URL with `-t <type>` (video/* when the type is
// unknown); typed == false leaves -t out, which lets the browser take it.
std::string adbPlayCommand(const CastMedia &m, bool typed);

enum class AdbAmResult { Ok, NoActivity, Error };
// `am start` output: NoActivity when nothing resolves the intent, Error (err = the Error: line,
// lowercased) on any other failure.
AdbAmResult adbClassifyAmStart(const std::string &out, std::string &err);
// "input keyevent K K ..." with `repeat` clamped to 1..25.
std::string adbKeyCommand(int keycode, int repeat);
// `dumpsys media_session`: the first active session with a playing/paused/buffering/error state.
// False when there is none.
bool adbParseMediaSession(const std::string &dumpsys, CastStatus &out);
// `dumpsys window`: the focused window belongs to the Silk browser.
bool adbSilkFocused(const std::string &dumpsys_window);
// The command that ends what `st` reports is playing ("am force-stop <package>"; the browser is
// com.amazon.cloud9), or "" when nothing is playing or the package name is not one.
std::string adbStopCommand(const CastStatus &st);
