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

#ifndef IEC_DEVICE_IDENTITY_H
#define IEC_DEVICE_IDENTITY_H

// Parser for the answer to "UI" on a device's command channel (channel 15).
// No device includes: this is compiled natively by test_device_identity.

#include <cstdint>
#include <cstdlib>
#include <cstring>

// What a device is, as far as a probe can tell.
enum IECDeviceKind : uint8_t {
    IEC_KIND_UNKNOWN = 0,   // answered, but gave no usable identity
    IEC_KIND_DRIVE,         // has a command channel and named its DOS
    IEC_KIND_PRINTER,       // in the printer address range, not probed
};

struct IECDeviceIdentity {
    uint8_t       code;     // numeric part of the status line, e.g. 73
    IECDeviceKind kind;
    char          name[40]; // the DOS name, e.g. "CBM DOS V2.6 1541"
};

// "73,CBM DOS V2.6 1541,00,00" -> code 73, kind drive, "CBM DOS V2.6 1541".
// "73," -> code 73, kind unknown, no name.
// Returns false for an empty line, a line with no comma, or a numeric part
// that is not a number (0-255).
bool iecParseIdentity(const char* status, IECDeviceIdentity* out);

#endif // IEC_DEVICE_IDENTITY_H
