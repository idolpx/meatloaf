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

#ifndef IEC_DOS_OPEN_RAW_H
#define IEC_DOS_OPEN_RAW_H

#include <string>

class MFile;

// Resolve the file opened from the drive's current directory. A fast-loader
// raw open (Krill) names a literal directory entry, so it must stay inside the
// mounted directory and call MFSOwner::FileRawName() instead of MFile::cd()
// or the normal cleanup in MFSOwner::File().
MFile* iecResolveOpenFilename(MFile* cwd, const std::string& name,
                              bool rawFilenameOpen);

#endif // IEC_DOS_OPEN_RAW_H
