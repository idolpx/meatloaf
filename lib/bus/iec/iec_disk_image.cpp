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

#include "iec_disk_image.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>

static uint16_t zone1541(uint16_t track)
{
    if (track <= 17) return 21;
    if (track <= 24) return 19;
    if (track <= 30) return 18;
    return 17;
}

uint16_t iecSectorsPerTrack(IECImageFormat fmt, uint16_t track)
{
    if (track == 0) return 0;
    switch (fmt) {
    case IEC_IMG_D64: return track <= 35 ? zone1541(track) : 0;
    case IEC_IMG_D71: return track <= 70 ? zone1541(track <= 35 ? track : track - 35) : 0;
    case IEC_IMG_D81: return track <= 80 ? 40 : 0;
    case IEC_IMG_DNP: return 256;   // bounded by the partition's own track count
    default:          return 0;
    }
}

IECGeometry iecGeometry(IECImageFormat fmt, uint16_t nativeTracks)
{
    switch (fmt) {
    case IEC_IMG_D64: return { fmt, 35, 683 };
    case IEC_IMG_D71: return { fmt, 70, 1366 };
    case IEC_IMG_D81: return { fmt, 80, 3200 };
    case IEC_IMG_DNP: return { fmt, nativeTracks, (uint32_t) nativeTracks * 256 };
    default:          return { fmt, 0, 0 };
    }
}

uint32_t iecImageSize(const IECGeometry& g, bool withErrors)
{
    return g.blocks * (withErrors ? 257u : 256u);
}

IECImageFormat iecFormatFromName(const char* filename)
{
    if (!filename) return IEC_IMG_UNKNOWN;
    const char* dot = strrchr(filename, '.');
    if (!dot || strchr(dot, '/')) return IEC_IMG_UNKNOWN;
    if (!strcasecmp(dot, ".d64")) return IEC_IMG_D64;
    if (!strcasecmp(dot, ".d71")) return IEC_IMG_D71;
    if (!strcasecmp(dot, ".d81")) return IEC_IMG_D81;
    if (!strcasecmp(dot, ".dnp")) return IEC_IMG_DNP;
    if (!strcasecmp(dot, ".dhd")) return IEC_IMG_DHD;
    return IEC_IMG_UNKNOWN;
}

IECImageFormat iecFormatFromPartitionType(uint8_t cmdType)
{
    switch (cmdType) {
    case 1:  return IEC_IMG_DNP;
    case 2:  return IEC_IMG_D64;
    case 3:  return IEC_IMG_D71;
    case 4:  return IEC_IMG_D81;
    default: return IEC_IMG_UNKNOWN;
    }
}

static bool is2(const uint8_t* b, char c0, char c1)
{
    return b && b[0] == (uint8_t) c0 && b[1] == (uint8_t) c1;
}

IECDriveType iecClassifyDrive(const uint8_t fea4[2], const uint8_t a6e8[2],
                              const uint8_t e5c5[2], const char* uiStatus)
{
    if (is2(fea4, 'H', 'D')) return IEC_DRV_CMD_HD;
    if (is2(fea4, 'F', 'D')) return IEC_DRV_CMD_FD;
    if (is2(fea4, 'R', 'L')) return IEC_DRV_CMD_RAMLINK;
    if (is2(fea4, 'R', 'D')) return IEC_DRV_CMD_RD;
    if (is2(a6e8, '5', '8')) return IEC_DRV_1581;
    if (is2(e5c5, '5', '7')) return IEC_DRV_1571;
    if (is2(e5c5, '5', '4')) return IEC_DRV_1541;
    if (uiStatus) {
        if (strstr(uiStatus, "1581")) return IEC_DRV_1581;
        if (strstr(uiStatus, "1571")) return IEC_DRV_1571;
        if (strstr(uiStatus, "1541")) return IEC_DRV_1541;
        if (strstr(uiStatus, "SD2IEC")) return IEC_DRV_SD2IEC;
    }
    return IEC_DRV_UNKNOWN;
}

const char* iecDriveName(IECDriveType t)
{
    switch (t) {
    case IEC_DRV_1541:        return "1541";
    case IEC_DRV_1571:        return "1571";
    case IEC_DRV_1581:        return "1581";
    case IEC_DRV_CMD_HD:      return "CMD HD";
    case IEC_DRV_CMD_FD:      return "CMD FD";
    case IEC_DRV_CMD_RAMLINK: return "CMD RAMLink";
    case IEC_DRV_CMD_RD:      return "CMD RAMDrive";
    case IEC_DRV_SD2IEC:      return "SD2IEC";
    default:                  return "unknown";
    }
}

