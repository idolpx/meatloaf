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

#include "IECBusCommands.h"

#include "../../bus/iec/IECDevice.h"
#include "../../bus/iec/IECHost.h"
#include "../dos_encode.h"

#include <cstdlib>
#include <cstring>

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

// Rejoin the tokens the console split on whitespace.  Runs of whitespace
// collapse to one space, because that is all the splitter leaves behind -- put
// the text in quotes when the exact spacing matters.
std::string joinArgs(int argc, char **argv, int from)
{
    std::string line;
    for (int i = from; i < argc; i++)
    {
        if (i > from) line += ' ';
        line += argv[i];
    }
    return line;
}

bool iecParseScanRange(int argc, char **argv, uint8_t &first, uint8_t &last, const char *&error)
{
    first = IEC_DEV_PRINTER_MIN;
    last = IEC_DEV_MAX;

    if (argc >= 3)
    {
        int value = atoi(argv[2]);
        if (value < 0 || value > 30)
        {
            error = "Invalid start device ID. Must be 0-30.";
            return false;
        }
        first = static_cast<uint8_t>(value);
    }

    if (argc >= 4)
    {
        int value = atoi(argv[3]);
        if (value < 0 || value > 30)
        {
            error = "Invalid end device ID. Must be 0-30.";
            return false;
        }
        last = static_cast<uint8_t>(value);
    }

    if (first > last)
    {
        error = "Invalid range: start device ID must be <= end device ID.";
        return false;
    }

    return true;
}

static void printFailure(IecPrint print, const IECDeviceInfo &device)
{
    print("          %s. Lines at the failure: ATN%s CLK%s DATA%s\r\n",
          device.error,
          (device.errorLevels & 1) ? "[0]" : "[1]",
          (device.errorLevels & 2) ? "[0]" : "[1]",
          (device.errorLevels & 4) ? "[0]" : "[1]");
}

// A drive that hangs, or a computer that began to use the bus. Nobody knows, so
// it is only shown: what is stored for the ID stays, and so does a virtual device.
static void printAnsweredOnce(IecPrint print, const IECHost &host)
{
    for (const auto &entry : host.getDevices())
    {
        if (!entry.second.answeredOnce)
            continue;
        print(" #%-2d: answered once, then not again\r\n", entry.first);
        printFailure(print, entry.second);
    }
}

int iecScan(IECBusHandler &bus, IecScanStore &store, IecPrint print, int argc, char **argv)
{
    uint8_t first, last;
    const char *error;
    if (!iecParseScanRange(argc, argv, first, last, error))
    {
        print("%s\r\n", error);
        return EXIT_FAILURE;
    }

    print("Scanning IEC devices in range %u-%u ...\r\n", first, last);

    IECHost host(bus);
    bool truncated = false;
    int found = host.scanBus(first, last, &truncated);

    if (found == IECHost::SCAN_REFUSED)
    {
        // Nothing is known, so what an earlier scan stored still counts.
        print("The scan was not run: %s. Lines: ATN%s CLK%s DATA%s\r\n",
              host.lastError(),
              (host.lastLevels() & 1) ? "[0]" : "[1]",
              (host.lastLevels() & 2) ? "[0]" : "[1]",
              (host.lastLevels() & 4) ? "[0]" : "[1]");
        printAnsweredOnce(print, host);
        return EXIT_FAILURE;
    }

    if (found < 0)
    {
        print("IEC bus not connected (RESET line is low) -- aborting scan.\r\n");
        return EXIT_FAILURE;
    }

    // Forget what an earlier scan found in this range; record what this one finds.
    // An ID that a scan cut short did not reach has no entry, and keeps its record.
    for (uint8_t devnr = first; devnr <= last && devnr <= 30; devnr++)
    {
        auto it = host.getDevices().find(devnr);
        if (it != host.getDevices().end() && !it->second.answeredOnce)
            store.forgetPhysical(devnr);
    }

    if (found == 0 && !truncated)
    {
        print("No physical IEC devices discovered.\r\n");
        printAnsweredOnce(print, host);
        print("Last host error: %s. Lines then: ATN%s CLK%s DATA%s\r\n",
              host.lastError(),
              (host.lastLevels() & 1) ? "[0]" : "[1]",
              (host.lastLevels() & 2) ? "[0]" : "[1]",
              (host.lastLevels() & 4) ? "[0]" : "[1]");
        print("ATN ack %lu us. DATA trace 0x%02X (bit 0 = 300 us after ATN, then every 150 us; 1 = DATA low).\r\n",
              (unsigned long)host.lastAtnAckUs(), host.lastDataTrace());
        store.save();    // drops devices an earlier scan found here
        return EXIT_SUCCESS;
    }

    // scanBus() leaves an entry for every ID that it probed, whether or not
    // anything responded, so only entries with present==true are real.
    if (found > 0)
        print("Discovered %d physical IEC device(s):\r\n", found);

    bool disabledAny = false;
    for (const auto &entry : host.getDevices())
    {
        if (!entry.second.present)
            continue;

        uint8_t devnr = entry.first;
        const auto &device = entry.second;
        print(" #%-2d:  %-8s %s\r\n", devnr, deviceKindLabel(device.kind), device.status);
        // The device's own failure, recorded by scanBus(). host.lastError()
        // would be the last ID probed, usually an empty one. How it was found
        // only matters next to a failure: many drives (a JiffyDOS 1541, a
        // 1571) never hold DATA after LISTEN and are found by TALK as normal.
        if (device.error[0] != '\0' && device.byTalk)
            print("          found by the talker turn-around; it did not keep DATA low after LISTEN\r\n");
        if (device.error[0] != '\0')
            printFailure(print, device);

        // After the error report above: detection runs its own transactions.
        const char *type = "";
        if (device.kind == IEC_KIND_DRIVE)
        {
            type = iecDriveName(host.detectDrive(devnr));
            print("          type[%s]\r\n", type);
        }
        if (devnr <= 30)
            store.recordPhysical(devnr, deviceKindLabel(device.kind), type);

        // Only disable a virtual device if a physical device with the same ID
        // actually responded on the wire.
        IECDevice *virt = bus.findDevice(devnr);
        if (virt != nullptr && virt->isActive())
        {
            virt->setActive(false);
            store.recordVirtualDisabled(devnr);
            print(" #%-2d: disabled conflicting virtual %s device\r\n", devnr, store.virtualTypeLabel(devnr));
            disabledAny = true;
        }
    }

    printAnsweredOnce(print, host);

    // The physical devices found, and any virtual device disabled for them:
    // restoreActiveFromConfig() reads devices.iec.<id>.enabled back on every
    // bus RESET, so a disable that is not saved lasts only until the C64
    // resets. save() writes only when something changed.
    const bool saved = store.save();
    if (disabledAny && saved)
        print("Conflict fix saved to devices.json.\r\n");

    if (truncated)
    {
        print("Scan stopped early: the bus became busy. Results are partial.\r\n");
        return EXIT_FAILURE;
    }

    return EXIT_SUCCESS;
}

