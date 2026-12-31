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
#include "../../bus/iec/IECSrqTx.h"
#include "../../bus/iec/iec.h"
#include "../../bus/iec/iec_disk_image.h"
#include "../../meatloaf/meatloaf.h"
#include "../console_cancel.h"
#include "../Console.h"

#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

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
    // At the failure the host still holds ATN from the transaction that
    // failed; the cleanup releases it. Both are shown: the first says where
    // it stopped, the second whether a device is left holding a line.
    uint8_t f = host.lastLevels(), l = host.currentLevels();
    Serial.printf("  lines at the failure: ATN%s CLK%s DATA%s, now: ATN%s CLK%s DATA%s\r\n",
                  (f & 1) ? "[0]" : "[1]", (f & 2) ? "[0]" : "[1]", (f & 4) ? "[0]" : "[1]",
                  (l & 1) ? "[0]" : "[1]", (l & 2) ? "[0]" : "[1]", (l & 4) ? "[0]" : "[1]");
    if (l & 4)
        Serial.printf("  power-cycle the drive if DATA stays low\r\n");
}

// Report how far a dump, write or copy has got over SRQ (IECSrqTx.h), each
// time the percentage changes, so a program on the computer can show it:
// IEC_SRQ_PROGRESS then the percentage, 0-100. The marker byte is what tells
// a receiver the next byte is not text. A drop below the last value is a new
// operation.
static bool s_srqProgress = true;
void iecSetSrqProgress(bool on) { s_srqProgress = on; }
bool iecSrqProgressOn() { return s_srqProgress; }

static void iecSrqProgress(uint32_t done, uint32_t total)
{
    if (!s_srqProgress) return;
    static int last = -1;
    int pct = total ? (int)((done * 100) / total) : 100;
    if (pct == last) return;
    last = pct;
    if (IEC.sendSRQByte(IEC_SRQ_PROGRESS))
        IEC.sendSRQByte((uint8_t) pct);
}

// A Meatloaf virtual drive answering the same ID contends for every
// transaction and can answer a status for the real drive: a U2 the drive never
// took could then read as 00. Refuse rather than guess (docs/iec-host.md §9).
static bool iecVirtualClash(uint8_t devnr)
{
    IECDevice *virt = IEC.findDevice(devnr);
    if (virt == nullptr || !virt->isActive()) return false;
    Serial.printf("FAIL: #%u is also a Meatloaf virtual device; `iec sleep %u` (or `iec scan`) first\r\n",
                  (unsigned) devnr, (unsigned) devnr);
    return true;
}

// Whether a 1571 can reach the back side of the disk in it. The drive decides
// that from the disk itself, not from the BAM's double-sided flag: a disk
// formatted single-sided answered 66,ILLEGAL TRACK OR SECTOR for 36/0 with
// $80 in BAM byte 3 (2026-12-15). mover must have begun in D71 mode.
static bool iecBackSideReachable(IECBlockMover &mover)
{
    uint8_t block[256];
    uint8_t code = 0;
    IECBlockResult r = mover.readBlock(36, 0, block, &code);
    return !(r == IEC_BLK_FATAL && code == 66);
}

// The same question for a drive the caller has not begun a mover on. UNKNOWN
// when the check itself failed (why says how): a failed check must not read
// as "single-sided", or the warning below is skipped without a word.
enum IecSides : uint8_t { IEC_SIDES_SINGLE, IEC_SIDES_DOUBLE, IEC_SIDES_UNKNOWN };

static IecSides iecDiskSidesOnce(IECHost &host, uint8_t devnr, char *why, size_t whySize)
{
    why[0] = '\0';
    IECStandardMover mover(host);
    IecSides r = IEC_SIDES_UNKNOWN;
    if (!mover.begin(devnr, IEC_IMG_D71, 0, IEC_DRV_1571))
        snprintf(why, whySize, "%s", mover.lastError());
    else
    {
        uint8_t block[256];
        uint8_t code = 0;
        IECBlockResult br = mover.readBlock(36, 0, block, &code);
        if (br == IEC_BLK_FATAL && code == 66) r = IEC_SIDES_SINGLE;
        else if (br == IEC_BLK_OK) r = IEC_SIDES_DOUBLE;
        else if (br == IEC_BLK_DRIVE_ERROR) snprintf(why, whySize, "disk error %u at 36/0", (unsigned) code);
        else snprintf(why, whySize, "%s", mover.lastError());
    }
    mover.end();
    return r;
}