IECImageFormat iecChooseDumpFormat(IECDriveType drive, IECImageFormat requested,
                                   const char** why)
{
    *why = nullptr;
    switch (drive) {
    case IEC_DRV_1541:
        if (requested == IEC_IMG_UNKNOWN || requested == IEC_IMG_D64) return IEC_IMG_D64;
        *why = "a 1541 dumps to .d64 only";
        return IEC_IMG_UNKNOWN;
    case IEC_DRV_1571:
        if (requested == IEC_IMG_UNKNOWN || requested == IEC_IMG_D71) return IEC_IMG_D71;
        if (requested == IEC_IMG_D64) return IEC_IMG_D64;
        *why = "a 1571 dumps to .d71 or .d64";
        return IEC_IMG_UNKNOWN;
    case IEC_DRV_1581:
        if (requested == IEC_IMG_UNKNOWN || requested == IEC_IMG_D81) return IEC_IMG_D81;
        *why = "a 1581 dumps to .d81 only";
        return IEC_IMG_UNKNOWN;
    case IEC_DRV_CMD_HD:
        if (requested == IEC_IMG_UNKNOWN || requested == IEC_IMG_DHD) return IEC_IMG_DHD;
        *why = "a whole CMD HD dumps to .dhd; name a partition (p<n>) for other formats";
        return IEC_IMG_UNKNOWN;
    case IEC_DRV_CMD_FD:
    case IEC_DRV_CMD_RAMLINK:
    case IEC_DRV_CMD_RD:
        *why = "dump this drive one partition at a time (p<n>)";
        return IEC_IMG_UNKNOWN;
    default:
        if (requested == IEC_IMG_D64 || requested == IEC_IMG_D71 || requested == IEC_IMG_D81)
            return requested;
        *why = "drive type unknown; name the file .d64, .d71 or .d81 to choose a layout";
        return IEC_IMG_UNKNOWN;
    }
}

bool iecCanWrite(IECDriveType drive, IECImageFormat partitionFmt,
                 IECImageFormat image, const char** why)
{
    *why = nullptr;
    if (partitionFmt != IEC_IMG_UNKNOWN) {
        if (image == partitionFmt) return true;
        *why = "image format does not match the partition type";
        return false;
    }
    switch (drive) {
    case IEC_DRV_1541:
        if (image == IEC_IMG_D64) return true;
        *why = "a 1541 takes .d64 only";
        return false;
    case IEC_DRV_1571:
        if (image == IEC_IMG_D64 || image == IEC_IMG_D71) return true;
        *why = "a 1571 takes .d64 or .d71";
        return false;
    case IEC_DRV_1581:
        if (image == IEC_IMG_D81) return true;
        *why = "a 1581 takes .d81 only";
        return false;
    case IEC_DRV_CMD_HD:
    case IEC_DRV_CMD_FD:
    case IEC_DRV_CMD_RAMLINK:
    case IEC_DRV_CMD_RD:
        *why = "write a CMD drive one partition at a time (p<n>)";
        return false;
    default:
        *why = "drive type unknown; refusing to overwrite it";
        return false;
    }
}

uint8_t iecErrorByte(uint8_t dosCode)
{
    if (dosCode <= 1) return 0x01;
    if (dosCode >= 20 && dosCode <= 29) return dosCode - 18;
    return 0;
}

void IECDumpTally::reset()
{
    errors = 0;
    for (uint32_t i = 0; i < blocks; i++) errorBytes[i] = 0x01;
}

void IECDumpTally::record(uint32_t idx, uint8_t dosCode)
{
    if (idx >= blocks) return;
    uint8_t b = iecErrorByte(dosCode);
    if (b == 0) b = 0x01;            // not a disk error code: nothing to store
    errorBytes[idx] = b;
    if (b != 0x01) errors++;
}

bool iecDumpShouldAbort(uint8_t consecutiveFatal)
{
    return consecutiveFatal >= 1;
}

static bool iecIdByteSafe(uint8_t c)
{
    return c >= 0x20 && c <= 0x7E && c != ',' && c != ':' && c != '*' && c != '?' && c != '=';
}

void iecFormatCommand(char* out, size_t size, uint8_t id0, uint8_t id1)
{
    if (!iecIdByteSafe(id0) || !iecIdByteSafe(id1)) { id0 = '7'; id1 = '1'; }
    snprintf(out, size, "N0:D71,%c%c", (char) id0, (char) id1);
}

uint8_t iecU2StrayTargets(uint8_t s, uint8_t out[2])
{
    uint8_t n = 0;
    if (s >= 10) out[n++] = (uint8_t)(s / 10);
    if (s >= 100) out[n++] = (uint8_t)(s / 100);
    return n;
}

uint32_t iecBlockIndex(IECImageFormat fmt, uint16_t t, uint8_t s)
{
    uint32_t idx = 0;
    for (uint16_t tr = 1; tr < t; tr++) idx += iecSectorsPerTrack(fmt, tr);
    return idx + s;
}
