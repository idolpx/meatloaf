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

// Translation units for test_qrcode, included by relative path (see
// test/native/test_disk_write/engine_sources.cpp for why).
#include "../../../lib/utils/punycode.cpp"
#undef min
#include "../../../lib/utils/U8Char.cpp"
#include "../../../lib/utils/string_utils.cpp"
#include "../../../lib/utils/peoples_url_parser.cpp"
#include "../../../lib/qrcode/qrmanager.cpp"

#define NATIVE_STUBS_REAL_UTILS 1
#include "compat_gettimeofday.h"
#include "../../../lib/compat/compat_gettimeofday.c"
#include "../../../lib/utils/utils.cpp"
#include "../test_disk_write/native_stubs.cpp"

int sam(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    abort();
}
