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

#include "open_raw.h"

#include "meatloaf.h"

MFile* iecResolveOpenFilename(MFile* cwd, const std::string& name,
                              bool rawFilenameOpen)
{
    if (rawFilenameOpen && cwd != nullptr)
    {
        // Krill requests literal directory entries. Do not go through
        // MFile::cd(), which treats a leading scheme-like prefix (e.g. the
        // Side B file "T:") as a URL and other spellings as navigation instead
        // of a file in the mounted directory. FileRawName also keeps a leading
        // ':' in the entry name so the Side B wildcard ": .*" still matches its
        // entry.
        std::string base = cwd->fullUrl();
        if (!base.empty() && base.back() != '/')
            base.push_back('/');
        return MFSOwner::FileRawName(base + name);
    }
    if (name == "*" && !cwd->isDirectory())
    {
        // m_cwd already points directly at a file (e.g. CD'd onto a file
        // instead of its parent directory) — LOAD"*" should load that file
        // rather than wildcard-matching within it.
        return MFSOwner::File(cwd->url);
    }
    return cwd->cd(name);
}
