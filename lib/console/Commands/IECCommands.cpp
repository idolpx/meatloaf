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

#include "IECCommands.h"

#include "../../bus/iec/IECHost.h"
#include "../../bus/iec/iec_protocol_files.h"
#include "../../bus/iec/iec.h"
#include "../Console.h"
#include "../Helpers/PWDHelpers.h"
#include "../../www/ws/activity.h"
#include "../../device/iec/meatloaf.h"
#include "../../config-ml/mlConfig.h"
#include "../console_cancel.h"
#include "IECDiskCommands.h"
#include "IECFastCommands.h"
#include "../dos_encode.h"
#include "../dos_transfer.h"
#include "string_utils.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef ESP_PLATFORM
#include <esp_heap_caps.h>
#include <esp_memory_utils.h>
#include <esp_rom_crc.h>
#endif

#ifdef BUILD_IEC
static const char *deviceTypeLabel(uint8_t devnr)
{
    if (devnr < BUS_DEVICEID_PRINTER) return "system";
    if (devnr < BUS_DEVICEID_DRIVE)    return "printer";
    if (devnr < BUS_DEVICEID_NETWORK) return "drive";
    if (devnr < BUS_DEVICEID_OTHER)   return "network";
    if (devnr < BUS_DEVICEID_SYSTEM)  return "other";
    return "meatloaf";
}

// What a probe found, in one word. A device at a printer address is never sent
// a command (it would print it), so that is all that can be said about it.
static const char *deviceKindLabel(uint8_t kind)
{
    switch (kind)
    {
    case IEC_KIND_DRIVE:   return "drive";
    case IEC_KIND_PRINTER: return "printer";
    default:               return "unknown";
    }
}

// Switch a virtual device off at an ID where a physical device answered, and
// record it in devices.iec.<id>.enabled. Written straight into mlConfig rather
// than through iecDrive::persistConfig() because a clash can be with a printer,
// a network device or the Meatloaf drive itself, and only iecDrive has one.
static void recordVirtualDisabled(uint8_t devnr)
{
    auto &iec = json_object_at(json_object_at(mlConfig.data(), "devices"), "iec");
    auto &entry = json_object_at(iec, std::to_string(devnr).c_str());
    entry["enabled"] = 0;
}

// Physical devices the last "iec scan" found are kept in devices.json, on
// that ID's entry: devices.iec.<id>.physical = true, .type = the device kind
// ("drive", "printer") and .model = the drive model ("1571", "SD2IEC"); .name
// is the user's and is left alone. So the
// list survives a reboot. The bus cannot be probed for a status listing (the
// computer may be using it), so "iec" reports what the scan saw.
static const psram_json *iecEntry(uint8_t devnr)
{
    const psram_json &root = mlConfig.data();
    if (!root.is_object() || !root.contains("devices")) return nullptr;
    const psram_json &devices = root.at("devices");
    if (!devices.is_object() || !devices.contains("iec")) return nullptr;
    const psram_json &iec = devices.at("iec");
    std::string id = std::to_string(devnr);
    if (!iec.is_object() || !iec.contains(id)) return nullptr;
    const psram_json &entry = iec.at(id);
    return entry.is_object() ? &entry : nullptr;
}

static bool isPhysical(uint8_t devnr)
{
    const psram_json *entry = iecEntry(devnr);
    return entry != nullptr && json_int(*entry, "physical", 0) != 0;
}

static void recordPhysical(uint8_t devnr, const char *kind, const char *model)
{
    auto &iec = json_object_at(json_object_at(mlConfig.data(), "devices"), "iec");
    auto &entry = json_object_at(iec, std::to_string(devnr).c_str());
    entry["physical"] = true;
    entry["type"] = kind;
    entry["model"] = model;    // "" when the model is not known (a printer)
}

// Nothing answered at this ID: keep the entry, mark it virtual (no model).
static void forgetPhysical(uint8_t devnr)
{
    if (!isPhysical(devnr)) return;
    auto &iec = json_object_at(json_object_at(mlConfig.data(), "devices"), "iec");
    auto &entry = json_object_at(iec, std::to_string(devnr).c_str());
    entry["physical"] = false;
    entry.erase("model");
}

static bool anyPhysical()
{
    for (uint8_t devnr = 0; devnr <= 30; devnr++)
        if (isPhysical(devnr)) return true;
    return false;
}

// One device ID: the physical device the last scan found there, else the
// virtual device (active or inactive). A physical device owns its ID, so the
// virtual one behind it is not listed. Returns false when there is neither.
static bool printDeviceLines(uint8_t devnr)
{
    if (isPhysical(devnr))
    {
        const psram_json *entry = iecEntry(devnr);
        Serial.printf(" #%-2u: %-8s  physical  %s\r\n", devnr,
                      json_str(*entry, "type", "unknown").c_str(),
                      json_str(*entry, "model").c_str());
        return true;
    }
    IECDevice *dev = IEC.findDevice(devnr, true);
    if (dev == nullptr)
        return false;
    Serial.printf(" #%-2u: %-8s  %s\r\n", devnr, deviceTypeLabel(devnr),
                  dev->isActive() ? "active" : "inactive");
    return true;
}

static void iecStatus()
{
    Serial.printf("IEC bus: %s\r\n", IEC.isEnabled() ? "enabled" : "disabled");

    bool any = false;
    for (uint8_t devnr = 0; devnr <= 30; devnr++)
        any |= printDeviceLines(devnr);

    if (!any)
        Serial.printf("No devices attached.\r\n");
    if (!anyPhysical())
        Serial.printf("(physical devices are listed after \"iec scan\")\r\n");
}

static iecDrive *findDrive(uint8_t devnr);

// "iec <id>": one device's line from iecStatus(), plus where a drive is and
// how many channels it has open. The DOS status is not shown: reading it
// would consume what the computer reads next on channel 15.
static int iecDeviceStatus(const char *arg)
{
    int value = atoi(arg);
    if (value < 0 || value > 30)
    {
        Serial.printf("Invalid device ID. Must be 0-30.\r\n");
        return EXIT_FAILURE;
    }
    uint8_t devnr = static_cast<uint8_t>(value);

    if (IEC.findDevice(devnr, true) == nullptr && !isPhysical(devnr))
    {
        Serial.printf("No device #%u attached%s.\r\n", devnr,
                      anyPhysical() ? "" : " (physical devices are known after \"iec scan\")");
        return EXIT_FAILURE;
    }

    if (!IEC.isEnabled())
        Serial.printf("IEC bus: disabled\r\n");
    printDeviceLines(devnr);

    iecDrive *drive = isPhysical(devnr) ? nullptr : findDrive(devnr);
    if (drive != nullptr)
    {
        Serial.printf("  directory: %s\r\n", drive->getCWD().c_str());
        Serial.printf("  open channels: %u\r\n", (unsigned) drive->getNumOpenChannels());
    }
    return EXIT_SUCCESS;
}

