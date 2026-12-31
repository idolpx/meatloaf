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

#pragma once

// "iec dump", "iec write" and "iec copy": whole disks and CMD partitions
// between a physical drive and an image file, or between two drives.

#include <cstdint>
#include <string>

#ifdef BUILD_IEC
int iecDiskDump(int argc, char **argv);
int iecDiskWrite(int argc, char **argv);
int iecDiskCopy(int argc, char **argv);

// Run a console command in its own task on the bus task's core. False, with
// nothing run, when there is no memory for the task.
bool iecTryOnHostCore(int (*fn)(int, char**), int argc, char** argv, uint32_t stack, int &rc);

// The same with the stack of a transfer; runs here when there is no memory.
int iecRunOnHostCore(int (*fn)(int, char**), int argc, char** argv);

// "8" -> 8; false for anything that is not a device id 4-30.
bool iecParseId(const char *arg, uint8_t *devnr);
// True, with a message, if a virtual device of Meatloaf answers this ID too.
bool iecVirtualClash(uint8_t devnr);
// The bus lines at the last failure and now.
class IECHost;
void iecPrintLevels(IECHost &host);
// "writing in 5 s"; false when the user pressed ESC.
bool iecCountdown();

// Whether dump/write/copy send their progress over SRQ ("iec progress").
void iecSetSrqProgress(bool on);
bool iecSrqProgressOn();

// Defined in IECCommands.cpp: a console path resolved to an MFSOwner URL.
std::string iecLocalPath(const char *arg);
#endif
