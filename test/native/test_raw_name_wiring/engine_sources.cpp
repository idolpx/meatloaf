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

// Translation units for the raw-name lookup wiring tests, included by relative
// path (see test/native/test_disk_write/engine_sources.cpp for why).
#include "../../../lib/utils/punycode.cpp"
#undef min
#include "../../../lib/utils/U8Char.cpp"
#include "../../../lib/utils/string_utils.cpp"

#define NATIVE_STUBS_REAL_MFSOWNER 1

// The real wiring under test: MFSOwner::FileRawName() and the drive's
// raw-open filename resolver. Their mfsFileLookup() dependency is stubbed in
// test_raw_name_wiring.cpp so the test observes the literal-name flag.
#include "../../../lib/meatloaf/mfs_owner.cpp"
#include "../../../lib/device/iec/drive/dos/open_raw.cpp"

#include "../test_disk_write/native_stubs.cpp"
