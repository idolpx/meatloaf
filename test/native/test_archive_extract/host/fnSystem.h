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

// Host stub for the system manager.
//
// modem.cpp reaches exactly one member of it, fnSystem.Net's IPv4 address
// string, which ATI prints. tnfslib.cpp uses the clock and the delays.
#ifndef ML_STUB_FNSYSTEM_H
#define ML_STUB_FNSYSTEM_H

#include <chrono>
#include <cstdint>
#include <string>
#include <thread>

class MlStubNet
{
public:
    std::string get_ip4_address_str() { return "0.0.0.0"; }
};

class MlStubSystem
{
public:
    MlStubNet Net;

    uint64_t millis()
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
                   std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    void delay(uint32_t ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
    void delay_microseconds(uint32_t us) { std::this_thread::sleep_for(std::chrono::microseconds(us)); }
};

extern MlStubSystem fnSystem;

#endif
