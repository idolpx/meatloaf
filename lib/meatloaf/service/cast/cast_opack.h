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

// OPACK, Apple's compact serialization used by the Companion protocol.
// Derived from pyatv's support/opack.py (MIT). The encoder never emits
// back-references. The decoder resolves them the way pyatv does: strings,
// data, ints over one byte, floats, dates and UUIDs join the reference list
// when first decoded, containers and one-byte values do not, duplicates are
// not added twice. Reference indexes C1..C4 carry 1..4 bytes, as in pyatv's
// decoder.
#if !defined(DISABLE_CAST) && !defined(DISABLE_AIRPLAY2) && !defined(MIN_CONFIG) // MEATLOAF-GATE
#pragma once

#include "cast_bplist.h"
#include <string>

// Types used: Null, Bool, Int, Real, String, Data, Array, Dict.
std::string opackEncode(const BValue &v);
// False on malformed input or trailing bytes; never reads past `in`. Nesting
// is capped at 16, values at 4096 and decoded bytes at 512 KB.
bool opackDecode(const std::string &in, BValue &out);
#endif // MEATLOAF-GATE
