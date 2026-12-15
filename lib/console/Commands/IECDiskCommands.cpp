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

#include "IECDiskCommands.h"

#ifdef BUILD_IEC

#include "../../bus/iec/IECBlockMover.h"
#include "../../bus/iec/IECHost.h"
#include "../../bus/iec/iec.h"
#include "../../bus/iec/iec_disk_image.h"
#include "../../meatloaf/meatloaf.h"
#include "../console_cancel.h"
#include "../Console.h"

#include <esp_timer.h>

#include <cstdlib>
#include <cstring>
#include <memory>

static const char *iecFormatLabel(IECImageFormat f)
{
    switch (f)
    {
    case IEC_IMG_D64: return "D64";
    case IEC_IMG_D71: return "D71";
    case IEC_IMG_D81: return "D81";
    case IEC_IMG_DNP: return "DNP";
    case IEC_IMG_DHD: return "DHD";
    default:          return "?";
    }
}

static const char *iecFormatExt(IECImageFormat f)
{
    switch (f)
    {
    case IEC_IMG_D64: return ".d64";
    case IEC_IMG_D71: return ".d71";
    case IEC_IMG_D81: return ".d81";
    case IEC_IMG_DNP: return ".dnp";
    default:          return "";
    }
}

// "8" -> 8; false for anything that is not a device id 4-30.
static bool iecParseId(const char *arg, uint8_t *devnr)
{
    char *end = nullptr;
    long v = strtol(arg, &end, 10);
    if (end == arg || *end != '\0' || v < 4 || v > 30) return false;
    *devnr = (uint8_t) v;
    return true;
}

// "p3" -> 3; false when the argument is not a partition.
static bool iecParsePartition(const char *arg, uint8_t *part)
{
    if (arg[0] != 'p' && arg[0] != 'P') return false;
    char *end = nullptr;
    long v = strtol(arg + 1, &end, 10);
    if (end == arg + 1 || *end != '\0' || v < 1 || v > 254) return false;
    *part = (uint8_t) v;
    return true;
}

// The type byte and size of a CMD partition with G-P (channel 15 must be
// open). Size bytes 27-29 are 512-byte LBAs; a native track is 128 of them.
static bool iecGetPartition(IECHost &host, uint8_t devnr, uint8_t part,
                            uint8_t *type, uint32_t *sizeLba)
{
    const uint8_t cmd[4] = { 'G', '-', 'P', part };
    if (!host.sendCommandReopen(devnr, cmd, sizeof(cmd))) return false;
    uint8_t rec[31] = { 0 };
    bool eoi = false;
    if (host.readChannel(devnr, IEC_CHANNEL_CMD, rec, sizeof(rec), eoi) < 30) return false;
    *type = rec[0];
    *sizeLba = ((uint32_t) rec[27] << 16) | ((uint32_t) rec[28] << 8) | rec[29];
    return rec[2] == part;
}

// The bus lines as the last failure left them, for the abort message.
static void iecPrintLevels(IECHost &host)
{
    uint8_t l = host.lastLevels();
    Serial.printf("  lines: ATN%s CLK%s DATA%s\r\n",
                  (l & 1) ? "[0]" : "[1]", (l & 2) ? "[0]" : "[1]", (l & 4) ? "[0]" : "[1]");
    if (l & 4)
        Serial.printf("  power-cycle the drive if DATA stays low\r\n");
}

