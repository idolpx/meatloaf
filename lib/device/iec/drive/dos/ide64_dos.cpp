// Meatloaf - A Commodore 64/128 multi-device emulator
// https://github.com/idolpx/meatloaf
// Copyright(C) 2020 James Johnston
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

#if defined(BUILD_IEC)

#include "ide64_dos.h"
#include "../../../../../include/cbm_defines.h"
#include "open_spec.h"
#include "../../../../meatloaf/media/hd/hdd.h"

#include <cstring>

bool Ide64Dos::cmdChangePartition(const std::string& command)
{
    return partitionFromCommand(command);
}

// G-P[<partition>] on a CFS image, in the CMD record layout (C64 OS reads the
// partition number from byte 2). A CFS partition is reported as type 1, the
// CMD "native" type, the nearest CMD equivalent. No partition byte (or 255)
// means the selected one; a number with no CFS partition answers 77.
void Ide64Dos::cmdGetPartitionInfo()
{
    int arg = parseGetPartition(m_raw, m_rawLen);
    if ( arg == -2 )
    {
        m_host.dosSetStatus(ST_SYNTAX_INVALID);
        return;
    }
    MFile *cwd = m_host.dosCwd();
    HDDImageRegistry::Image *img = cwd != nullptr
        ? HDDImageRegistry::obtain(HDDImageRegistry::containerOf(cwd->url)) : nullptr;
    if ( img == nullptr )
    {
        m_host.dosSetStatus(ST_SYNTAX_INVALID);
        return;
    }
    const HDDPartition *p = (arg < 0 || arg == 255) ? img->current() : img->byNumber((uint8_t) arg);
    if ( p == nullptr )
    {
        m_host.dosSetStatus(ST_PARTITION_ILLEGAL);
        return;
    }
    uint8_t reply[31];
    buildPartitionInfo(p->number, 0x01, p->name, p->start_lba, p->size / 512, reply);
    m_host.dosSetStatusData((const char *) reply, sizeof(reply));
}

#endif