static int iecScan(int argc, char **argv)
{
    uint8_t first = BUS_DEVICEID_PRINTER;
    uint8_t last = BUS_DEVICEID_SYSTEM;

    if (argc >= 3)
    {
        int value = atoi(argv[2]);
        if (value < 0 || value > 30)
        {
            Serial.printf("Invalid start device ID. Must be 0-30.\r\n");
            return EXIT_FAILURE;
        }
        first = static_cast<uint8_t>(value);
    }

    if (argc >= 4)
    {
        int value = atoi(argv[3]);
        if (value < 0 || value > 30)
        {
            Serial.printf("Invalid end device ID. Must be 0-30.\r\n");
            return EXIT_FAILURE;
        }
        last = static_cast<uint8_t>(value);
    }

    if (first > last)
    {
        Serial.printf("Invalid range: start device ID must be <= end device ID.\r\n");
        return EXIT_FAILURE;
    }

    Serial.printf("Scanning IEC devices in range %u-%u ...\r\n", first, last);

    IECHost host(IEC);
    bool truncated = false;
    int found = host.scanBus(first, last, &truncated);

    if (found < 0)
    {
        Serial.printf("IEC bus not connected (RESET line is low) -- aborting scan.\r\n");
        return EXIT_FAILURE;
    }

    if (found == 0 && truncated)
    {
        Serial.printf("No scan: %s.\r\n", host.lastError());
        return EXIT_FAILURE;
    }

    // Forget what an earlier scan found in this range; record what this one finds.
    for (uint8_t devnr = first; devnr <= last && devnr <= 30; devnr++)
        forgetPhysical(devnr);

    if (found == 0)
    {
        Serial.printf("No physical IEC devices discovered.\r\n");
        Serial.printf("Last host error: %s. Lines then: ATN%s CLK%s DATA%s\r\n",
                      host.lastError(),
                      (host.lastLevels() & 1) ? "[0]" : "[1]",
                      (host.lastLevels() & 2) ? "[0]" : "[1]",
                      (host.lastLevels() & 4) ? "[0]" : "[1]");
        Serial.printf("ATN ack %lu us. DATA trace 0x%02X (bit 0 = 300 us after ATN, then every 150 us; 1 = DATA low).\r\n",
                      (unsigned long)host.lastAtnAckUs(), host.lastDataTrace());
        mlConfig.save();    // drops devices an earlier scan found here
        return EXIT_SUCCESS;
    }

    // scanBus() pre-populates an entry for every ID in the scanned range, whether
    // or not anything responded, so only entries with present==true are real.
    if (found > 0)
        Serial.printf("Discovered %d physical IEC device(s):\r\n", found);

    bool disabledAny = false;
    for (const auto &entry : host.getDevices())
    {
        if (!entry.second.present)
            continue;

        uint8_t devnr = entry.first;
        const auto &device = entry.second;
        Serial.printf(" #%-2d:  %-8s %s\r\n", devnr, deviceKindLabel(device.kind), device.status);
        // The device's own failure, recorded by scanBus(). host.lastError()
        // would be the last ID probed, usually an empty one. How it was found
        // only matters next to a failure: many drives (a JiffyDOS 1541, a
        // 1571) never hold DATA after LISTEN and are found by TALK as normal.
        if (device.error[0] != '\0' && device.byTalk)
            Serial.printf("          found by the talker turn-around; it did not keep DATA low after LISTEN\r\n");
        if (device.error[0] != '\0')
            Serial.printf("          %s. Lines at the failure: ATN%s CLK%s DATA%s\r\n",
                          device.error,
                          (device.errorLevels & 1) ? "[0]" : "[1]",
                          (device.errorLevels & 2) ? "[0]" : "[1]",
                          (device.errorLevels & 4) ? "[0]" : "[1]");

        // After the error report above: detection runs its own transactions.
        const char *type = "";
        if (device.kind == IEC_KIND_DRIVE)
        {
            type = iecDriveName(host.detectDrive(devnr));
            Serial.printf("          type[%s]\r\n", type);
        }
        if (devnr <= 30)
            recordPhysical(devnr, deviceKindLabel(device.kind), type);

        // Only disable a virtual device if a physical device with the same ID
        // actually responded on the wire.
        IECDevice *virt = IEC.findDevice(devnr);
        if (virt != nullptr && virt->isActive())
        {
            virt->setActive(false);
            notify_activity("device" + std::to_string(devnr), "disabled", "conflicting physical device detected");
            Serial.printf(" #%-2d: disabled conflicting virtual %s device\r\n", devnr, deviceTypeLabel(devnr));
            recordVirtualDisabled(devnr);
            disabledAny = true;
        }
    }

    // The physical devices found, and any virtual device disabled for them:
    // restoreActiveFromConfig() reads devices.iec.<id>.enabled back on every
    // bus RESET, so a disable that is not saved lasts only until the C64
    // resets. save() writes only when something changed.
    mlConfig.save();
    if (disabledAny)
        Serial.printf("Conflict fix saved to devices.json.\r\n");

    if (truncated)
    {
        Serial.printf("Scan stopped early: the bus became busy. Results are partial.\r\n");
        return EXIT_FAILURE;
    }

    return EXIT_SUCCESS;
}

static int iecAtnTest(int argc, char **argv)
{
    uint32_t ms = 500;
    if (argc >= 3)
    {
        int value = atoi(argv[2]);
        if (value < 10 || value > 5000)
        {
            Serial.printf("Hold time must be 10-5000 ms.\r\n");
            return EXIT_FAILURE;
        }
        ms = static_cast<uint32_t>(value);
    }

    IECHost host(IEC);
    IECLineLevels levels = host.atnTest(ms);
    if (host.refused())
    {
        Serial.printf("No test: %s.\r\n", host.lastError());
        return EXIT_FAILURE;
    }

    Serial.printf("Held ATN for %u ms. Lines as read back:\r\n", (unsigned) ms);
    Serial.printf("  ATN  %s\r\n", levels.atn ? "low" : "high");
    Serial.printf("  CLK  %s\r\n", levels.clk ? "low" : "high");
    Serial.printf("  DATA %s\r\n", levels.data ? "low" : "high");

    if (levels.ackUs == 0xFFFFFFFFu)
        Serial.printf("  No device acknowledged ATN within %u ms.\r\n", (unsigned) ms);
    else
        Serial.printf("  A device acknowledged ATN after %u us.\r\n", (unsigned) levels.ackUs);

    if (!levels.idle)
        Serial.printf("The bus was not idle before the test, so these levels are not certain.\r\n");

    if (levels.atn)
        Serial.printf("ATN works: the board pulls the line low.\r\n");
    else
        Serial.printf("ATN stayed high: this board cannot pull ATN low.\r\n");

    return levels.atn ? EXIT_SUCCESS : EXIT_FAILURE;
}

// Copy the shared IEC code region over and over (IECHost::regionTest()). A device
// has to answer ATN within 1 ms, so a copy may take half of that at most.
static int iecRegionTestBody(int argc, char **argv)
{
    const uint32_t markUs = 500;
    uint32_t count = 10000;
    if (argc >= 3)
    {
        char *end;
        long value = strtol(argv[2], &end, 10);
        if (*end != '\0' || value < 1 || value > 1000000)
        {
            Serial.printf("Usage: iec region [count 1-1000000]\r\n");
            return EXIT_FAILURE;
        }
        count = static_cast<uint32_t>(value);
    }

    if (!IECRegion::swaps())
    {
        Serial.printf("region: this board keeps all protocols resident\r\n");
        return EXIT_SUCCESS;
    }

    IECHost host(IEC);
    uint32_t bad;
    IEC.region().resetStats();
    if (!host.regionTest(count, bad))
    {
        Serial.printf("region: stopped, %s\r\n", host.lastError());
        return EXIT_FAILURE;
    }

    uint32_t worst = IEC.region().stats().worstUs;
    bool pass = bad == 0 && worst <= markUs;
    Serial.printf("region: %lu loads, %lu bad, worst %lu us, mark %lu us: %s\r\n",
                  (unsigned long)count, (unsigned long)bad, (unsigned long)worst,
                  (unsigned long)markUs, pass ? "pass" : "FAIL");
    return pass ? EXIT_SUCCESS : EXIT_FAILURE;
}

