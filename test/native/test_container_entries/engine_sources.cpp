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

// Pulls in the exact translation units the container entry-lookup tests need,
// by #include-ing the real .cpp files by relative path. See
// test/native/test_disk_write/engine_sources.cpp for the full explanation of
// why PlatformIO's library dependency finder can't be used here.
#include "../../../lib/utils/punycode.cpp"
// punycode.cpp #define's a bare `min(a,b)` macro with no matching #undef, and
// this file concatenates several .cpp files into ONE translation unit, so it
// would otherwise leak forward into later std::min(...) calls.
#undef min
#include "../../../lib/utils/U8Char.cpp"
#include "../../../lib/utils/string_utils.cpp"
#include "../../../lib/meatloaf/meat_media.cpp"
#include "../../../lib/meatloaf/media/archive/ark.cpp"
#include "../../../lib/meatloaf/media/archive/lbr.cpp"
#include "../../../lib/meatloaf/media/archive/lnx.cpp"
#include "../../../lib/meatloaf/media/tape/t64.cpp"

// Link-only stubs for symbols meatloaf.h references but these tests never
// call. Shared verbatim with the disk-write suite rather than copied.
#include "../test_disk_write/native_stubs.cpp"