// "iec dump <id> [p<n>] <file>": every block of the disk (or of partition n)
// into an image whose format follows the drive (or the partition), unless the
// file extension names another one the drive can produce.
int iecDiskDump(int argc, char **argv)
{
    uint8_t devnr = 0, part = 0;
    int a = 2;
    if (argc < 4 || !iecParseId(argv[a++], &devnr))
    {
        Serial.printf("Usage: iec dump <id> [p<n>] <file>\r\n");
        return EXIT_FAILURE;
    }
    if (iecParsePartition(argv[a], &part)) a++;
    if (a >= argc)
    {
        Serial.printf("Usage: iec dump <id> [p<n>] <file>\r\n");
        return EXIT_FAILURE;
    }
    const char *filename = argv[a];
    IECImageFormat requested = iecFormatFromName(filename);

    IECHost host(IEC);
    host.setTimeout(10000);

    IECDriveType drive = host.detectDrive(devnr);

    IECImageFormat fmt;
    uint16_t nativeTracks = 0;
    const char *why = nullptr;
    if (part != 0)
    {
        uint8_t type = 0;
        uint32_t sizeLba = 0;
        bool got = host.openCommandChannel(devnr) &&
                   iecGetPartition(host, devnr, part, &type, &sizeLba);
        host.resetStatusChannel(devnr);
        if (!got)
        {
            Serial.printf("FAIL: #%u has no partition %u (G-P: %s)\r\n",
                          (unsigned) devnr, (unsigned) part, host.lastError());
            return EXIT_FAILURE;
        }
        fmt = iecFormatFromPartitionType(type);
        if (fmt == IEC_IMG_UNKNOWN)
        {
            Serial.printf("FAIL: partition %u has type %u, which has no image format\r\n",
                          (unsigned) part, (unsigned) type);
            return EXIT_FAILURE;
        }
        if (fmt == IEC_IMG_DNP) nativeTracks = (uint16_t)(sizeLba / 128);
        if (requested != IEC_IMG_UNKNOWN && requested != fmt)
        {
            Serial.printf("FAIL: partition %u is %s, the file asks for %s\r\n",
                          (unsigned) part, iecFormatLabel(fmt), iecFormatLabel(requested));
            return EXIT_FAILURE;
        }
    }
    else
    {
        if (requested == IEC_IMG_DHD)
        {
            Serial.printf("FAIL: whole-drive .dhd dump is not possible over the bus; dump partitions with p<n>\r\n");
            return EXIT_FAILURE;
        }
        fmt = iecChooseDumpFormat(drive, requested, &why);
        if (fmt == IEC_IMG_UNKNOWN)
        {
            Serial.printf("FAIL: #%u (%s): %s\r\n", (unsigned) devnr, iecDriveName(drive),
                          why ? why : "no image format");
            return EXIT_FAILURE;
        }
        if (drive == IEC_DRV_UNKNOWN)
            Serial.printf("  warning: unknown drive; dumping as %s because the file asks for it\r\n",
                          iecFormatLabel(fmt));
    }

    IECGeometry g = iecGeometry(fmt, nativeTracks);
    if (g.blocks == 0)
    {
        Serial.printf("FAIL: %s has no fixed size\r\n", iecFormatLabel(fmt));
        return EXIT_FAILURE;
    }

    std::string url = iecLocalPath(filename);
    if (requested == IEC_IMG_UNKNOWN) url += iecFormatExt(fmt);

    Serial.printf("#%u %s%s -> %s (%lu blocks) to \"%s\"\r\n", (unsigned) devnr, iecDriveName(drive),
                  part ? " partition" : "", iecFormatLabel(fmt), (unsigned long) g.blocks, url.c_str());

    uint8_t *errorBytes = (uint8_t *) malloc(g.blocks);
    if (errorBytes == nullptr)
    {
        Serial.printf("FAIL: no memory for %lu error bytes\r\n", (unsigned long) g.blocks);
        return EXIT_FAILURE;
    }
    IECDumpTally tally = { g.blocks, 0, errorBytes };
    tally.reset();

    std::unique_ptr<MFile> dst(MFSOwner::File(url, true));
    auto out = dst ? dst->getSourceStream(std::ios_base::out) : nullptr;
    if (!out || !out->isOpen())
    {
        Serial.printf("FAIL: cannot create '%s'\r\n", url.c_str());
        free(errorBytes);
        return EXIT_FAILURE;
    }

    IECStandardMover mover(host);
    int64_t t0 = esp_timer_get_time();
    bool ok = mover.begin(devnr, fmt, part);
    char reason[128] = { 0 };
    if (!ok) snprintf(reason, sizeof(reason), "%s", mover.lastError());

    uint8_t block[256];
    uint32_t idx = 0;
    uint8_t fatal = 0;
    for (uint16_t t = 1; ok && t <= g.tracks; t++)
    {
        uint16_t spt = iecSectorsPerTrack(fmt, t);
        for (uint16_t s = 0; ok && s < spt; s++, idx++)
        {
            uint8_t code = 0;
            IECBlockResult r = mover.readBlock(t, (uint8_t) s, block, &code);
            if (r == IEC_BLK_DRIVE_ERROR)
            {
                memset(block, 0, sizeof(block));
                tally.record(idx, code);
                Serial.printf("\r\n  %u/%u: drive error %u\r\n", (unsigned) t, (unsigned) s, (unsigned) code);
            }
            fatal = (r == IEC_BLK_FATAL) ? (uint8_t)(fatal + 1) : 0;
            if (iecDumpShouldAbort(fatal))
            {
                snprintf(reason, sizeof(reason), "%s", mover.lastError());
                ok = false;
                break;
            }

            if (out->write(block, sizeof(block)) != sizeof(block))
            {
                snprintf(reason, sizeof(reason), "file write failed at block %lu", (unsigned long) idx);
                ok = false;
                break;
            }
            if (((idx + 1) % 32) == 0)
                Serial.printf("\r  %lu/%lu blocks", (unsigned long)(idx + 1), (unsigned long) g.blocks);

            if (ESP32Console::cancel_requested())
            {
                snprintf(reason, sizeof(reason), "cancelled after %lu blocks", (unsigned long)(idx + 1));
                ok = false;
                break;
            }
        }
    }

    // D64/D71/D81 carry the error-info variant; a DNP has none.
    if (ok && tally.any() && fmt != IEC_IMG_DNP &&
        out->write(errorBytes, g.blocks) != g.blocks)
    {
        snprintf(reason, sizeof(reason), "file write of the error bytes failed");
        ok = false;
    }

    mover.end();
    out->close();
    Serial.printf("\r\n");

    if (!ok)
    {
        dst->remove();
        Serial.printf("FAIL: %s after %lu of %lu blocks; \"%s\" removed\r\n", reason,
                      (unsigned long) idx, (unsigned long) g.blocks, url.c_str());
        iecPrintLevels(host);
        free(errorBytes);
        return EXIT_FAILURE;
    }

    Serial.printf("PASS: %lu blocks (%lu bytes) in %lu s, protocol %s\r\n",
                  (unsigned long) g.blocks,
                  (unsigned long) iecImageSize(g, tally.any() && fmt != IEC_IMG_DNP),
                  (unsigned long)((esp_timer_get_time() - t0) / 1000000),
                  host.lastReadUsedJiffy() ? "JiffyDOS" : "standard");
    if (tally.any())
    {
        Serial.printf("  %lu error blocks:", (unsigned long) tally.errors);
        uint32_t i = 0;
        for (uint16_t t = 1; t <= g.tracks; t++)
            for (uint16_t s = 0; s < iecSectorsPerTrack(fmt, t); s++, i++)
                if (errorBytes[i] != 0x01)
                    Serial.printf(" %u/%u:%u", (unsigned) t, (unsigned) s, (unsigned)(errorBytes[i] + 18));
        Serial.printf("\r\n");
    }
    free(errorBytes);
    return EXIT_SUCCESS;
}

int iecDiskWrite(int argc, char **argv)
{
    Serial.printf("iec write: not implemented yet\r\n");
    return EXIT_FAILURE;
}

int iecDiskCopy(int argc, char **argv)
{
    Serial.printf("iec copy: not implemented yet\r\n");
    return EXIT_FAILURE;
}

#endif // BUILD_IEC
