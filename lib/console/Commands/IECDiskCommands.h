#pragma once

// "iec dump", "iec write" and "iec copy": whole disks and CMD partitions
// between a physical drive and an image file, or between two drives.

#include <string>

#ifdef BUILD_IEC
int iecDiskDump(int argc, char **argv);
int iecDiskWrite(int argc, char **argv);
int iecDiskCopy(int argc, char **argv);

// Whether dump/write/copy send their progress over SRQ ("iec progress").
void iecSetSrqProgress(bool on);
bool iecSrqProgressOn();

// Defined in IECCommands.cpp: a console path resolved to an MFSOwner URL.
std::string iecLocalPath(const char *arg);
#endif