// iec region file {folder} [rounds]: write every image of this firmware to a file in
// the folder, load each one from its file into the region (IECHost::regionFileTest()),
// check that damaged files are refused, and delete the files again.
static int iecRegionFileBody(int argc, char **argv)
{
    uint32_t rounds = 10;
    if (argc >= 5)
    {
        char *end;
        long value = strtol(argv[4], &end, 10);
        rounds = *end == '\0' && value >= 1 && value <= 10000 ? value : 0;
    }
    if (argc < 4 || rounds == 0)
    {
        Serial.printf("Usage: iec region file {folder} [rounds 1-10000]\r\n");
        return EXIT_FAILURE;
    }
    if (!IECRegion::swaps())
    {
        Serial.printf("region: this board keeps all protocols resident\r\n");
        return EXIT_SUCCESS;
    }

    char path[128];
    auto setPath = [&](uint8_t image) {
        snprintf(path, sizeof(path), "%s/iecimg%02u.tst", argv[3], (unsigned)image);
    };
    uint32_t stored = 0;        // bit for each image that has a file
    uint32_t files = 0, bad = 0;
    for (uint8_t i = 1; i <= IEC_IMAGE_COUNT; i++)
    {
        setPath(i);
        if (access(path, F_OK) == 0)
        {
            Serial.printf("region: %s exists already, delete it first\r\n", path);
            bad++;
            break;
        }
        const char *problem = IECRegion::saveFile((IECImage)i, path);
        if (!problem) { stored |= 1UL << i; files++; continue; }
        if (strcmp(problem, "not in this build") == 0) continue;
        Serial.printf("region: %s: %s\r\n", path, problem);
        unlink(path);
        bad++;
        break;
    }

    IECHost host(IEC);
    uint32_t loads = 0, us = 0, best = UINT32_MAX, worst = 0, over5 = 0, over20 = 0;
    uint64_t total = 0;
    size_t psram = 0, internal = 0;     // most that one load took, all tasks included
    for (uint32_t round = 0; round < rounds && bad == 0; round++)
        for (uint8_t i = 1; i <= IEC_IMAGE_COUNT; i++)
        {
            if (!(stored & 1UL << i)) continue;
            setPath(i);
            const size_t psramFree = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
            const size_t internalFree = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
            heap_caps_monitor_local_minimum_free_size_start();
            const char *problem = host.regionFileTest((IECImage)i, path, us);
            const size_t psramLow = heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM);
            const size_t internalLow = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
            heap_caps_monitor_local_minimum_free_size_stop();
            if (psramFree > psramLow) psram = std::max(psram, psramFree - psramLow);
            if (internalFree > internalLow) internal = std::max(internal, internalFree - internalLow);

            loads++;
            if (problem)
            {
                if (bad++ < 5) Serial.printf("region: %s: %s\r\n", path, problem);
                continue;
            }
            total += us;
            best = std::min(best, us);
            worst = std::max(worst, us);
            if (us > 5000) over5++;
            if (us > 20000) over20++;
            vTaskDelay(1);
        }

    // A changed byte and a missing end must be refused
    if (files > 0 && bad == 0)
    {
        setPath(1);
        struct stat info = {};
        stat(path, &info);
        int file = open(path, O_RDWR);
        uint8_t byte = 0;
        bool changed = file >= 0 && lseek(file, 100, SEEK_SET) == 100 && read(file, &byte, 1) == 1;
        byte ^= 1;
        changed = changed && lseek(file, 100, SEEK_SET) == 100 && write(file, &byte, 1) == 1;
        if (file >= 0) close(file);
        const char *damaged = host.regionFileTest((IECImage)1, path, us);
        const char *shorter = truncate(path, info.st_size - 4) == 0
                            ? host.regionFileTest((IECImage)1, path, us) : nullptr;
        Serial.printf("region: changed byte: %s, cut file: %s\r\n",
                      damaged ? damaged : "ACCEPTED", shorter ? shorter : "ACCEPTED");
        if (!changed || !damaged || !shorter) bad++;
    }

    for (uint8_t i = 1; i <= IEC_IMAGE_COUNT; i++)
        if (stored & 1UL << i) { setPath(i); unlink(path); }

    if (total > 0)
    {
        Serial.printf("region: open to usable code: best %lu us, average %lu us, worst %lu us; "
                      "%lu over 5 ms, %lu over 20 ms\r\n",
                      (unsigned long)best, (unsigned long)(total / loads), (unsigned long)worst,
                      (unsigned long)over5, (unsigned long)over20);
        Serial.printf("region: heap used during a load: PSRAM %u bytes, internal %u bytes, "
                      "and %u bytes of stack\r\n",
                      (unsigned)psram, (unsigned)internal, (unsigned)IEC_IMAGE_FILE_BYTES);
    }
    Serial.printf("region: %lu files in %s, %lu loads, %lu bad: %s\r\n", (unsigned long)files,
                  argv[3], (unsigned long)loads, (unsigned long)bad, bad ? "FAIL" : "pass");
    return bad ? EXIT_FAILURE : EXIT_SUCCESS;
}

// iec protocol [add {file}|remove {name}]: the fast loaders that come from files
static int iecProtocol(int argc, char **argv)
{
#ifdef IEC_PROTOCOL_FILES
    if (argc >= 4 && (strcmp(argv[2], "add") == 0 || strcmp(argv[2], "remove") == 0))
    {
        const bool add = argv[2][0] == 'a';
        // Such a file is machine code that will run here: whoever only reaches the
        // board over the network must not be able to choose it
        if (add && console.execOrigin() != ESP32Console::Console::ORIGIN_SERIAL)
        {
            Serial.printf("Protocol files can only be added on the serial console.\r\n");
            return EXIT_FAILURE;
        }
        const char *problem = add ? IECProtocolFiles::add(argv[3]) : IECProtocolFiles::remove(argv[3]);
        if (problem)
        {
            Serial.printf("%s: %s\r\n", argv[3], problem);
            return EXIT_FAILURE;
        }
    }
    else if (argc != 2)
    {
        Serial.printf("Usage: iec protocol [add {file}|remove {name}]\r\n");
        return EXIT_FAILURE;
    }

    bool any = false;
    for (uint8_t i = 0; i < IECProtocolFiles::MAX; i++)
    {
        const IECProtocolFiles::Entry *e = IECProtocolFiles::entry(i);
        if (!e) continue;
        any = true;
        const char *problem = e->crashed ? "the firmware crashed while it ran, add it again to use it"
            : iecProtocolProblem(e->header, IECRegion::address(), IEC_IMAGE_MAX_WORDS);
        Serial.printf("%-15s %s%s%s\r\n", e->header.name, e->path, problem ? ": " : "", problem ? problem : "");
    }
    if (!any) Serial.printf("No protocol files, all fast loaders are from the firmware.\r\n");
    return EXIT_SUCCESS;
#else
    Serial.printf("This build cannot use protocol files.\r\n");
    return EXIT_FAILURE;
#endif
}

// The bus task copies on core 1. On core 0 Wi-Fi interrupts a copy for up to
// 33 ms (fujiloaf-rev0, 2026-12-31), so a time measured there says nothing.
static int iecRegionTest(int argc, char **argv)
{
    int rc;
    const bool file = argc >= 3 && strcmp(argv[2], "file") == 0;
    if (iecTryOnHostCore(file ? iecRegionFileBody : iecRegionTestBody, argc, argv,
                         4096 + (file ? IEC_IMAGE_FILE_BYTES : 0), rc)) return rc;
    Serial.printf("region: not enough memory to run on the bus core, try again later\r\n");
    return EXIT_FAILURE;
}

// Test the JiffyDOS host byte receive against one device: read the status line
// with the JiffyDOS detection answer and the Jiffy byte receive, then read the
// same line again with the standard protocol as the reference.
// The transfer passes only when the drive answered the detection, the line
// ended with EOI, it has the status shape "NN,message,NN,NN", and the standard
// read returns the same bytes. The old reference read came back empty because
// the Jiffy read uses the status line up; resetStatusChannel() fixes that, and
// the Jiffy result cannot change after the fact.
// Set in receiveJiffyByteHost()'s file (lib/bus/iec/protocol/jiffydos.cpp).
extern uint8_t iecJiffyTraceOn;
extern void iecJiffyTraceDump();

// A status line is "NN,message,NN,NN": two digits, a message, then the track
// and sector, two digits each. Checking the whole shape, not only the first
// two digits, means a cut or shifted line cannot report PASS.
static bool looksLikeStatusLine(const char *s, uint8_t n)
{
    if (n < 10) return false;

    uint8_t commas = 0;
    for (uint8_t i = 0; i < n; i++)
        if (s[i] == ',') commas++;

    return commas >= 3 &&
           isdigit((unsigned char)s[0]) && isdigit((unsigned char)s[1]) &&
           s[2] == ',' &&
           s[n - 3] == ',' &&
           isdigit((unsigned char)s[n - 2]) && isdigit((unsigned char)s[n - 1]);
}

