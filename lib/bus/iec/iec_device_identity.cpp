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

#include "iec_device_identity.h"

bool iecParseIdentity(const char* status, IECDeviceIdentity* out)
{
    if (out == nullptr)
        return false;

    out->code = 0;
    out->kind = IEC_KIND_UNKNOWN;
    out->name[0] = '\0';

    if (status == nullptr || status[0] == '\0')
        return false;

    // The numeric part runs up to the first comma and must be digits only.
    const char* comma = strchr(status, ',');
    if (comma == nullptr || comma == status)
        return false;

    for (const char* p = status; p < comma; p++)
        if (*p < '0' || *p > '9')
            return false;

    long code = strtol(status, nullptr, 10);
    if (code < 0 || code > 255)
        return false;
    out->code = (uint8_t) code;

    // The name runs from after the comma to the next comma, or to the end.
    const char* name = comma + 1;
    const char* end = strchr(name, ',');
    size_t len = end ? (size_t)(end - name) : strlen(name);

    // Trim the spaces a status line pads the name with ("73, OK,00,00").
    while (len > 0 && *name == ' ') { name++; len--; }
    while (len > 0 && name[len - 1] == ' ') len--;

    if (len >= sizeof(out->name))
        len = sizeof(out->name) - 1;

    memcpy(out->name, name, len);
    out->name[len] = '\0';

    if (out->name[0] != '\0')
        out->kind = IEC_KIND_DRIVE;

    return true;
}
