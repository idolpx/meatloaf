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

#include "IECFastCommands.h"

#ifdef BUILD_IEC

#include "IECDiskCommands.h"
#include "../../bus/iec/IECBlockMover.h"
#include "../../bus/iec/IECHost.h"
#include "../../bus/iec/iec.h"
#include "../../bus/iec/iec_burst.h"
#include "../console_cancel.h"
#include "../Console.h"

#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <cstdlib>
#include <cstring>
#include <memory>

// The block that "write" uses. Its numbers have one digit, so a U2 that the
// bus cut short cannot name another block (see iecU2StrayTargets()).
#define FAST_TRACK  1
#define FAST_SECTOR 0

struct HeapFree { void operator()(uint8_t *p) const { heap_caps_free(p); } };
using Buffer = std::unique_ptr<uint8_t, HeapFree>;

static void printSpeed(const char *what, uint32_t bytes, uint32_t us)
{
    Serial.printf("  %s: %lu bytes in %lu ms, %lu bytes/s\r\n", what, (unsigned long) bytes,
                  (unsigned long)(us / 1000),
                  (unsigned long)(us ? (uint64_t) bytes * 1000000 / us : 0));
}

static void printFailure(IECHost &host, const char *what, const IECFastReport &report)
{
    Serial.printf("FAIL: %s: %s\r\n", what, host.lastError());
    Serial.printf("  %lu bytes came or went, first after %lu us, %lu us in all, last burst status $%02X\r\n",
                  (unsigned long) report.bytes, (unsigned long) report.firstUs,
                  (unsigned long) report.us, (unsigned) report.status);
    iecPrintLevels(host);
}

// Compares with the standard read and says where they differ
static bool same(const char *what, const uint8_t *data, uint32_t length,
                 const uint8_t *expected, uint32_t expectedLength)
{
    if (length != expectedLength)
    {
        Serial.printf("FAIL: %s: %lu bytes, the standard read has %lu\r\n", what,
                      (unsigned long) length, (unsigned long) expectedLength);
        return false;
    }
    for (uint32_t i = 0; i < length; i++)
    {
        if (data[i] == expected[i]) continue;
        Serial.printf("FAIL: %s: byte %lu is $%02X, not $%02X\r\n", what,
                      (unsigned long) i, (unsigned) data[i], (unsigned) expected[i]);
        return false;
    }
    Serial.printf("  %s: same as expected\r\n", what);
    return true;
}

// A TALK while the drive is still looking for the file is never answered; it
// needs about a second (see iecReadStream()).
static bool openFile(IECHost &host, uint8_t devnr, const char *name)
{
    if (!host.openForRead(devnr, IEC_CHANNEL_LOAD, name)) return false;
    vTaskDelay(pdMS_TO_TICKS(1000));
    return true;
}

static int fastFile(IECHost &host, uint8_t devnr, const char *name, bool fast)
{
    uint32_t length = 0;
    bool open = openFile(host, devnr, name);
    int64_t start = esp_timer_get_time();
    Buffer standard(open ? host.readFileToPsram(devnr, IEC_CHANNEL_LOAD, length, false) : nullptr);
    uint32_t us = (uint32_t)(esp_timer_get_time() - start);
    if (!standard) Serial.printf("FAIL: standard read: %s\r\n", host.lastError());
    host.closeChannel(devnr, IEC_CHANNEL_LOAD);
    if (!standard)
    {
        char status[64];
        if (host.readStatus(devnr, status, sizeof(status))) Serial.printf("  status: %s\r\n", status);
        return EXIT_FAILURE;
    }
    printSpeed("standard read", length, us);
    if (!fast) return EXIT_FAILURE;

    bool ok = false;
    uint32_t got = 0;
    IECFastReport report;
    open = openFile(host, devnr, name);
    start = esp_timer_get_time();
    Buffer data(open ? host.readFileFast(devnr, IEC_CHANNEL_LOAD, got, report) : nullptr);
    us = (uint32_t)(esp_timer_get_time() - start);
    if (!data) printFailure(host, "fast read", report);
    host.closeChannel(devnr, IEC_CHANNEL_LOAD);
    if (data)
    {
        printSpeed("fast read", got, us);
        Serial.printf("  %lu of %lu bytes came over SRQ\r\n", (unsigned long) report.fastBytes, (unsigned long) got);
        ok = same("fast read", data.get(), got, standard.get(), length);
        if (report.fastBytes != got)
        {
            Serial.printf("FAIL: the drive did not send every byte fast\r\n");
            ok = false;
        }
    }

    start = esp_timer_get_time();
    data.reset(host.burstLoad(devnr, name, got, report));
    us = (uint32_t)(esp_timer_get_time() - start);
    if (!data)
    {
        printFailure(host, "burst load", report);
        return EXIT_FAILURE;
    }
    printSpeed("burst load", got, us);
    ok = same("burst load", data.get(), got, standard.get(), length) && ok;
    Serial.printf("%s\r\n", ok ? "PASS" : "FAIL");
    return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}

