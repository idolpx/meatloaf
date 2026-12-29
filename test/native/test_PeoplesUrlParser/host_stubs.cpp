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

// Host-only link stubs for this suite, on top of the shared
// test_disk_write/native_stubs.cpp.
#include <cstdio>
#include <cstdlib>

#include "meatloaf.h"

// MFile's one-argument constructor, verbatim from meatloaf.cpp. The real
// resetURL() is linked from peoples_url_parser.cpp.
MFile::MFile(std::string path)
{
    resetURL(path, true);
}

// utils.cpp carries util_sam_say(), which calls into the SAM speech
// synthesizer. No URL test can reach it, so the entry point is stubbed rather
// than compiling an audio synthesizer into this suite.
int sam(int argc, char** argv)
{
    (void)argc;
    (void)argv;
    fprintf(stderr, "host_stubs: SAM speech called unexpectedly\n");
    abort();
}
