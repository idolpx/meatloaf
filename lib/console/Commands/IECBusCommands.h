// Meatloaf - A Commodore 64/128 multi-device emulator
// https://github.com/idolpx/meatloaf
// Copyright(C) 2027 James Johnston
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

#pragma once

// The "iec" console commands that need nothing but the bus: "iec scan",
// "iec state" and "iec send". They are kept apart from IECCommands.cpp, which
// also needs the drive, the configuration and the display, so that VICE's
// Meatloaf library can be built with them.

#include <cstdint>
#include <string>

class IECBusHandler;

// What "iec scan" keeps. The firmware keeps it in devices.json.
struct IecScanStore {
    virtual ~IecScanStore() {}
    virtual void forgetPhysical(uint8_t devnr) = 0;
    virtual void recordPhysical(uint8_t devnr, const char *kind, const char *type) = 0;
    // Called once the device is switched off, before the line that says so is printed.
    virtual void recordVirtualDisabled(uint8_t devnr) = 0;
    virtual const char *virtualTypeLabel(uint8_t devnr) = 0;
    virtual bool save() = 0;    // false when nothing is kept
};

using IecPrint = void (*)(const char *format, ...);

// The IDs "iec scan [first] [last]" asks for, 4-30 when it names none. Returns
// false with the message in error (no line end) when they are not valid.
bool iecParseScanRange(int argc, char **argv, uint8_t &first, uint8_t &last, const char *&error);

// argv is the whole command line, argv[0] being "iec". They return
// EXIT_SUCCESS or EXIT_FAILURE.
int iecScan(IECBusHandler &bus, IecScanStore &store, IecPrint print, int argc, char **argv);
int iecState(IECBusHandler &bus, IecPrint print, int argc, char **argv);
int iecSend(IECBusHandler &bus, IecPrint print, int argc, char **argv);

// Rejoin the tokens the console split on whitespace.  Runs of whitespace
// collapse to one space, because that is all the splitter leaves behind -- put
// the text in quotes when the exact spacing matters.
std::string joinArgs(int argc, char **argv, int from);