static int iecJiffyTest(int argc, char **argv)
{
    // "iec jiffy disable" / "iec jiffy enable": the automatic use of the Jiffy
    // byte protocol. It is on at boot, and every read asks for the drive's
    // detection answer while it is on.
    if (argc >= 3 &&
        (strcmp(argv[2], "disable") == 0 || strcmp(argv[2], "enable") == 0))
    {
        bool on = strcmp(argv[2], "enable") == 0;
        IECHost::setJiffyEnabled(on);
        Serial.printf("JiffyDOS protocol %s\r\n", on ? "enabled" : "disabled");
        return EXIT_SUCCESS;
    }

    // The test below forces a Jiffy read, so it cannot run while the protocol
    // is off. Say so instead of showing a PASS that the setting forbids.
    if (!IECHost::jiffyEnabled())
    {
        Serial.printf("JiffyDOS protocol is disabled: \"iec jiffy enable\"\r\n");
        return EXIT_FAILURE;
    }

    uint8_t devnr = BUS_DEVICEID_SYSTEM;
    if (argc >= 3)
    {
        int value = atoi(argv[2]);
        if (value < 0 || value > 30)
        {
            Serial.printf("Invalid device ID. Must be 0-30.\r\n");
            return EXIT_FAILURE;
        }
        devnr = static_cast<uint8_t>(value);
    }

    // "iec jiffy <id> t" turns the per-byte trace on or off. The receive
    // timing is fixed in code: lib/bus/iec/protocol/jiffydos.cpp.
    if (argc >= 4)
    {
        if (strcmp(argv[3], "t") == 0)
            iecJiffyTraceOn = iecJiffyTraceOn ? 0 : 1;
        else
            Serial.printf("  timing is fixed in code; only \"t\" is taken here\r\n");
    }

    IECHost host(IEC);
    char jiffy[64] = { 0 };
    char reference[64] = { 0 };

    // The Jiffy read goes first. The reference read comes after it, on a
    // channel 15 reset the C64 way: the Jiffy bytes are already in the buffer,
    // so the extra traffic cannot change the Jiffy result.
    uint8_t nJiffy = host.readStatus(devnr, jiffy, sizeof(jiffy), true);
    iecJiffyTraceDump();   // after the read, never between two bytes

    bool answered = IEC.jiffyAnswered();
    bool complete = host.lastStatusComplete();
    bool shaped   = looksLikeStatusLine(jiffy, nJiffy);
    const char *jiffyError = host.lastError();

    // The truth about the Jiffy read: what the same line looks like when it is
    // read again with the standard protocol. A corrupted Jiffy byte cannot
    // match it, so a false PASS is impossible.
    host.resetStatusChannel(devnr);
    uint8_t nRef = host.readStatus(devnr, reference, sizeof(reference));
    bool refOk = (nRef == nJiffy) && (strcmp(reference, jiffy) == 0);

    bool pass = answered && complete && shaped && refOk;

    char jiffyState[192];
    IEC.debugState(jiffyState, sizeof(jiffyState));

    Serial.printf("jiffy [%u] \"%s\"\r\n", (unsigned)nJiffy, jiffy);
    Serial.printf("  crc32 jiffy %08lX\r\n",
                  (unsigned long)esp_rom_crc32_le(0, (const uint8_t *)jiffy, nJiffy));
    Serial.printf("iec   [%u] \"%s\"\r\n", (unsigned)nRef, reference);
    Serial.printf("  crc32 std %08lX\r\n",
                  (unsigned long)esp_rom_crc32_le(0, (const uint8_t *)reference, nRef));
    Serial.printf("  state %s\r\n", jiffyState);
    Serial.printf("detection answered %s\r\n", answered ? "yes" : "no");

    // Say which check failed, so a FAIL is a finding and not a guess.
    if (nJiffy == 0)
        Serial.printf("  no status line: %s\r\n", jiffyError);
    else
    {
        if (!complete)
            Serial.printf("  the line stopped before EOI: %s\r\n", jiffyError);
        if (!shaped)
            Serial.printf("  not a status line shape: want \"NN,message,NN,NN\"\r\n");
    }
    if (!refOk)
        Serial.printf("  the standard read does not match: [%u] \"%s\"\r\n",
                      (unsigned)nRef, reference);

    Serial.printf("Jiffy byte transfer: %s\r\n", pass ? "PASS" : "FAIL");

    return pass ? EXIT_SUCCESS : EXIT_FAILURE;
}

// ---------------------------------------------------------------------------
// "iec dir [id]" and "iec load [id] {filename}" -- the C64's open and read.
//
// Opening is the C64's OPEN:  LISTEN|id, OPEN|channel, filename, UNLISTEN.
// Reading is the C64's INPUT#: TALK|id, REOPEN|channel, then the data bytes
// until the drive sends EOI. The TALK byte carries the JiffyDOS detection, so
// a drive that answers it is read with the Jiffy byte protocol and any other
// drive falls back to standard IEC.
// ---------------------------------------------------------------------------

// Read the whole open stream and return the byte count, or -1 on an error.
// showText prints the bytes as a listing (CR starts a new line) and drops the
// two-byte load address that BASIC files start with.
static long iecReadStream(uint8_t devnr, uint8_t channel, const char *filename,
                          bool showText, char *why, size_t whyLen)
{
    IECHost host(IEC);

    // 10 minutes: a whole file is read in one talk session at ~400 bytes/s.
    host.setTimeout(600000);

    if (!host.openForRead(devnr, channel, filename))
    {
        snprintf(why, whyLen, "OPEN \"%s\" failed: %s", filename, host.lastError());
        return -1;
    }

    // A drive that has just opened a file holds the bus while it searches the
    // disk, and a TALK sent during that search is never answered ("talker never
    // released CLK"). It needs about a second to find the file.
    //
    // Do NOT read the status channel here to fill that time: after such a read
    // the drive answers the status read that follows the FILE with a single
    // junk byte flagged EOI, so the line is lost. Measured on 2026-12-13
    // against a 1541 with a 75-byte file: the read after the file came back
    // wrong in 4 of the 5 loads that had read the status after OPEN, and right
    // in all 20 that had not.
    vTaskDelay(pdMS_TO_TICKS(1000));

    // Byte protocol, with the JiffyDOS variant when the drive answers the
    // detection on TALK: measured faster than stock and proven on a 1541.
    //
    // The JiffyDOS LOAD block transfer (receiveJiffyBlockHost) is NOT used here.
    // A 1541 with JiffyDOS 5.0/6.01 stays on the byte protocol after TALK 0x61,
    // also with the detection on that byte and with the load address read
    // first: measured on 2026-12-14, CLK low + DATA high for ~550us and then a
    // byte, which is the byte protocol's "ready". The drive's block sender is
    // a separate routine that the command sequence did not reach, so the block
    // reader stays unused until its trigger is known.
    uint32_t total = 0;
    uint8_t *data = host.readFileToPsram(devnr, channel, total, true);
    Serial.printf("  protocol: %s\r\n",
                  host.lastReadUsedJiffy() ? "JiffyDOS" : "standard");

    host.closeChannel(devnr, channel);

    // The status channel says why a read stopped: 00, OK on a clean end.
    char status[64] = { 0 };
    if (host.readStatus(devnr, status, sizeof(status)) > 0)
        Serial.printf("  status: %s\r\n", status);

    if (data == nullptr)
    {
        // A drive that has nothing to send reports it on the status channel
        // ("62, FILE NOT FOUND"); the bus error only says where the read
        // stopped. Prefer the drive's own answer.
        const char *reason = (status[0] != '\0' && strncmp(status, "00,", 3) != 0)
                                 ? status
                                 : host.lastError();
        snprintf(why, whyLen, "read stopped after %lu bytes: %s",
                 (unsigned long)total, reason);
        return -1;
    }

    if (showText)
    {
        // the two-byte load address comes first, then the listing
        for (uint32_t i = 2; i < total; i++)
        {
            uint8_t c = data[i];
            if (c == 0x0D) Serial.printf("\r\n");
            else if (c >= 0x20 && c < 0x7F) Serial.printf("%c", (char)c);
            else Serial.printf(".");
        }
        Serial.printf("\r\n");
    }

    // The same file must give the same CRC on every run: that is the check
    // that no byte was lost or repeated. The heap tag shows where the buffer
    // lives - PSRAM on every board that has it.
    Serial.printf("  crc32 %08lX in %s\r\n",
                  (unsigned long)esp_rom_crc32_le(0, data, total),
                  esp_ptr_external_ram(data) ? "PSRAM" : "internal RAM");

    heap_caps_free(data);
    return (long)total;
}


// ---------------------------------------------------------------------------
// "iec save", "iec dump" and "iec write" -- moving files between the console's
// own filesystem and a physical drive.
// ---------------------------------------------------------------------------


// Resolve a console path to an MFSOwner URL, as "cp" does: a relative name is
// taken from the console's current path, a URL or an absolute path as written.
std::string iecLocalPath(const char *arg)
{
    if (strstr(arg, "://") != nullptr) return arg;
    if (arg[0] == '/' && arg[1] != '/') return arg;
    std::string dir = ESP32Console::getCurrentPathUrl();
    // The root path is "/": it must not become "//name", which is a
    // directory, not a file.
    if (!dir.empty() && dir.back() == '/') return dir + arg;
    return dir + "/" + arg;
}

// The last path component: the name a saved file gets on the drive.
static std::string iecBaseName(const char *path)
{
    std::string s(path);
    size_t slash = s.find_last_of('/');
    return (slash == std::string::npos) ? s : s.substr(slash + 1);
}

// A clean CBM status starts with "00": 00, OK,00,00. Anything else is the
// drive's own reason for a failure.
static bool iecIsOkStatus(const char *status)
{
    return status[0] == '0' && status[1] == '0';
}


