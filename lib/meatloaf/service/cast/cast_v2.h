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

// Take one length-prefixed frame off the front of `buf` (bytes as read from
// the socket). 1 = a frame was decoded into `out` and removed from `buf`;
// 0 = more bytes needed; -1 = the stream is unusable (length over max_len, or
// a body that does not decode) and the connection must be dropped.
int castV2TakeFrame(std::string &buf, CastV2Message &out, size_t max_len = 65536);
