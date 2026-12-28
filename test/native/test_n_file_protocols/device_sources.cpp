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

// The N: device (lib/device/iec/network.cpp) with the parts a file command does
// not need left out: the LEDs, the JSON parser and the protocols other than the
// three under test. Each is replaced by defining its header's include guard.

#include "n_device.h"

#include <memory>
#include <string>
#include <unordered_map>

#include "../../../lib/network-protocol/FTP.h"
#include "../../../lib/network-protocol/SMB.h"
#include "../../../lib/network-protocol/TNFS.h"

class NetworkProtocolFactory
{
public:
    static std::unique_ptr<NetworkProtocol> createProtocol(const std::string &scheme, NetworkData &d)
    {
        if (scheme == "smb")
            return std::make_unique<NetworkProtocolSMB>(&d.receiveBuffer, &d.transmitBuffer, &d.specialBuffer);
        if (scheme == "ftp")
            return std::make_unique<NetworkProtocolFTP>(&d.receiveBuffer, &d.transmitBuffer, &d.specialBuffer);
        if (scheme == "tnfs")
            return std::make_unique<NetworkProtocolTNFS>(&d.receiveBuffer, &d.transmitBuffer, &d.specialBuffer);
        return nullptr;
    }
};
#define NETWORK_PROTOCOL_FACTORY_H

static struct
{
    bool activity;
    void status(uint8_t) {}
} LEDS;
#define LED_H
#define DISPLAY_H

#include "../../../lib/device/iec/network.cpp"
