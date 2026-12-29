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

// Host stub for the system bus.
//
// tnfslib.cpp reaches exactly one member of it, the shutdown flag. The N:
// protocols need the command frame, which lib/bus/iec/iec.h declares like this.
#ifndef ML_STUB_BUS_H
#define ML_STUB_BUS_H

#include <atomic>
#include <cstdint>

union cmdFrame_t
{
    struct
    {
        uint8_t device;
        uint8_t comnd;
        uint8_t aux1;
        uint8_t aux2;
        uint8_t cksum;
    };
    struct
    {
        uint32_t commanddata;
        uint8_t checksum;
    } __attribute__((packed));
};

class MlStubBus
{
public:
    std::atomic<bool> shutting_down{false};
    bool getShuttingDown() { return shutting_down; }
};

extern MlStubBus SYSTEM_BUS;

#endif
