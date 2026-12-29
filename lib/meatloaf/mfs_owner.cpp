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

// The string lookup entry points live in their own file so the native
// regression test can compile the real wrappers and stub mfsFileLookup().
#include "meatloaf.h"
#include "mfs_lookup.h"

MFile* MFSOwner::File(std::string path, bool default_fs) {
    return mfsFileLookup(path, default_fs, false);
}

MFile* MFSOwner::FileRawName(std::string path) {
    return mfsFileLookup(path, false, true);
}