static bool iecParseDevice(int argc, char **argv, uint8_t *devnr, int argIdx)
{
    *devnr = BUS_DEVICEID_SYSTEM;
    if (argc <= argIdx) return true;

    int value = atoi(argv[argIdx]);
    if (value < 0 || value > 30)
    {
        Serial.printf("Invalid device ID. Must be 0-30.\r\n");
        return false;
    }
    *devnr = static_cast<uint8_t>(value);
    return true;
}


static int iecDir(int argc, char **argv)
{
    uint8_t devnr = 0;
    if (!iecParseDevice(argc, argv, &devnr, 2)) return EXIT_FAILURE;

    Serial.printf("directory of #%u ($):\r\n", (unsigned) devnr);

    char why[96] = { 0 };
    long bytes = iecReadStream(devnr, IEC_CHANNEL_LOAD, "$", true, why, sizeof(why));

    // The listing ends with CR, so only add a line break if the last one is open
    Serial.printf("\r\n%s: %ld bytes%s%s\r\n",
                  bytes < 0 ? "FAIL" : "PASS",
                  bytes < 0 ? 0L : bytes,
                  why[0] ? " -- " : "", why);
    return bytes < 0 ? EXIT_FAILURE : EXIT_SUCCESS;
}


static int iecLoad(int argc, char **argv)
{
    uint8_t devnr = 0;
    if (!iecParseDevice(argc, argv, &devnr, 2)) return EXIT_FAILURE;

    if (argc < 4)
    {
        Serial.printf("Usage: iec load [id] {filename}\r\n");
        return EXIT_FAILURE;
    }

    const char *filename = argv[3];
    Serial.printf("load \"%s\" from #%u:\r\n", filename, (unsigned) devnr);

    char why[96] = { 0 };
    long bytes = iecReadStream(devnr, IEC_CHANNEL_LOAD, filename, false, why, sizeof(why));

    // 0 bytes is never a good answer: the drive sends nothing when it has no
    // such file, and reporting that as a pass hides the failure.
    bool pass = (bytes > 0);
    if (bytes == 0 && why[0] == '\0')
        snprintf(why, sizeof(why), "the drive sent no data");

    Serial.printf("%s: %ld bytes%s%s\r\n",
                  pass ? "PASS" : "FAIL",
                  bytes < 0 ? 0L : bytes,
                  why[0] ? " -- " : "", why);
    return pass ? EXIT_SUCCESS : EXIT_FAILURE;
}


// "iec save {id} {file}": read a file from the console's current directory and
// SAVE it to the drive: OPEN 1,<name>, then the bytes, EOI on the last one.
static int iecSave(int argc, char **argv)
{
    ESP32Console::cancel_begin();
    uint8_t devnr = 0;
    if (!iecParseDevice(argc, argv, &devnr, 2)) return EXIT_FAILURE;

    if (argc < 4)
    {
        Serial.printf("Usage: iec save [id] {file}\r\n");
        return EXIT_FAILURE;
    }

    const char *filename = argv[3];
    std::unique_ptr<MFile> src(ESP32Console::resolveConsolePath(filename));
    if (src == nullptr || !src->exists() || src->isDirectory())
    {
        Serial.printf("save: cannot read '%s'\r\n", filename);
        return EXIT_FAILURE;
    }

    auto in = src->getSourceStream(std::ios_base::in);
    if (!in || !in->isOpen())
    {
        Serial.printf("save: cannot open '%s'\r\n", filename);
        return EXIT_FAILURE;
    }

    // CBM DOS names are 16 characters, and a C64 letter goes out as PETSCII
    // $41-$5A, which the map makes from lower-case text.
    std::string base = iecBaseName(filename);
    if (base.empty())
    {
        Serial.printf("save: cannot derive a name from '%s'\r\n", filename);
        return EXIT_FAILURE;
    }
    if (base.size() > 16) base.resize(16);
    mstr::toLower(base);
    std::string name = mstr::toPETSCII2(base);

    Serial.printf("save \"%s\" to #%u:\r\n", base.c_str(), (unsigned) devnr);

    IECHost host(IEC);
    host.setTimeout(600000);

    if (!host.openForWrite(devnr, IEC_CHANNEL_SAVE, name.c_str()))
    {
        Serial.printf("FAIL: OPEN failed: %s\r\n", host.lastError());
        return EXIT_FAILURE;
    }
    Serial.printf("  protocol: %s\r\n",
                  host.lastWriteUsedJiffy() ? "JiffyDOS" : "standard");

    // One chunk of look-ahead: only the last chunk of the file may carry EOI,
    // and a stream does not always report its size.
    uint8_t cur[256];
    uint8_t next[256];
    uint32_t curLen = in->read(cur, sizeof(cur));
    uint32_t written = 0;
    bool ok = true;
    bool cancelled = false;

    while (curLen > 0)
    {
        uint32_t nextLen = in->read(next, sizeof(next));
        bool last = (nextLen == 0);

        if (!host.writeChannel(devnr, IEC_CHANNEL_SAVE, cur, (uint16_t) curLen, last))
        {
            Serial.printf("FAIL: write stopped after %lu bytes: %s\r\n",
                          (unsigned long) written, host.lastError());
            ok = false;
            break;
        }

        written += curLen;
        memcpy(cur, next, nextLen);
        curLen = nextLen;

        if (ESP32Console::cancel_requested())
        {
            cancelled = true;
            ok = false;
            break;
        }
    }

    host.closeChannel(devnr, IEC_CHANNEL_SAVE);

    char status[64] = { 0 };
    if (host.readStatus(devnr, status, sizeof(status)) > 0)
        Serial.printf("  status: %s\r\n", status);

    if (cancelled)
    {
        Serial.printf("FAIL: cancelled after %lu bytes\r\n", (unsigned long) written);
        return EXIT_FAILURE;
    }

    bool pass = ok && iecIsOkStatus(status);
    Serial.printf("%s: %lu bytes saved as \"%s\"\r\n",
                  pass ? "PASS" : "FAIL", (unsigned long) written, base.c_str());
    return pass ? EXIT_SUCCESS : EXIT_FAILURE;
}




static std::string joinArgs(int argc, char **argv, int from);

