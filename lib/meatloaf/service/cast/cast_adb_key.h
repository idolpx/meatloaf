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

// The RSA-2048 key Meatloaf presents to Fire TVs over ADB. One key for every TV, kept as PEM on
// INTERNAL flash at /.sys/secrets/adbkey (never the SD card: a new key means a new prompt on every TV).
#pragma once
#include <string>

enum class AdbKeyState { Ready, Generating, Failed };

// Loads the key once. When it is missing or unreadable, starts ONE background generation task and
// answers Generating until it finishes; Failed when generation failed (the next call retries).
AdbKeyState adbKeyEnsure();
// PKCS#1 v1.5 signature of the 20-byte AUTH token, treated as a SHA-1 digest. 256 bytes.
bool adbKeySign(const std::string &token, std::string &sig);
// Android's public-key text for AUTH RSAPUBLICKEY ("<base64> meatloaf@cast\0"). Empty unless Ready.
std::string adbKeyPublicBlob();
