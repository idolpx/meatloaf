// The RSA-2048 key Meatloaf presents to Fire TVs over ADB. One key for every TV, kept as PEM on
// INTERNAL flash at /.sys/adbkey (never the SD card: a new key means a new prompt on every TV).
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