static int iec(int argc, char **argv)
{
    if (argc < 2)
    {
        iecStatus();
        return EXIT_SUCCESS;
    }

    if (mstr::isNumeric(argv[1]))
    {
        return iecDeviceStatus(argv[1]);
    }
    else if (strcmp(argv[1], "sleep") == 0)
    {
        if (argc >= 3)
        {
            int value = atoi(argv[2]);
            if (value < 0 || value > 30)
            {
                Serial.printf("Invalid device ID. Must be 0-30.\r\n");
                return EXIT_FAILURE;
            }
            uint8_t devnr = static_cast<uint8_t>(value);
            IECDevice *dev = IEC.findDevice(devnr, true);
            if (dev == nullptr)
            {
                Serial.printf("No device #%u attached.\r\n", devnr);
                return EXIT_FAILURE;
            }
            dev->setActive(false);
            notify_activity("device" + std::to_string(devnr), "disabled");
            Serial.printf("Device #%u disabled until reset/reboot.\r\n", devnr);
            return EXIT_SUCCESS;
        }
        IEC.end();
        notify_activity("bus", "disabled");
        Serial.printf("IEC bus disabled.\r\n");
        return EXIT_SUCCESS;
    }
    else if (strcmp(argv[1], "wake") == 0)
    {
        if (argc >= 3)
        {
            int value = atoi(argv[2]);
            if (value < 0 || value > 30)
            {
                Serial.printf("Invalid device ID. Must be 0-30.\r\n");
                return EXIT_FAILURE;
            }
            uint8_t devnr = static_cast<uint8_t>(value);
            IECDevice *dev = IEC.findDevice(devnr, true);
            if (dev == nullptr)
            {
                Serial.printf("No device #%u attached.\r\n", devnr);
                return EXIT_FAILURE;
            }
            dev->setActive(true);
            notify_activity("device" + std::to_string(devnr), "active");
            Serial.printf("Device #%u enabled.\r\n", devnr);
            return EXIT_SUCCESS;
        }
        IEC.begin();
        notify_activity("bus", "active");
        Serial.printf("IEC bus enabled.\r\n");
        return EXIT_SUCCESS;
    }
    else if (strcmp(argv[1], "scan") == 0)
    {
        return iecScan(argc, argv);
    }
    else if (strcmp(argv[1], "jiffy") == 0)
    {
        return iecJiffyTest(argc, argv);
    }
    else if (strcmp(argv[1], "dir") == 0)
    {
        return iecDir(argc, argv);
    }
    else if (strcmp(argv[1], "load") == 0)
    {
        return iecLoad(argc, argv);
    }
    else if (strcmp(argv[1], "save") == 0)
    {
        return iecSave(argc, argv);
    }
    else if (strcmp(argv[1], "dump") == 0)
    {
        return iecDiskDump(argc, argv);
    }
    else if (strcmp(argv[1], "write") == 0)
    {
        return iecDiskWrite(argc, argv);
    }
    else if (strcmp(argv[1], "copy") == 0)
    {
        return iecDiskCopy(argc, argv);
    }
    else if (strcmp(argv[1], "fast") == 0)
    {
        return iecFast(argc, argv);
    }
    else if (strcmp(argv[1], "atn") == 0)
    {
        return iecAtnTest(argc, argv);
    }
    else if (strcmp(argv[1], "state") == 0)
    {
        // "iec state reset" zeroes the counters before it prints them
        if (argc > 2 && strcmp(argv[2], "reset") == 0)
        {
            IEC.debugReset();
            IEC.region().resetStats();
        }

        char buf[256];
        IEC.debugState(buf, sizeof(buf));
        Serial.printf("%s\r\n", buf);
        Serial.printf("hand[last %lu us, delay %lu us, max %lu us, %lu of %lu over 60 us]\r\n",
                      (unsigned long)IEC.handLastUs(), (unsigned long)IEC.handDelayUs(),
                      (unsigned long)IEC.handMaxUs(), (unsigned long)IEC.handSlow(),
                      (unsigned long)IEC.handCount());
        const auto &js = IEC.jiffyStats();
        Serial.printf("jiffy[rx %lu, tx %lu, rx anchor miss %lu, tx no ack %lu, rx late %lu, tx late %lu] standard tx late %lu\r\n",
                      (unsigned long)js.rxBytes, (unsigned long)js.txBytes,
                      (unsigned long)js.rxAnchorMiss, (unsigned long)js.txNoAck,
                      (unsigned long)js.rxLate, (unsigned long)js.txLate,
                      (unsigned long)js.stdTxLate);
        if (IECRegion::swaps())
        {
            const auto &rs = IEC.region().stats();
            Serial.printf("region[%s, %lu loads, last %lu us, worst %lu us]\r\n",
                          iecImageName(IEC.region().current()), (unsigned long)rs.loads,
                          (unsigned long)rs.lastUs, (unsigned long)rs.worstUs);
        }
        else
            Serial.printf("region[resident]\r\n");
        return EXIT_SUCCESS;
    }
    else if (strcmp(argv[1], "region") == 0)
    {
        return iecRegionTest(argc, argv);
    }
    else if (strcmp(argv[1], "protocol") == 0)
    {
        return iecProtocol(argc, argv);
    }
    else if (strcmp(argv[1], "progress") == 0)
    {
        if (argc >= 3)
            iecSetSrqProgress(strcmp(argv[2], "on") == 0);
        Serial.printf("dump/write/copy progress over SRQ: %s\r\n", iecSrqProgressOn() ? "on" : "off");
        return EXIT_SUCCESS;
    }
    else if (strcmp(argv[1], "send") == 0)
    {
        // Send bytes to the computer as SRQ pulses (IECSrqTx.h). Text is
        // PETSCII-encoded as "exec" does (type it lowercase); 0x.. runs are
        // raw bytes.
        if (argc < 3)
        {
            Serial.printf("Usage: iec send {text or 0xXX bytes}\r\n");
            return EXIT_FAILURE;
        }
        std::string data = ESP32Console::encodeDosCommand(joinArgs(argc, argv, 2));
        for (size_t i = 0; i < data.size(); i++)
        {
            if (!IEC.sendSRQByte((uint8_t) data[i]))
            {
                Serial.printf("FAIL: could not queue byte %u (no SRQ output, or queue full)\r\n", (unsigned) i);
                return EXIT_FAILURE;
            }
        }
        Serial.printf("queued %u byte(s)\r\n", (unsigned) data.size());
        return EXIT_SUCCESS;
    }
    else if (strcmp(argv[1], "reset") == 0)
    {
        // Reset the drives with the RESET line. On a board where that line is
        // input only there is nothing to pulse, so the bus is freed instead.
        IECHost host(IEC);
        if (host.resetBus())
            Serial.printf("RESET line pulsed.\r\n");
        else
            Serial.printf("RESET line is input only on this board; freed a held bus instead.\r\n");
        return EXIT_SUCCESS;
    }

    Serial.printf("Usage: iec [<id>|sleep|wake [id]|scan [start] [end]|dir [id]|load [id] {file}|save [id] {file}|dump <id> [p<n>] {file}|write <id> [p<n>] {file}|copy <src> [p<n>] <dst> [p<n>]|fast <id> [{file}|write]|jiffy [id]|jiffy enable|jiffy disable|atn [ms]|state [reset]|region [count|file {folder} [rounds]]|protocol [add {file}|remove {name}]|send {text|0xXX}|progress [on|off]|reset]\r\n");
    return EXIT_FAILURE;
}
#else
static int iec(int argc, char **argv)
{
    Serial.printf("IEC bus support is disabled in this build.\r\n");
    return EXIT_FAILURE;
}
#endif

// ------------------------------------------------------------------------
// "use" / "exec" -- drive the currently selected device from the console.
// ------------------------------------------------------------------------

// Device id selected with "use", 0 when none.
static uint8_t s_use_device = 0;

// The drive devices live in the Meatloaf container, not in the bus's device
// table, so resolve through it rather than IEC.findDevice() -- that returns
// an IECDevice*, which cannot be narrowed to iecDrive* without RTTI.
static iecDrive *findDrive(uint8_t devnr)
{
    for (int i = 0; i < MAX_DISK_DEVICES; i++)
    {
        fujiDisk *disk = Meatloaf.get_disks(i);
        if (disk != nullptr && disk->disk_dev.id() == devnr)
            return &disk->disk_dev;
    }

    // Meatloaf itself (device 30) is a drive too, but is not in _fnDisks.
    iecDrive *ml = static_cast<iecDrive *>(&Meatloaf);
    if (ml->id() == devnr)
        return ml;

    return nullptr;
}

// Resolve the selection, clearing it if the device has since gone away.
static iecDrive *selectedDrive()
{
    if (s_use_device == 0)
        return nullptr;

    iecDrive *drive = findDrive(s_use_device);
    if (drive == nullptr)
        s_use_device = 0;

    return drive;
}

static int use(int argc, char **argv)
{
    if (argc < 2)
    {
        iecDrive *drive = selectedDrive();
        if (drive == nullptr)
            Serial.printf("No device selected.\r\n");
        else
            Serial.printf("Using device #%u [%s]\r\n", s_use_device, drive->getCWD().c_str());
        return EXIT_SUCCESS;
    }

    if (!mstr::isNumeric(argv[1]))
    {
        Serial.printf("Usage: use {device id}   (0 = none)\r\n");
        return EXIT_FAILURE;
    }

    int value = atoi(argv[1]);
    if (value < 0 || value > 30)
    {
        Serial.printf("Invalid device ID. Must be 0-30.\r\n");
        return EXIT_FAILURE;
    }

    if (value == 0)
    {
        s_use_device = 0;
        Serial.printf("No device selected.\r\n");
        return EXIT_SUCCESS;
    }

    iecDrive *drive = findDrive(static_cast<uint8_t>(value));
    if (drive == nullptr)
    {
        Serial.printf("No drive device #%d attached.\r\n", value);
        return EXIT_FAILURE;
    }

    s_use_device = static_cast<uint8_t>(value);

    // Take the device to where the console already is; setCurrentPath() keeps
    // it there from now on.
    drive->consoleSetCwd(ESP32Console::getCurrentPathUrl());
    Serial.printf("Using device #%d [%s]\r\n", value, drive->getCWD().c_str());

    return EXIT_SUCCESS;
}

// Offset/hex/ASCII dump. `base` is where these bytes sit in the whole
// transfer, so "read" can dump each chunk as it arrives without accumulating
// the file - the offset column stays continuous across calls.
static void printBytes(const uint8_t *data, size_t size, size_t base)
{
    for (size_t offset = 0; offset < size; offset += 16)
    {
        size_t len = std::min<size_t>(16, size - offset);

        Serial.printf("%04X: ", static_cast<unsigned>(base + offset));
        for (size_t i = 0; i < 16; i++)
        {
            if (i < len)
                Serial.printf("%02X ", data[offset + i]);
            else
                Serial.printf("   ");
        }

        Serial.printf(" ");
        for (size_t i = 0; i < len; i++)
        {
            uint8_t c = data[offset + i];
            Serial.printf("%c", (c >= 0x20 && c <= 0x7E) ? c : '.');
        }
        Serial.printf("\r\n");
    }
}