static bool readBlock(IECStandardMover &mover, uint8_t sector, uint8_t *data)
{
    uint8_t code = 0;
    if (mover.readBlock(FAST_TRACK, sector, data, &code) == IEC_BLK_OK) return true;
    Serial.printf("FAIL: U1 of %u/%u: %s (status %02u)\r\n", FAST_TRACK, (unsigned) sector,
                  mover.lastError(), (unsigned) code);
    return false;
}

static bool fastTrack(IECHost &host, IECStandardMover &mover, uint8_t devnr, bool is1581)
{
    const uint8_t sectors = is1581 ? 40 : 21, step = is1581 ? 1 : 5;
    const uint32_t size = sectors * 256u;
    Buffer expected(iecAllocReadBuffer(size)), data(iecAllocReadBuffer(size));
    if (!expected || !data)
    {
        Serial.printf("FAIL: no memory for a track\r\n");
        return false;
    }

    int64_t start = esp_timer_get_time();
    for (uint8_t s = 0; s < sectors; s++)
        if (ESP32Console::cancel_requested() || !readBlock(mover, s, expected.get() + s * 256)) return false;
    printSpeed("U1", size, (uint32_t)(esp_timer_get_time() - start));

    uint8_t cmd[8];
    IECFastReport report;
    start = esp_timer_get_time();
    for (uint8_t s = 0; s < sectors; s++)
    {
        if (ESP32Console::cancel_requested()) return false;
        size_t len = iecBurstRead(cmd, is1581, FAST_TRACK, s, 1);
        if (host.burstRead(devnr, cmd, len, data.get() + s * 256, 1, report)) continue;
        Serial.printf("  at sector %u\r\n", (unsigned) s);
        printFailure(host, "burst read", report);
        return false;
    }
    printSpeed("burst read, one sector per command", size, (uint32_t)(esp_timer_get_time() - start));
    if (!same("burst read, one sector per command", data.get(), size, expected.get(), size)) return false;

    // The whole track with one command. A 1571 leaves out sectors on the way;
    // it keeps this step until it is reset.
    if (!is1581 && !host.burstCommand(devnr, cmd, iecBurstInterleave(cmd, step)))
    {
        Serial.printf("FAIL: burst interleave command: %s\r\n", host.lastError());
        return false;
    }
    memset(data.get(), 0, size);
    start = esp_timer_get_time();
    size_t len = iecBurstRead(cmd, is1581, FAST_TRACK, 0, sectors);
    if (!host.burstRead(devnr, cmd, len, data.get(), sectors, report))
    {
        printFailure(host, "burst read of the track", report);
        return false;
    }
    printSpeed("burst read of the track", size, (uint32_t)(esp_timer_get_time() - start));
    for (uint8_t i = 0, s = 0; i < sectors; i++, s = iecBurstNextSector(s, step, sectors))
    {
        if (memcmp(data.get() + i * 256, expected.get() + s * 256, 256) == 0) continue;
        Serial.printf("FAIL: sector %u of the command is not sector %u of the track\r\n", (unsigned) i, (unsigned) s);
        return false;
    }
    Serial.printf("  burst read of the track: same as expected\r\n");
    return true;
}