int iecState(IECBusHandler &bus, IecPrint print, int argc, char **argv)
{
    // "iec state reset" zeroes the counters before it prints them
    if (argc > 2 && strcmp(argv[2], "reset") == 0)
    {
        bus.debugReset();
        bus.region().resetStats();
    }

    char buf[256];
    bus.debugState(buf, sizeof(buf));
    print("%s\r\n", buf);
    print("hand[last %lu us, delay %lu us, max %lu us, %lu of %lu over 60 us]\r\n",
          (unsigned long)bus.handLastUs(), (unsigned long)bus.handDelayUs(),
          (unsigned long)bus.handMaxUs(), (unsigned long)bus.handSlow(),
          (unsigned long)bus.handCount());
    const auto &js = bus.jiffyStats();
    print("jiffy[rx %lu, tx %lu, rx anchor miss %lu, tx no ack %lu, rx late %lu, tx late %lu] standard tx late %lu\r\n",
          (unsigned long)js.rxBytes, (unsigned long)js.txBytes,
          (unsigned long)js.rxAnchorMiss, (unsigned long)js.txNoAck,
          (unsigned long)js.rxLate, (unsigned long)js.txLate,
          (unsigned long)js.stdTxLate);
    if (IECRegion::swaps())
    {
        static const char *const names[] = { "none", "standard", "jiffydos", "host" };
        const auto &rs = bus.region().stats();
        print("region[%s, %lu loads, last %lu us, worst %lu us]\r\n",
              names[(uint8_t)bus.region().current()], (unsigned long)rs.loads,
              (unsigned long)rs.lastUs, (unsigned long)rs.worstUs);
    }
    else
        print("region[resident]\r\n");
    return EXIT_SUCCESS;
}

int iecSend(IECBusHandler &bus, IecPrint print, int argc, char **argv)
{
    // Send bytes to the computer as SRQ pulses (IECSrqTx.h). Text is
    // PETSCII-encoded as "exec" does (type it lowercase); 0x.. runs are
    // raw bytes.
    if (argc < 3)
    {
        print("Usage: iec send {text or 0xXX bytes}\r\n");
        return EXIT_FAILURE;
    }
    std::string data = ESP32Console::encodeDosCommand(joinArgs(argc, argv, 2));
    for (size_t i = 0; i < data.size(); i++)
    {
        if (!bus.sendSRQByte((uint8_t) data[i]))
        {
            print("FAIL: could not queue byte %u (no SRQ output, or queue full)\r\n", (unsigned) i);
            return EXIT_FAILURE;
        }
    }
    print("queued %u byte(s)\r\n", (unsigned) data.size());
    return EXIT_SUCCESS;
}