// Render a status line. M-R and friends answer with raw drive memory, so
// anything that is not plain printable text is dumped as hex.
static void printStatus(const std::string &status)
{
    bool printable = true;
    for (unsigned char c : status)
    {
        if (c < 0x20 || c > 0x7E)
        {
            printable = false;
            break;
        }
    }

    if (printable)
        Serial.printf("%s\r\n", status.c_str());
    else
        printBytes(reinterpret_cast<const uint8_t *>(status.data()), status.size(), 0);
}

static int execDos(int argc, char **argv)
{
    iecDrive *drive = selectedDrive();
    if (drive == nullptr)
    {
        Serial.printf("No device selected. Run \"use {device id}\" first.\r\n");
        return EXIT_FAILURE;
    }

    if (argc < 2)
    {
        // Spacing is sent exactly as typed: "B-P 2 0" wants its separators,
        // "M-R" wants its address bytes butted straight up against the verb.
        Serial.printf("Usage: exec {DOS command}\r\n");
        Serial.printf("       type in lowercase (PETSCII); binary bytes are written 0xNN,\r\n");
        Serial.printf("       and one 0x may carry a run: 0x000009 == 0x000x000x09\r\n");
        Serial.printf("       e.g. exec i0:            exec \"s0:filename\"\r\n");
        Serial.printf("            exec m-r0x000009                 read 9 bytes at $0000\r\n");
        Serial.printf("            exec m-w0x000009010203040506070809  write 9 bytes at $0000\r\n");
        return EXIT_FAILURE;
    }

    // No busy check: the console's own "open" leaves channels open, and being
    // able to read the status mid-transfer is most of the point of simulating
    // the C64.  The cost is real and accepted -- if a C64 is mid-transfer on
    // this drive, the console task can step on the IEC task -- and it is the
    // same exposure "mount" and "partition" already carry.

    // Rejoin the tokens the console split on whitespace.
    std::string line;
    for (int i = 1; i < argc; i++)
    {
        if (i > 1) line += ' ';
        line += argv[i];
    }

    std::string command = ESP32Console::encodeDosCommand(line);
    if (command.size() > 255)
        command.resize(255);

    bool isError = false;
    std::string status = drive->consoleExecDos(command, &isError);
    printStatus(status);

    return isError ? EXIT_FAILURE : EXIT_SUCCESS;
}

namespace ESP32Console
{
    int iecSelectedDeviceId()
    {
        return s_use_device;
    }

    void iecSyncSelectedDeviceCwd(const std::string &url)
    {
        iecDrive *drive = selectedDrive();
        if (drive != nullptr)
            drive->consoleSetCwd(url);
    }
}

int enable(int argc, char **argv)
{
    if (argc != 2)
    {
        Serial.printf("enable {id_1}|{id_1},{id_2},...\r\n");
        return EXIT_SUCCESS;
    }

    Meatloaf.enable(argv[1]);

    return EXIT_SUCCESS;
}

int disable(int argc, char **argv)
{
    if (argc != 2)
    {
        Serial.printf("disable {id_1}|{id_1},{id_2},...\r\n");
        return EXIT_SUCCESS;
    }

    Meatloaf.disable(argv[1]);

    return EXIT_SUCCESS;
}


// ------------------------------------------------ file channels: open/read/
//                                                   write/close
//
// These drive the selected device's FILE channels the way a C64 does, so a
// read or a write inside any mounted media can be exercised without a
// Commodore attached.  The channel number IS the secondary address, exactly as
// in OPEN <lfn>,<dev>,<sa>,"<name>" -- 0 loads, 1 saves, 2-14 are data
// channels and 15 is the command channel.

// Parse a channel argument, rejecting anything a secondary address cannot be.
static bool parseChannel(const char *arg, uint8_t *out)
{
    char *end = nullptr;
    long value = strtol(arg, &end, 10);
    if (end == arg || *end != '\0' || value < 0 || value > 15)
        return false;

    *out = (uint8_t) value;
    return true;
}

// Rejoin the tokens the console split on whitespace.  Runs of whitespace
// collapse to one space, because that is all the splitter leaves behind -- put
// the text in quotes when the exact spacing matters.
static std::string joinArgs(int argc, char **argv, int from)
{
    std::string line;
    for (int i = from; i < argc; i++)
    {
        if (i > from) line += ' ';
        line += argv[i];
    }
    return line;
}

// Print the status the drive is left holding, and report whether it is an error.
static int reportStatus(iecDrive *drive)
{
    bool isError = false;
    printStatus(drive->consoleStatus(&isError));
    return isError ? EXIT_FAILURE : EXIT_SUCCESS;
}

static int openChannel(int argc, char **argv)
{
    iecDrive *drive = selectedDrive();
    if (drive == nullptr)
    {
        Serial.printf("No device selected. Run \"use {device id}\" first.\r\n");
        return EXIT_FAILURE;
    }

    uint8_t channel = 0;
    if (argc < 3 || !parseChannel(argv[1], &channel))
    {
        Serial.printf("Usage: open {channel 0-15} {filename}\r\n");
        Serial.printf("       channel is the secondary address: 0 load, 1 save,\r\n");
        Serial.printf("       2-14 data, 15 command.  Type lowercase (PETSCII).\r\n");
        Serial.printf("       e.g. open 0 $            open 2 \"data,s,r\"\r\n");
        Serial.printf("            open 1 @:notes.seq  open 15 i0:\r\n");
        return EXIT_FAILURE;
    }

    std::string name = ESP32Console::encodeDosCommand(joinArgs(argc, argv, 2));

    // Opening 15 with a name RUNS that command on a real C64 -- that is what
    // OPEN 15,8,15,"I0" does -- so route it where "exec" goes rather than
    // handing a command string to the file-open path.
    if (channel == 15)
    {
        bool isError = false;
        printStatus(drive->consoleExecDos(name, &isError));
        return isError ? EXIT_FAILURE : EXIT_SUCCESS;
    }

    drive->consoleOpen(channel, name);

    // The open's own return is not the answer: a lazy stream reports failure
    // through the status channel, which is what the C64 reads too.
    return reportStatus(drive);
}

static int readChannel(int argc, char **argv)
{
    iecDrive *drive = selectedDrive();
    if (drive == nullptr)
    {
        Serial.printf("No device selected. Run \"use {device id}\" first.\r\n");
        return EXIT_FAILURE;
    }

    uint8_t channel = 0;
    if (argc < 2 || !parseChannel(argv[1], &channel))
    {
        Serial.printf("Usage: read {channel 0-15} [byte count]\r\n");
        Serial.printf("       reads to end of file when no count is given.\r\n");
        Serial.printf("       a cast:// or ws:// channel reads one line.\r\n");
        Serial.printf("       channel 15 reads the status, as INPUT#15 does.\r\n");
        Serial.printf("       press ESC to cancel.\r\n");
        return EXIT_FAILURE;
    }

    // Channel 15 never reaches iecDrive::read() on the bus - IECFileDevice
    // answers it from getStatusData(). That is what INPUT#15,A$ reads, so it
    // must answer here too rather than "61, FILE NOT OPEN".  Printed once:
    // falling through to reportStatus() would consume a second status.
    if (channel == 15)
    {
        bool isError = false;
        printStatus(drive->consoleStatus(&isError));
        return isError ? EXIT_FAILURE : EXIT_SUCCESS;
    }

    size_t limit = 0;   // 0 = to end of file
    if (argc > 2)
    {
        char *end = nullptr;
        long value = strtol(argv[2], &end, 10);
        if (end == argv[2] || *end != '\0' || value < 0)
        {
            Serial.printf("Invalid byte count: %s\r\n", argv[2]);
            return EXIT_FAILURE;
        }
        limit = (size_t) value;
    }

    // A cast:// or ws:// channel never ends: every read yields a fresh line (a
    // status line, or a message / an empty line). With no byte count, read one
    // line and stop at its CR, as INPUT# does.
    bool line_mode = false;
    if (limit == 0)
    {
        for (const auto &info : drive->consoleChannels())
            if (info.channel == channel && (info.name.compare(0, 7, "cast://") == 0 ||
                                            info.name.compare(0, 5, "ws://") == 0 ||
                                            info.name.compare(0, 6, "wss://") == 0))
                line_mode = true;
    }

    ESP32Console::cancel_begin();

    // EOI ends the read as it ends an INPUT#: a REL channel raises it on each
    // record's last byte and would otherwise run on into the next record.
    bool cancelled = false;
    bool ended = false;
    size_t total = ESP32Console::dos_read_loop(
        limit,
        [drive, channel, line_mode, &ended](uint8_t *buf, uint8_t len) -> uint8_t {
            if (ended)
                return 0;
            bool eoi = false;
            uint8_t n = drive->consoleRead(channel, buf, len, &eoi);
            ended = eoi || (line_mode && n > 0 && memchr(buf, 0x0D, n) != nullptr);
            return n;
        },
        [](const uint8_t *buf, size_t len, size_t offset) {
            printBytes(buf, len, offset);
        },
        [] { return ESP32Console::cancel_requested(); },
        &cancelled);

    if (cancelled)
        Serial.printf("cancelled after %u bytes\r\n", (unsigned) total);
    else
        Serial.printf("%u bytes\r\n", (unsigned) total);

    // A read of 0 on the FIRST call is the device's error signal, not an empty
    // file, and the reason is on the status channel (62, FILE NOT FOUND).
    return reportStatus(drive);
}

