// CastV2 CastMessage framing (pure).
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

struct CastV2Message
{
    std::string source, dest, ns, payload;
};

// Returns 4-byte big-endian length prefix + protobuf body.
std::string castV2Encode(const CastV2Message &m);
// body excludes the length prefix. False on truncation/malformed input.
bool castV2Decode(const uint8_t *body, size_t len, CastV2Message &out);
