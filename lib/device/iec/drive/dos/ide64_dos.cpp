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

void Ide64Dos::cmdPartitionAdmin(const std::string& args)
{
    std::vector<std::string> a = mstr::split(args, ',');
    for ( auto &x : a )
        mstr::trim(x);
    MFile *cwd = m_host.dosCwd();
    std::string url = cwd ? HDDImageRegistry::containerOf(cwd->url) : std::string();
    if ( a.empty() || url.empty() )
    {
        m_host.dosSetStatus(a.empty() ? ST_SYNTAX_UNKNOWN : ST_SYNTAX_INVALID);
        return;
    }
    auto number = [](const std::string& s, long lo, long hi, long* out) {
        char *end = nullptr;
        long v = strtol(s.c_str(), &end, 10);
        if ( s.empty() || *end != '\0' || v < lo || v > hi ) return false;
        *out = v;
        return true;
    };
    const std::string& verb = a[0];
    uint8_t st = ST_SYNTAX_UNKNOWN;

    if ( verb == "create" && a.size() >= 2 && a.size() <= 4 )
    {
        bool geos = false;
        long mb = 0;
        bool ok = !a[1].empty();
        for ( size_t i = 2; ok && i < a.size(); i++ )
        {
            if ( a[i] == "geos" ) geos = true;
            else if ( a[i] == "cfs" || a[i].empty() ) {}
            else ok = number(a[i], 1, 4095, &mb);
        }
        uint8_t slot = 0;
        if ( ok )
        {
            std::string name = a[1];
            st = HDDImageRegistry::admin(url, [&](MStream *s) {
                return CfsAdmin::createPartition(s, name, geos, (uint32_t) mb * 2048, &slot);
            });
            if ( st == ST_OK )
            {
                m_host.dosSetStatus(ST_OK, slot, 0);
                invalidateListings();
                return;
            }
        }
    }
    else if ( verb == "delete" && a.size() >= 2 )
    {
        std::vector<uint8_t> numbers;
        bool ok = true;
        for ( size_t i = 1; ok && i < a.size(); i++ )
        {
            long n = 0;
            ok = number(a[i], 1, 16, &n);
            numbers.push_back((uint8_t) n);
        }
        if ( ok )
            st = HDDImageRegistry::admin(url, [&](MStream *s) { return CfsAdmin::deletePartitions(s, numbers); });
    }
    else if ( verb == "default" && a.size() == 2 )
    {
        long n = 0;
        if ( number(a[1], 1, 16, &n) )
            st = HDDImageRegistry::admin(url, [&](MStream *s) { return CfsAdmin::setDefault(s, (uint8_t) n); });
    }
    else if ( verb == "pack" && a.size() == 1 )
        st = HDDImageRegistry::pack(url);

    invalidateListings();
    m_host.dosSetStatus(st);
}

#endif
