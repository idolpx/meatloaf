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

// The N: device (lib/device/iec/network.cpp) with HTTP as its only protocol
// (see test_n_file_protocols/device_sources.cpp).

#include "n_http.h"

#include <memory>
#include <string>
#include <unordered_map>

class NetworkProtocolFactory
{
public:
    static std::unique_ptr<NetworkProtocol> createProtocol(const std::string &scheme, NetworkData &d)
    {
        if (scheme == "http")
            return std::make_unique<NetworkProtocolHTTP>(&d.receiveBuffer, &d.transmitBuffer, &d.specialBuffer);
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