// A drive still starting up (just reset) does not take the check's first
// command: try once more after it has had time.
static IecSides iecDiskSides(IECHost &host, uint8_t devnr, IECDriveType drive, char *why, size_t whySize)
{
    // only a 1571 has sides to ask about (and takes the U0>M1 the check needs)
    if (drive != IEC_DRV_1571)
    {
        snprintf(why, whySize, "not a 1571");
        return IEC_SIDES_UNKNOWN;
    }
    IecSides r = iecDiskSidesOnce(host, devnr, why, whySize);
    if (r != IEC_SIDES_UNKNOWN) return r;
    vTaskDelay(pdMS_TO_TICKS(2000));
    return iecDiskSidesOnce(host, devnr, why, whySize);
}

// A D64 written to a double-sided disk in a 1571 carries a 1541 BAM, which
// marks the disk single-sided: after the next initialize the drive no longer
// reaches the back side, and nothing in the BAM or directory points there.
// Said before the countdown so it can be cancelled.
static void iecWarnBackSideLost(IECHost &host, uint8_t devnr, IECDriveType drive,
                                uint8_t part, IECImageFormat fmt)
{
    if (drive != IEC_DRV_1571 || part != 0 || fmt != IEC_IMG_D64) return;
    char why[96];
    IecSides sides = iecDiskSides(host, devnr, drive, why, sizeof(why));
    if (sides == IEC_SIDES_DOUBLE)
        Serial.printf("  #%u disk is formatted double-sided: a D64 makes it single-sided,\r\n"
                      "  and what is on its back side is lost\r\n", (unsigned) devnr);
    else if (sides == IEC_SIDES_UNKNOWN)
        Serial.printf("  #%u: could not check whether the disk is double-sided (%s);\r\n"
                      "  if it is, a D64 makes it single-sided and its back side is lost\r\n",
                      (unsigned) devnr, why);
}