static bool fastWrite(IECHost &host, IECStandardMover &mover, uint8_t devnr, bool is1581)
{
    uint8_t original[256], pattern[256], now[256];
    Serial.printf("  this writes %u/%u and then puts it back; use a scratch disk\r\n", FAST_TRACK, FAST_SECTOR);
    if (!readBlock(mover, FAST_SECTOR, original) || !iecCountdown()) return false;

    uint8_t cmd[8];
    const size_t len = iecBurstWrite(cmd, is1581, FAST_TRACK, FAST_SECTOR, 1);
    bool ok = true;

    // How a write has to stop when the command itself went wrong
    if (!host.burstWriteAbandon(devnr, cmd, len))
    {
        printFailure(host, "burst write command", IECFastReport());
        ok = false;
    }
    else
    {
        char status[64];
        if (host.readStatus(devnr, status, sizeof(status)))
            Serial.printf("  status after a write command without data: %s\r\n", status);
        ok = readBlock(mover, FAST_SECTOR, now) &&
             same("the block after a write command without data", now, 256, original, 256);
    }

    if (ok)
    {
        for (uint16_t i = 0; i < 256; i++) pattern[i] = (uint8_t)(original[i] ^ (i + 0x5A));
        IECFastReport report;
        int64_t start = esp_timer_get_time();
        ok = host.burstWrite(devnr, cmd, len, pattern, 1, report);
        if (ok)
        {
            printSpeed("burst write", 256, (uint32_t)(esp_timer_get_time() - start));
            ok = readBlock(mover, FAST_SECTOR, now) && same("burst write", now, 256, pattern, 256);
        }
        else
            printFailure(host, "burst write", report);
    }

    // Whatever happened, the block goes back with U2
    uint8_t code = 0;
    bool back = mover.writeBlock(FAST_TRACK, FAST_SECTOR, original, &code) == IEC_BLK_OK &&
                readBlock(mover, FAST_SECTOR, now) && memcmp(now, original, 256) == 0;
    if (back)
        Serial.printf("  %u/%u has its own data again\r\n", FAST_TRACK, FAST_SECTOR);
    else
        Serial.printf("FAIL: %u/%u could NOT be put back: %s (status %02u)\r\n",
                      FAST_TRACK, FAST_SECTOR, mover.lastError(), (unsigned) code);
    return ok && back;
}

static int iecFastBody(int argc, char **argv)
{
    ESP32Console::cancel_begin();
    uint8_t devnr = 0;
    if (argc < 3 || argc > 4 || !iecParseId(argv[2], &devnr))
    {
        Serial.printf("Usage: iec fast <id> [{file}|write]\r\n");
        return EXIT_FAILURE;
    }
    if (iecVirtualClash(devnr)) return EXIT_FAILURE;

    IECHost host(IEC);
    if (!host.hasSrq())
    {
        Serial.printf("FAIL: this board has no SRQ pin, and Fast Serial needs it\r\n");
        return EXIT_FAILURE;
    }
    host.setTimeout(600000);

    uint8_t clocks = 0;
    if (!host.fastProbe(devnr, clocks))
    {
        Serial.printf("FAIL: #%u: %s\r\n", (unsigned) devnr, host.lastError());
        iecPrintLevels(host);
        return EXIT_FAILURE;
    }
    const IECDriveType drive = host.detectDrive(devnr);
    const bool fast = clocks >= 8;
    Serial.printf("#%u %s: %s (%u clocks on SRQ)\r\n", (unsigned) devnr, iecDriveName(drive),
                  fast ? "answers to Fast Serial" : "does not answer to Fast Serial", (unsigned) clocks);

    const bool write = argc == 4 && strcmp(argv[3], "write") == 0;
    if (argc == 4 && !write) return fastFile(host, devnr, argv[3], fast);
    if (!fast) return EXIT_FAILURE;

    if (drive != IEC_DRV_1571 && drive != IEC_DRV_1581)
    {
        Serial.printf("FAIL: the sector test is for a 1571 or 1581\r\n");
        return EXIT_FAILURE;
    }
    const bool is1581 = drive == IEC_DRV_1581;
    IECStandardMover mover(host);
    bool ok = mover.begin(devnr, is1581 ? IEC_IMG_D81 : IEC_IMG_D71, 0, drive);
    if (!ok) Serial.printf("FAIL: %s\r\n", mover.lastError());
    if (ok) ok = write ? fastWrite(host, mover, devnr, is1581) : fastTrack(host, mover, devnr, is1581);
    mover.end();
    Serial.printf("%s\r\n", ok ? "PASS" : "FAIL");
    return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}

int iecFast(int argc, char **argv) { return iecRunOnHostCore(iecFastBody, argc, argv); }

#endif