static int writeChannel(int argc, char **argv)
{
    iecDrive *drive = selectedDrive();
    if (drive == nullptr)
    {
        Serial.printf("No device selected. Run \"use {device id}\" first.\r\n");
        return EXIT_FAILURE;
    }

    uint8_t channel = 0;
    if (argc < 3 || !parseChannel(argv[1], &channel))
    {
        Serial.printf("Usage: write {channel 0-15} {data}\r\n");
        Serial.printf("       type lowercase (PETSCII); binary bytes are written 0xNN,\r\n");
        Serial.printf("       and one 0x may carry a run: 0x000009 == 0x000x000x09\r\n");
        Serial.printf("       runs of whitespace collapse to one space; quote to keep them\r\n");
        Serial.printf("       channel 15 sends a DOS command, as PRINT#15 does.\r\n");
        return EXIT_FAILURE;
    }

    std::string data = ESP32Console::encodeDosCommand(joinArgs(argc, argv, 2));

    // Channel 15 never reaches iecDrive::write() on the bus either - a write
    // there IS a DOS command (IFD_EXEC is set only when m_channel == 15), so
    // PRINT#15,"I0" and "exec i0:" are the same thing.
    if (channel == 15)
    {
        if (data.size() > 255)
            data.resize(255);

        bool isError = false;
        printStatus(drive->consoleExecDos(data, &isError));
        return isError ? EXIT_FAILURE : EXIT_SUCCESS;
    }

    ESP32Console::cancel_begin();

    bool cancelled = false;
    size_t total = ESP32Console::dos_write_loop(
        reinterpret_cast<const uint8_t *>(data.data()), data.size(),
        [drive, channel](const uint8_t *buf, uint8_t len, bool eoi) {
            return drive->consoleWrite(channel, buf, len, eoi);
        },
        [] { return ESP32Console::cancel_requested(); },
        &cancelled);

    if (cancelled)
        Serial.printf("cancelled after %u of %u bytes\r\n",
                      (unsigned) total, (unsigned) data.size());
    else if (total < data.size())
        Serial.printf("%u of %u bytes accepted\r\n",
                      (unsigned) total, (unsigned) data.size());
    else
        Serial.printf("%u bytes\r\n", (unsigned) total);

    return reportStatus(drive);
}

static int listChannels(int argc, char **argv)
{
    iecDrive *drive = selectedDrive();
    if (drive == nullptr)
    {
        Serial.printf("No device selected. Run \"use {device id}\" first.\r\n");
        return EXIT_FAILURE;
    }

    std::vector<iecDrive::ChannelInfo> open_channels = drive->consoleChannels();
    unsigned reported = drive->getNumOpenChannels();

    if (open_channels.empty())
    {
        // A non-zero count with no rows means VDrive owns the channels; say so
        // rather than claiming the drive is idle.
        if (reported > 0)
            Serial.printf("%u channel(s) open, not listable (VDrive owns them).\r\n", reported);
        else
            Serial.printf("No open channels on device #%u.\r\n", (unsigned) drive->id());
        return EXIT_SUCCESS;
    }

    Serial.printf("CH        SIZE         POS  NAME\r\n");
    for (const auto &info : open_channels)
    {
        if (info.has_stream)
            Serial.printf("%2u  %10u  %10u  %s\r\n",
                          (unsigned) info.channel, (unsigned) info.size,
                          (unsigned) info.position, info.name.c_str());
        else
            // A directory listing is generated, not read, so it has no size.
            // Printing 0 would read as an empty file. Its position is real.
            Serial.printf("%2u  %10s  %10u  %s\r\n",
                          (unsigned) info.channel, "-",
                          (unsigned) info.position, info.name.c_str());
    }

    if (reported != open_channels.size())
        Serial.printf("(drive reports %u open, listed %u)\r\n",
                      reported, (unsigned) open_channels.size());

    return EXIT_SUCCESS;
}

static int closeChannel(int argc, char **argv)
{
    iecDrive *drive = selectedDrive();
    if (drive == nullptr)
    {
        Serial.printf("No device selected. Run \"use {device id}\" first.\r\n");
        return EXIT_FAILURE;
    }

    uint8_t before = drive->getNumOpenChannels();

    if (argc < 2)
    {
        // Sweep every channel: close() is a no-op on one that is not open, so
        // this needs no per-channel query.
        for (uint8_t channel = 0; channel <= 15; channel++)
            drive->consoleClose(channel);
    }
    else
    {
        uint8_t channel = 0;
        if (!parseChannel(argv[1], &channel))
        {
            Serial.printf("Usage: close [channel 0-15]   (no channel closes all)\r\n");
            return EXIT_FAILURE;
        }
        drive->consoleClose(channel);
    }

    Serial.printf("%u channel(s) closed, %u open\r\n",
                  (unsigned)(before - drive->getNumOpenChannels()),
                  (unsigned) drive->getNumOpenChannels());

    // A write error surfaces HERE - iecChannelHandlerFile's destructor maps
    // the stream's error onto the drive status when the channel is closed.
    return reportStatus(drive);
}


namespace ESP32Console::Commands
{
    const ConsoleCommand getIECCommand()
    {
        return ConsoleCommand("iec", &iec,
            "Show/control the IEC bus. Usage: iec [<id>|sleep|wake|exclusive [id]|scan [start] [end]|dir [id]|load [id] {file}|save [id] {file}|dump <id> [p<n>] {file}|write <id> [p<n>] {file}|copy <src> [p<n>] <dst> [p<n>]|fast <id> [{file}|write]|jiffy [id]|jiffy enable|jiffy disable|atn [ms]|state [reset]|region [count|file {folder} [rounds]]|protocol [add {file}|remove {name}]|send {text|0xXX}|progress [on|off]|reset]");
    }
    const ConsoleCommand getEnableCommand()
    {
        return ConsoleCommand("enable", &enable, "Enable virtual device");
    }
    const ConsoleCommand getDisableCommand()
    {
        return ConsoleCommand("disable", &disable, "Disable virtual device");
    }
    const ConsoleCommand getUseCommand()
    {
        return ConsoleCommand("use", &use,
            "Select the device the console drives. Usage: use [device id]  (0 = none)");
    }
    const ConsoleCommand getExecCommand()
    {
        return ConsoleCommand("exec", &execDos,
            "Send a DOS command to the selected device (type lowercase; write binary bytes as 0xNN, one 0x may carry a run). Usage: exec {DOS command}");
    }
    const ConsoleCommand getOpenCommand()
    {
        return ConsoleCommand("open", &openChannel,
            "Open a file on a channel of the selected device. Usage: open {channel 0-15} {filename}");
    }
    const ConsoleCommand getReadCommand()
    {
        return ConsoleCommand("read", &readChannel,
            "Read a channel of the selected device to end of file (ESC cancels). Usage: read {channel} [byte count]");
    }
    const ConsoleCommand getWriteCommand()
    {
        return ConsoleCommand("write", &writeChannel,
            "Write data to a channel of the selected device. Usage: write {channel} {data}");
    }
    const ConsoleCommand getChannelsCommand()
    {
        return ConsoleCommand("channels", &listChannels,
            "List the open channels on the selected device (number, size, position, name). Usage: channels");
    }
    const ConsoleCommand getCloseCommand()
    {
        return ConsoleCommand("close", &closeChannel,
            "Close a channel of the selected device, or all channels. Usage: close [channel]");
    }
}