// "iec dump <id> [p<n>] <file>": every block of the disk (or of partition n)
// into an image whose format follows the drive (or the partition), unless the
// file extension names another one the drive can produce.
static int iecDiskDumpBody(int argc, char **argv)
{
    // The ESC flag is sticky until reset: a key from an earlier command would
    // cancel this one at once.
    ESP32Console::cancel_begin();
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

    if (iecVirtualClash(devnr)) return EXIT_FAILURE;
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
        fmt = iecChooseDumpFormat(drive, requested, &why);
        // a CMD HD picks DHD by itself when the file names no format
        if (requested == IEC_IMG_DHD || fmt == IEC_IMG_DHD)
        {
            Serial.printf("FAIL: whole-drive .dhd dump is not possible over the bus; dump partitions with p<n>\r\n");
            return EXIT_FAILURE;
        }
        if (fmt == IEC_IMG_UNKNOWN)
        {
            Serial.printf("FAIL: #%u (%s): %s\r\n", (unsigned) devnr, iecDriveName(drive),
                          why ? why : "no image format");
            return EXIT_FAILURE;
        }
        if (drive == IEC_DRV_UNKNOWN)
            Serial.printf("  warning: unknown drive; dumping as %s because the file asks for it\r\n",
                          iecFormatLabel(fmt));
        char whySides[96];
        if (fmt == IEC_IMG_D71 && iecDiskSides(host, devnr, drive, whySides, sizeof(whySides)) == IEC_SIDES_SINGLE)
        {
            if (requested == IEC_IMG_D71)
            {
                Serial.printf("FAIL: #%u disk is formatted single-sided; dump it as .d64\r\n",
                              (unsigned) devnr);
                return EXIT_FAILURE;
            }
            Serial.printf("  #%u disk is formatted single-sided: dumping the current side as D64\r\n",
                          (unsigned) devnr);
            fmt = IEC_IMG_D64;
        }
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

    // The image is written to "<name>.part" and renamed when it is complete,
    // so a failed or cancelled dump leaves a file of that name untouched.
    std::string partUrl = url + ".part";
    std::unique_ptr<MFile> dst(MFSOwner::File(partUrl, true));
    auto out = dst ? dst->getSourceStream(std::ios_base::out) : nullptr;
    if (!out || !out->isOpen())
    {
        Serial.printf("FAIL: cannot create '%s'\r\n", partUrl.c_str());
        free(errorBytes);
        return EXIT_FAILURE;
    }

    IECStandardMover mover(host);
    mover.setCancelCheck(ESP32Console::cancel_requested);
    int64_t t0 = esp_timer_get_time();
    bool ok = mover.begin(devnr, fmt, part, drive);
    char reason[128] = { 0 };
    if (!ok) snprintf(reason, sizeof(reason), "%s", mover.lastError());

    uint8_t block[256];
    uint32_t idx = 0;
    uint8_t fatal = 0;
    for (uint16_t t = 1; ok && t <= g.tracks; t++)
    {
        Serial.printf("%3u: ", (unsigned) t);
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
            iecSrqProgress(idx + 1, g.blocks);
            // if (((idx + 1) % 32) == 0)
            //     Serial.printf("\r  %lu/%lu blocks", (unsigned long)(idx + 1), (unsigned long) g.blocks);
            Serial.printf("*"); // indicate progress with a star for each block
            if (ESP32Console::cancel_requested())
            {
                snprintf(reason, sizeof(reason), "cancelled");
                ok = false;
                idx++;              // this block is done; the count says so
                break;
            }
        }
        Serial.printf(" (%03u)\r\n", spt);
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
    //Serial.printf("\r\n");

    if (!ok)
    {
        dst->remove();
        Serial.printf("FAIL: %s after %lu of %lu blocks; nothing written to \"%s\"\r\n", reason,
                      (unsigned long) idx, (unsigned long) g.blocks, url.c_str());
        iecPrintLevels(host);
        free(errorBytes);
        return EXIT_FAILURE;
    }

    // FAT will not rename onto an existing name: the old file goes first.
    std::unique_ptr<MFile> old(MFSOwner::File(url, true));
    if (old && old->exists()) old->remove();
    std::string finalName = url.substr(url.rfind('/') + 1);
    if (!dst->rename(finalName))
    {
        Serial.printf("FAIL: the image is complete in \"%s\" but could not be renamed to \"%s\"\r\n",
                      partUrl.c_str(), finalName.c_str());
        free(errorBytes);
        return EXIT_FAILURE;
    }

    Serial.printf("PASS: %lu blocks (%lu bytes) in %lu s, protocol %s\r\n",
                  (unsigned long) g.blocks,
                  (unsigned long) iecImageSize(g, tally.any() && fmt != IEC_IMG_DNP),
                  (unsigned long)((esp_timer_get_time() - t0) / 1000000),
                  mover.dataUsedJiffy() ? "JiffyDOS" : "standard");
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

// The partition's image format (and native track count) with G-P, or the
// drive's own when part is 0 (partFmt UNKNOWN then). Prints its own error.
static bool iecTarget(IECHost &host, uint8_t devnr, uint8_t part, IECDriveType *drive,
                      IECImageFormat *partFmt, uint16_t *nativeTracks)
{
    if (iecVirtualClash(devnr)) return false;
    *drive = host.detectDrive(devnr);
    *partFmt = IEC_IMG_UNKNOWN;
    *nativeTracks = 0;
    if (part == 0) return true;

    uint8_t type = 0;
    uint32_t sizeLba = 0;
    bool got = host.openCommandChannel(devnr) &&
               iecGetPartition(host, devnr, part, &type, &sizeLba);
    host.resetStatusChannel(devnr);
    if (!got)
    {
        Serial.printf("FAIL: #%u has no partition %u (G-P: %s)\r\n",
                      (unsigned) devnr, (unsigned) part, host.lastError());
        return false;
    }
    *partFmt = iecFormatFromPartitionType(type);
    if (*partFmt == IEC_IMG_UNKNOWN)
    {
        Serial.printf("FAIL: partition %u has type %u, which has no image format\r\n",
                      (unsigned) part, (unsigned) type);
        return false;
    }
    if (*partFmt == IEC_IMG_DNP) *nativeTracks = (uint16_t)(sizeLba / 128);
    return true;
}

// The disk name and id from the header block, so the user sees what is about
// to be overwritten. D64/D71: 18/0 ($90 name, $A2 id); D81: 40/0 and a native
// partition 1/1 ($04 name, $16 id). A D71 transfer on a disk whose back side
// the drive cannot reach (iecBackSideReachable()) needs a double-sided format
// first: with needFormat that is reported there, without it the transfer is
// refused (false).
static bool iecPrintHeader(IECBlockMover &mover, uint8_t devnr, IECImageFormat fmt,
                           bool *needFormat = nullptr)
{
    if (needFormat) *needFormat = false;
    uint16_t t = 18;
    uint8_t s = 0, nameAt = 0x90, idAt = 0xA2;
    if (fmt == IEC_IMG_D81) { t = 40; nameAt = 0x04; idAt = 0x16; }
    if (fmt == IEC_IMG_DNP) { t = 1; s = 1; nameAt = 0x04; idAt = 0x16; }

    uint8_t block[256];
    uint8_t code = 0;
    if (mover.readBlock(t, s, block, &code) != IEC_BLK_OK)
    {
        Serial.printf("  #%u header: unreadable (%s)\r\n", (unsigned) devnr,
                      code ? "disk error" : mover.lastError());
        // An unformatted disk (2x at 18/0) takes a D71 only after a format,
        // which the D71 write does anyway when it is asked to.
        if (fmt == IEC_IMG_D71 && needFormat && code >= 20 && code <= 29)
        {
            Serial.printf("  #%u disk is unreadable (error %u): it is formatted double-sided first\r\n",
                          (unsigned) devnr, (unsigned) code);
            *needFormat = true;
        }
        return true;
    }
    char name[17] = { 0 };
    for (uint8_t i = 0; i < 16 && block[nameAt + i] != 0xA0; i++)
    {
        uint8_t c = block[nameAt + i];
        name[i] = (c >= 0x20 && c < 0x7F) ? (char) c : '?';
    }
    char id[3] = { (char) block[idAt], (char) block[idAt + 1], 0 };
    if (id[0] < 0x20 || id[0] > 0x7E) id[0] = '?';
    if (id[1] < 0x20 || id[1] > 0x7E) id[1] = '?';
    Serial.printf("  #%u header: \"%s\" %s\r\n", (unsigned) devnr, name, id);
    if (fmt == IEC_IMG_D71 && !iecBackSideReachable(mover))
    {
        if (needFormat)
        {
            Serial.printf("  #%u disk is formatted single-sided: it is formatted double-sided first\r\n"
                          "  and BOTH sides are overwritten\r\n", (unsigned) devnr);
            *needFormat = true;
            return true;
        }
        Serial.printf("FAIL: #%u disk is formatted single-sided; a D71 needs a disk formatted\r\n"
                      "      double-sided in a 1571 (or use a .d64)\r\n", (unsigned) devnr);
        return false;
    }
    return true;
}

// Format the target double-sided with the disk id of the D71 about to be
// written, so the sector headers match the BAM that is written next.
static bool iecFormatWithId(IECStandardMover &dst, uint8_t id0, uint8_t id1)
{
    char cmd[16];
    iecFormatCommand(cmd, sizeof(cmd), id0, id1);
    Serial.printf("  formatting double-sided (%s), about 1-2 minutes\r\n", cmd);
    if (!dst.formatDisk(cmd))
    {
        Serial.printf("FAIL: %s\r\n", dst.lastError());
        return false;
    }
    // A byte that went late could cut the id off the command ("N0:D71,A"):
    // the sector headers would then not match the BAM written next. Check it.
    const char *want = strrchr(cmd, ',') + 1;
    uint8_t bam[256];
    uint8_t code = 0;
    if (dst.readBlock(18, 0, bam, &code) != IEC_BLK_OK)
    {
        Serial.printf("FAIL: cannot read 18/0 after the format: %s\r\n", dst.lastError());
        return false;
    }
    if (bam[0xA2] != (uint8_t) want[0] || bam[0xA3] != (uint8_t) want[1])
    {
        Serial.printf("FAIL: the format gave the disk id %c%c, not %s\r\n", bam[0xA2], bam[0xA3], want);
        return false;
    }
    return true;
}

// ...the id taken from the image file (18/0, $A2)
static bool iecFormatForD71(IECStandardMover &dst, MStream &image)
{
    uint8_t id[2] = { 0, 0 };
    const uint32_t at = 357u * 256u + 0xA2;      // 18/0: 17 tracks x 21 sectors before it
    if (!image.seek(at) || image.read(id, 2) != 2 || !image.seek(0))
    {
        Serial.printf("FAIL: cannot read the disk id from the image\r\n");
        return false;
    }
    return iecFormatWithId(dst, id[0], id[1]);
}

// ...the id taken from the source disk (18/0, $A2)
static bool iecFormatForD71(IECStandardMover &dst, IECStandardMover &src)
{
    uint8_t bam[256];
    uint8_t code = 0;
    if (src.readBlock(18, 0, bam, &code) != IEC_BLK_OK) bam[0xA2] = bam[0xA3] = 0;
    return iecFormatWithId(dst, bam[0xA2], bam[0xA3]);
}

// 5 seconds to press ESC before anything is written. True to go ahead.
static bool iecCountdown()
{
    Serial.printf("  writing in 5 s, ESC to cancel:");
    for (uint8_t i = 50; i > 0; i--)
    {
        if ((i % 10) == 0) Serial.printf(" %u", (unsigned)(i / 10));
        vTaskDelay(pdMS_TO_TICKS(100));
        if (ESP32Console::cancel_requested())
        {
            Serial.printf("\r\n  cancelled, nothing written\r\n");
            return false;
        }
    }
    Serial.printf("\r\n");
    return true;
}

// "iec write <id> [p<n>] <file>": every block of an image to the disk (or to
// partition n). The error-info bytes of an image are ignored.
static int iecDiskWriteBody(int argc, char **argv)
{
    // The ESC flag is sticky until reset: a key from an earlier command would
    // cancel this one at once.
    ESP32Console::cancel_begin();
    uint8_t devnr = 0, part = 0;
    int a = 2;
    if (argc < 4 || !iecParseId(argv[a++], &devnr))
    {
        Serial.printf("Usage: iec write <id> [p<n>] <file>\r\n");
        return EXIT_FAILURE;
    }
    if (iecParsePartition(argv[a], &part)) a++;
    if (a >= argc)
    {
        Serial.printf("Usage: iec write <id> [p<n>] <file>\r\n");
        return EXIT_FAILURE;
    }
    const char *filename = argv[a];

    IECImageFormat fmt = iecFormatFromName(filename);
    if (fmt == IEC_IMG_UNKNOWN || fmt == IEC_IMG_DHD)
    {
        Serial.printf("FAIL: '%s' is not a .d64, .d71, .d81 or .dnp image\r\n", filename);
        return EXIT_FAILURE;
    }

    std::string url = iecLocalPath(filename);
    std::unique_ptr<MFile> src(MFSOwner::File(url, true));
    auto in = src ? src->getSourceStream(std::ios_base::in) : nullptr;
    if (!in || !in->isOpen())
    {
        Serial.printf("FAIL: cannot open '%s'\r\n", url.c_str());
        return EXIT_FAILURE;
    }
    uint32_t size = in->size();

    uint16_t imageTracks = (fmt == IEC_IMG_DNP) ? (uint16_t)(size / 65536) : 0;
    IECGeometry g = iecGeometry(fmt, imageTracks);
    bool sizeOk = g.blocks != 0 &&
                  (size == iecImageSize(g, false) ||
                   (fmt != IEC_IMG_DNP && size == iecImageSize(g, true)));
    if (!sizeOk)
    {
        if (fmt == IEC_IMG_DNP)
            Serial.printf("FAIL: '%s' is %lu bytes; a .dnp is a whole number of 65536-byte tracks\r\n",
                          filename, (unsigned long) size);
        else
            Serial.printf("FAIL: '%s' is %lu bytes; a %s is %lu or %lu (with error bytes)\r\n",
                          filename, (unsigned long) size, iecFormatLabel(fmt),
                          (unsigned long) iecImageSize(g, false), (unsigned long) iecImageSize(g, true));
        return EXIT_FAILURE;
    }

    IECHost host(IEC);
    host.setTimeout(20000);

    IECDriveType drive;
    IECImageFormat partFmt;
    uint16_t partTracks;
    if (!iecTarget(host, devnr, part, &drive, &partFmt, &partTracks)) return EXIT_FAILURE;

    const char *why = nullptr;
    if (!iecCanWrite(drive, partFmt, fmt, &why))
    {
        Serial.printf("FAIL: #%u (%s): %s\r\n", (unsigned) devnr, iecDriveName(drive), why);
        return EXIT_FAILURE;
    }
    if (fmt == IEC_IMG_DNP && partTracks != imageTracks)
    {
        Serial.printf("FAIL: the image has %u tracks, partition %u has %u\r\n",
                      (unsigned) imageTracks, (unsigned) part, (unsigned) partTracks);
        return EXIT_FAILURE;
    }

    Serial.printf("\"%s\" (%s, %lu blocks) -> #%u %s%s\r\n", url.c_str(), iecFormatLabel(fmt),
                  (unsigned long) g.blocks, (unsigned) devnr, iecDriveName(drive),
                  part ? " partition" : "");
    iecWarnBackSideLost(host, devnr, drive, part, fmt);

    IECStandardMover mover(host);
    mover.setCancelCheck(ESP32Console::cancel_requested);
    if (!mover.begin(devnr, fmt, part, drive))
    {
        Serial.printf("FAIL: %s\r\n", mover.lastError());
        return EXIT_FAILURE;
    }
    bool needFormat = false;
    if (!iecPrintHeader(mover, devnr, fmt, &needFormat) || !iecCountdown())
    {
        mover.end();
        return EXIT_FAILURE;
    }
    if (needFormat && !iecFormatForD71(mover, *in))
    {
        mover.end();
        return EXIT_FAILURE;
    }

    int64_t t0 = esp_timer_get_time();
    uint8_t block[256];
    uint32_t idx = 0;
    bool ok = true;
    char reason[128] = { 0 };
    for (uint16_t t = 1; ok && t <= g.tracks; t++)
    {
        Serial.printf("%3u: ", (unsigned) t);
        uint16_t spt = iecSectorsPerTrack(fmt, t);
        for (uint16_t s = 0; ok && s < spt; s++, idx++)
        {
            if (in->read(block, sizeof(block)) != sizeof(block))
            {
                snprintf(reason, sizeof(reason), "file read failed at block %lu", (unsigned long) idx);
                ok = false;
                break;
            }
            uint8_t code = 0;
            if (mover.writeBlock(t, (uint8_t) s, block, &code) != IEC_BLK_OK)
            {
                // a disk error (26 write protect, 25 verify) is fatal for a write
                snprintf(reason, sizeof(reason), "%s", mover.lastError());
                ok = false;
                break;
            }
            // A U2 cut short may have put this block on an earlier sector of
            // the track: write that one again from the image (a repair can
            // queue another one, so drain them all).
            uint16_t st; uint8_t ss;
            bool repaired = true;
            while (repaired && mover.takeStrayBlock(&st, &ss))
            {
                uint8_t fix[256];
                uint32_t here = in->position();
                repaired = in->seek(iecBlockIndex(fmt, st, ss) * 256UL) && in->read(fix, sizeof(fix)) == sizeof(fix)
                           && in->seek(here) && mover.writeBlock(st, ss, fix, &code) == IEC_BLK_OK;
                if (repaired)
                    Serial.printf("\r\n  %u/%u written again (a U2 cut short may have reached it)\r\n",
                                  (unsigned) st, (unsigned) ss);
                else
                    snprintf(reason, sizeof(reason), "rewriting %u/%u failed: %s", (unsigned) st, (unsigned) ss,
                             mover.lastError());
            }
            if (!repaired) { ok = false; break; }
            iecSrqProgress(idx + 1, g.blocks);
            // if (((idx + 1) % 32) == 0)
            //     Serial.printf("\r  %lu/%lu blocks", (unsigned long)(idx + 1), (unsigned long) g.blocks);
            Serial.printf("*"); // indicate progress with a star for each block
            if (ESP32Console::cancel_requested())
            {
                snprintf(reason, sizeof(reason), "cancelled");
                ok = false;
                idx++;              // this block is done; the count says so
                break;
            }
        }
        Serial.printf(" (%03u)\r\n", spt);
    }
    mover.reinitialize();   // the drive's view of the disk follows the new BAM
    mover.end();
    //Serial.printf("\r\n");

    if (!ok)
    {
        Serial.printf("FAIL: %s after %lu of %lu blocks\r\n", reason,
                      (unsigned long) idx, (unsigned long) g.blocks);
        iecPrintLevels(host);
        return EXIT_FAILURE;
    }
    Serial.printf("PASS: %lu blocks written in %lu s, protocol %s\r\n", (unsigned long) g.blocks,
                  (unsigned long)((esp_timer_get_time() - t0) / 1000000),
                  mover.dataUsedJiffy() ? "JiffyDOS" : "standard");
    return EXIT_SUCCESS;
}

// "iec copy <src> [p<n>] <dst> [p<n>]": every block from one drive to another.
// Both must have the same image format; a source disk error writes zeros.
static int iecDiskCopyBody(int argc, char **argv)
{
    // The ESC flag is sticky until reset: a key from an earlier command would
    // cancel this one at once.
    ESP32Console::cancel_begin();
    uint8_t srcId = 0, dstId = 0, srcPart = 0, dstPart = 0;
    int a = 2;
    bool parsed = argc >= 4 && iecParseId(argv[a++], &srcId);
    if (parsed && a < argc && iecParsePartition(argv[a], &srcPart)) a++;
    parsed = parsed && a < argc && iecParseId(argv[a++], &dstId);
    if (parsed && a < argc && iecParsePartition(argv[a], &dstPart)) a++;
    if (!parsed || a != argc || srcId == dstId)
    {
        Serial.printf("Usage: iec copy <src> [p<n>] <dst> [p<n>]  (two different drives)\r\n");
        return EXIT_FAILURE;
    }

    IECHost host(IEC);
    host.setTimeout(20000);

    IECDriveType srcDrive, dstDrive;
    IECImageFormat srcPartFmt, dstPartFmt;
    uint16_t srcTracks, dstTracks;
    if (!iecTarget(host, srcId, srcPart, &srcDrive, &srcPartFmt, &srcTracks) ||
        !iecTarget(host, dstId, dstPart, &dstDrive, &dstPartFmt, &dstTracks))
        return EXIT_FAILURE;

    const char *why = nullptr;
    IECImageFormat fmt = srcPartFmt;
    if (fmt == IEC_IMG_UNKNOWN)
    {
        // a 1571 copied to a 1541 is copied as a D64
        IECImageFormat want = (srcDrive == IEC_DRV_1571 && dstDrive == IEC_DRV_1541)
                              ? IEC_IMG_D64 : IEC_IMG_UNKNOWN;
        fmt = iecChooseDumpFormat(srcDrive, want, &why);
        char whySides[96];
        if (fmt == IEC_IMG_D71 && iecDiskSides(host, srcId, srcDrive, whySides, sizeof(whySides)) == IEC_SIDES_SINGLE)
        {
            Serial.printf("  #%u disk is formatted single-sided: copying the current side as D64\r\n",
                          (unsigned) srcId);
            fmt = IEC_IMG_D64;
        }
    }
    if (fmt == IEC_IMG_UNKNOWN || fmt == IEC_IMG_DHD)
    {
        Serial.printf("FAIL: #%u (%s): %s\r\n", (unsigned) srcId, iecDriveName(srcDrive),
                      why ? why : "a whole CMD HD cannot be copied; name partitions");
        return EXIT_FAILURE;
    }
    if (!iecCanWrite(dstDrive, dstPartFmt, fmt, &why))
    {
        Serial.printf("FAIL: #%u (%s) cannot take %s: %s\r\n", (unsigned) dstId,
                      iecDriveName(dstDrive), iecFormatLabel(fmt), why);
        return EXIT_FAILURE;
    }
    if (fmt == IEC_IMG_DNP && srcTracks != dstTracks)
    {
        Serial.printf("FAIL: the partitions have %u and %u tracks\r\n",
                      (unsigned) srcTracks, (unsigned) dstTracks);
        return EXIT_FAILURE;
    }

    IECGeometry g = iecGeometry(fmt, srcTracks);
    Serial.printf("#%u %s -> #%u %s as %s (%lu blocks)\r\n", (unsigned) srcId, iecDriveName(srcDrive),
                  (unsigned) dstId, iecDriveName(dstDrive), iecFormatLabel(fmt), (unsigned long) g.blocks);

    // Two movers on one host: the transactions alternate and each keeps its
    // own drive's channels open.
    iecWarnBackSideLost(host, dstId, dstDrive, dstPart, fmt);

    IECStandardMover src(host), dst(host);
    src.setCancelCheck(ESP32Console::cancel_requested);
    dst.setCancelCheck(ESP32Console::cancel_requested);
    if (!src.begin(srcId, fmt, srcPart, srcDrive) || !dst.begin(dstId, fmt, dstPart, dstDrive))
    {
        Serial.printf("FAIL: %s\r\n", src.lastError()[0] ? src.lastError() : dst.lastError());
        src.end();
        dst.end();
        return EXIT_FAILURE;
    }
    bool needFormat = false;
    bool srcOk = iecPrintHeader(src, srcId, fmt);
    bool dstOk = iecPrintHeader(dst, dstId, fmt, &needFormat);
    if (!srcOk || !dstOk || !iecCountdown() || (needFormat && !iecFormatForD71(dst, src)))
    {
        src.end();
        dst.end();
        return EXIT_FAILURE;
    }

    int64_t t0 = esp_timer_get_time();
    uint8_t block[256];
    uint32_t idx = 0, errors = 0;
    bool ok = true;
    char reason[128] = { 0 };
    for (uint16_t t = 1; ok && t <= g.tracks; t++)
    {
        Serial.printf("%3u: ", (unsigned) t);
        uint16_t spt = iecSectorsPerTrack(fmt, t);
        for (uint16_t s = 0; ok && s < spt; s++, idx++)
        {
            uint8_t code = 0;
            IECBlockResult r = src.readBlock(t, (uint8_t) s, block, &code);
            if (r == IEC_BLK_DRIVE_ERROR)
            {
                memset(block, 0, sizeof(block));
                errors++;
                Serial.printf("\r\n  %u/%u: source disk error %u, zeros written\r\n",
                              (unsigned) t, (unsigned) s, (unsigned) code);
            }
            else if (r == IEC_BLK_FATAL)
            {
                snprintf(reason, sizeof(reason), "#%u: %s", (unsigned) srcId, src.lastError());
                ok = false;
                break;
            }
            if (dst.writeBlock(t, (uint8_t) s, block, &code) != IEC_BLK_OK)
            {
                snprintf(reason, sizeof(reason), "#%u: %s", (unsigned) dstId, dst.lastError());
                ok = false;
                break;
            }
            // A U2 cut short may have put this block on an earlier sector of
            // the track: copy that one again (a repair can queue another one).
            uint16_t st; uint8_t ss;
            bool repaired = true;
            while (repaired && dst.takeStrayBlock(&st, &ss))
            {
                uint8_t fix[256];
                IECBlockResult fr = src.readBlock(st, ss, fix, &code);
                if (fr == IEC_BLK_DRIVE_ERROR) memset(fix, 0, sizeof(fix));
                repaired = fr != IEC_BLK_FATAL && dst.writeBlock(st, ss, fix, &code) == IEC_BLK_OK;
                if (repaired)
                    Serial.printf("\r\n  %u/%u copied again (a U2 cut short may have reached it)\r\n",
                                  (unsigned) st, (unsigned) ss);
                else
                    snprintf(reason, sizeof(reason), "copying %u/%u again failed: %s", (unsigned) st,
                             (unsigned) ss, fr == IEC_BLK_FATAL ? src.lastError() : dst.lastError());
            }
            if (!repaired) { ok = false; break; }
            iecSrqProgress(idx + 1, g.blocks);
            // if (((idx + 1) % 32) == 0)
            //     Serial.printf("\r  %lu/%lu blocks", (unsigned long)(idx + 1), (unsigned long) g.blocks);
            Serial.printf("*"); // indicate progress with a star for each block
            if (ESP32Console::cancel_requested())
            {
                snprintf(reason, sizeof(reason), "cancelled");
                ok = false;
                idx++;              // this block is done; the count says so
                break;
            }
        }
        Serial.printf(" (%03u)\r\n", spt);
    }
    dst.reinitialize();      // the drive's view of the disk follows the new BAM
    src.end();
    dst.end();
    //Serial.printf("\r\n");

    if (!ok)
    {
        Serial.printf("FAIL: %s after %lu of %lu blocks\r\n", reason,
                      (unsigned long) idx, (unsigned long) g.blocks);
        iecPrintLevels(host);
        return EXIT_FAILURE;
    }
    Serial.printf("PASS: %lu blocks copied in %lu s, %lu source disk errors\r\n", (unsigned long) g.blocks,
                  (unsigned long)((esp_timer_get_time() - t0) / 1000000), (unsigned long) errors);
    return EXIT_SUCCESS;
}

#endif // BUILD_IEC

// ---------------------------------------------------------------------------
// The transfer runs on core 1, beside the IEC bus task, instead of on the
// console's core 0 with Wi-Fi and lwIP. With interrupts off the host still
// stalled for 244 us there (a 1571 write, 2026-12-15) and the drive read the
// late byte as EOI. The task's priority is above the bus task's (17), which
// never blocks, so the transfer is not starved; the bus task runs whenever
// the transfer sleeps between commands. If the task cannot be created the
// command runs here, on core 0, as before.
// ---------------------------------------------------------------------------
// Measured 2026-12-16: dumps of a 1541, 1571 and 1581 used at most 3920 bytes.
// 8 KB is twice that, and leaves more room for the task to be created.
#define IEC_HOST_TASK_STACK 8192
#define IEC_HOST_TASK_PRIO  18
#define IEC_HOST_TASK_CORE  1

struct IecHostJob {
    int (*fn)(int, char**);
    int argc;
    char** argv;
    int rc;
    uint32_t stack;
    SemaphoreHandle_t done;
};

static void iecHostTask(void* arg)
{
    IecHostJob* job = (IecHostJob*) arg;
    job->rc = job->fn(job->argc, job->argv);
    Debug_printv("iec_host stack: %u of %u bytes never used", (unsigned) uxTaskGetStackHighWaterMark(NULL),
                 (unsigned) job->stack);
    xSemaphoreGive(job->done);
    vTaskDelete(NULL);
}

bool iecTryOnHostCore(int (*fn)(int, char**), int argc, char** argv, uint32_t stack, int &rc)
{
    IecHostJob job = { fn, argc, argv, EXIT_FAILURE, stack, xSemaphoreCreateBinary() };
    bool started = job.done && xTaskCreatePinnedToCore(iecHostTask, "iec_host", stack, &job,
                                                       IEC_HOST_TASK_PRIO, NULL, IEC_HOST_TASK_CORE) == pdPASS;
    if (started) xSemaphoreTake(job.done, portMAX_DELAY);
    if (job.done) vSemaphoreDelete(job.done);
    rc = job.rc;
    return started;
}

static int iecRunOnHostCore(int (*fn)(int, char**), int argc, char** argv)
{
    int rc;
    if (iecTryOnHostCore(fn, argc, argv, IEC_HOST_TASK_STACK, rc)) return rc;
    Serial.printf("  (no memory for the core-%u transfer task, running on core %u)\r\n",
                  (unsigned) IEC_HOST_TASK_CORE, (unsigned) xPortGetCoreID());
    return fn(argc, argv);
}

int iecDiskDump(int argc, char **argv)  { return iecRunOnHostCore(iecDiskDumpBody, argc, argv); }
int iecDiskWrite(int argc, char **argv) { return iecRunOnHostCore(iecDiskWriteBody, argc, argv); }
int iecDiskCopy(int argc, char **argv)  { return iecRunOnHostCore(iecDiskCopyBody, argc, argv); }
