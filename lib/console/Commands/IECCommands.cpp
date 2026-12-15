#include "IECCommands.h"

#include "../../bus/iec/IECHost.h"
#include "../../bus/iec/iec.h"
#include "../Console.h"
#include "../Helpers/PWDHelpers.h"
#include "../../www/ws/activity.h"
#include "../../device/iec/meatloaf.h"
#include "../../config-ml/mlConfig.h"
#include "../console_cancel.h"
#include "../dos_encode.h"
#include "../dos_transfer.h"
#include "string_utils.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>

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

static void iecStatus()
{
    Serial.printf("IEC bus: %s\r\n", IEC.isEnabled() ? "enabled" : "disabled");

    if (IEC.m_numDevices == 0)
    {
        Serial.printf("No devices attached.\r\n");
        return;
    }

    Serial.printf("Attached devices:\r\n");
    for (uint8_t i = 0; i < IEC.m_numDevices; i++)
    {
        IECDevice *dev = IEC.m_devices[i];
        Serial.printf(" #%-2d: %-8s  %s\r\n",
                      dev->getDeviceNumber(),
                      deviceTypeLabel(dev->getDeviceNumber()),
                      dev->isActive() ? "active" : "inactive");
    }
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

    if (found == 0 && !truncated)
    {
        Serial.printf("No physical IEC devices discovered.\r\n");
        Serial.printf("Last host error: %s. Lines then: ATN%s CLK%s DATA%s\r\n",
                      host.lastError(),
                      (host.lastLevels() & 1) ? "[0]" : "[1]",
                      (host.lastLevels() & 2) ? "[0]" : "[1]",
                      (host.lastLevels() & 4) ? "[0]" : "[1]");
        Serial.printf("ATN ack %lu us. DATA trace 0x%02X (bit 0 = 300 us after ATN, then every 150 us; 1 = DATA low).\r\n",
                      (unsigned long)host.lastAtnAckUs(), host.lastDataTrace());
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
        if (host.lastProbeByTalk())
            Serial.printf("          found by the talker turn-around; it did not keep DATA low after LISTEN\r\n");
        // lastError() belongs to the last ID probed, not to this one, so only
        // show it when this device sent no status to print above.
        // "none" is what clearLastError() leaves behind: nothing to report.
        if (device.status[0] == '\0' ||
            (host.lastError()[0] != '\0' && strcmp(host.lastError(), "none") != 0))
            Serial.printf("          %s. Lines at the failure: ATN%s CLK%s DATA%s\r\n",
                          host.lastError(),
                          (host.lastLevels() & 1) ? "[0]" : "[1]",
                          (host.lastLevels() & 2) ? "[0]" : "[1]",
                          (host.lastLevels() & 4) ? "[0]" : "[1]");

        // After the error report above: detection runs its own transactions.
        if (device.kind == IEC_KIND_DRIVE)
            Serial.printf("          type[%s]\r\n", iecDriveName(host.detectDrive(devnr)));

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

    if (disabledAny)
    {
        // restoreActiveFromConfig() reads devices.iec.<id>.enabled back on every
        // bus RESET, so a disable that is not saved lasts only until the C64
        // resets.
        mlConfig.save();
        Serial.printf("Conflict fix saved to devices.json.\r\n");
    }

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

// One CBM block is always 256 bytes.
#define IEC_BLOCK_SIZE 256

// The direct-access channel for U1/U2. Any channel 2..14 works; the drive
// gives it a buffer of its own.
#define IEC_BLOCK_CHANNEL 2

// 1541 sectors per track: 21 up to track 17, then 19, 18 and 17. 683 blocks in
// all, which is exactly the 174848 bytes of a .D64 without error bytes.
static uint8_t iecSectorsPerTrack(uint16_t track)
{
    if (track <= 17) return 21;
    if (track <= 24) return 19;
    if (track <= 30) return 18;
    return 17;
}

// Resolve a console path to an MFSOwner URL, as "cp" does: a relative name is
// taken from the console's current path, a URL or an absolute path as written.
static std::string iecLocalPath(const char *arg)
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


// Send one block command to a drive that may still be busy. A 1541 retries a
// marginal sector for seconds while it holds DATA low, and then reports
// 00, OK; measured 2026-12-14, dumps stopped at block 239, 309 and 316 with
// "listener did not release DATA before the byte" and the status afterwards
// was 00, OK. Waiting is the only thing that helps: the command byte cannot be
// sent while the drive is inside that retry.
// A drive that is still reading a marginal sector holds DATA low, and the
// command byte cannot start until it lets go. Wait a moment and resend. Do NOT
// put a CR in front of the command: the drive answers 31 SYNTAX ERROR to it in
// a Jiffy session (it is accepted in a standard one).
static bool iecSendBlockCommand(IECHost &host, uint8_t devnr, const char *cmd)
{
    for (uint8_t i = 0; i < 3; i++)
    {
        if (host.sendCommandReopen(devnr, cmd))
            return true;
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
    return false;
}


// "iec dump {id} {file}": read every block with U1, from track 1 sector 0 on,
// into one file. A 1541 has the 683-block layout of a .D64, so the result is
// named .d64; any other drive stops where the 1541 layout ends.
static int iecDump(int argc, char **argv)
{
    uint8_t devnr = 0;
    if (!iecParseDevice(argc, argv, &devnr, 2)) return EXIT_FAILURE;

    if (argc < 4)
    {
        Serial.printf("Usage: iec dump [id] {file}\r\n");
        return EXIT_FAILURE;
    }

    const char *filename = argv[3];

    IECHost host(IEC);
    host.setTimeout(10000);   // a 256-byte block is about 100 ms at 400 bytes/s

    // A command write that stopped partway (the drive was busy) leaves its
    // bytes in the drive's command buffer, and every later command is appended
    // to them. OPEN 15 then CLOSE 15 clears that: CLOSE 15 discards every open
    // file, so it also drops the half-read command (nothing is open yet).
    host.resetStatusChannel(devnr);

    // The status string names the drive model. The 1541 is the one whose
    // layout is the .D64 container.
    char status[64] = { 0 };
    host.sendCommand(devnr, "UI");
    if (host.readStatus(devnr, status, sizeof(status)) == 0)
    {
        Serial.printf("FAIL: the drive did not answer: %s\r\n", host.lastError());
        return EXIT_FAILURE;
    }
    bool is1541 = strstr(status, "1541") != nullptr;

    std::string url = iecLocalPath(filename);
    if (iecBaseName(url.c_str()).find('.') == std::string::npos)
        url += is1541 ? ".d64" : ".bin";

    std::unique_ptr<MFile> dst(MFSOwner::File(url, true));
    auto out = dst ? dst->getSourceStream(std::ios_base::out) : nullptr;
    if (!out || !out->isOpen())
    {
        Serial.printf("FAIL: cannot create '%s'\r\n", url.c_str());
        return EXIT_FAILURE;
    }

    Serial.printf("dump #%u (%s) to \"%s\":\r\n", (unsigned) devnr, status, url.c_str());

    // A direct-access channel: OPEN 2,"#" gives the drive the block buffer
    // that U1 fills and that TALK hands back.
    if (!host.openForRead(devnr, IEC_BLOCK_CHANNEL, "#"))
    {
        Serial.printf("FAIL: cannot open the block channel: %s\r\n", host.lastError());
        out->close();
        return EXIT_FAILURE;
    }
    Serial.printf("  protocol: %s\r\n",
                  host.lastWriteUsedJiffy() ? "JiffyDOS" : "standard");

    // Channel 15 is already open from the UI command and stays open for the
    // whole dump: every U1 below is sent as PRINT#15 (LISTEN + REOPEN 15),
    // which takes no new buffer on the drive. CLOSE 15 must never be sent
    // inside the loop -- on a 1541 it closes ALL open files (ROM $DAD4), and
    // that includes the block channel 2.
    //
    // The drive can still be settling the new channel; a U1 that arrives in
    // that window is not answered (measured 2026-12-14: "no status").
    vTaskDelay(pdMS_TO_TICKS(500));

    uint8_t block[IEC_BLOCK_SIZE];
    uint32_t blocks = 0;
    bool ok = true;
    bool shortStop = false;
    char reason[96] = { 0 };

    for (uint16_t track = 1; track <= 35 && ok; track++)
    {
        uint8_t sectors = iecSectorsPerTrack(track);
        for (uint8_t sector = 0; sector < sectors; sector++)
        {
            char cmd[32];
            snprintf(cmd, sizeof(cmd), "U1 %u 0 %u %u", (unsigned) IEC_BLOCK_CHANNEL,
                     (unsigned) track, (unsigned) sector);

            if (!iecSendBlockCommand(host, devnr, cmd))
            {
                snprintf(reason, sizeof(reason), "U1 %u/%u failed: %s",
                         (unsigned) track, (unsigned) sector, host.lastError());
                ok = false;
                break;
            }
            if (blocks == 0)
                Serial.printf("  block command: %s\r\n",
                              host.lastWriteUsedJiffy() ? "JiffyDOS" : "standard");

            // OpenCBM's standard transfer reads the U1 status, then resets
            // the block buffer pointer with B-P before the TALK read. U1 is
            // "block read without changing buffer pointer" (1541 ROM $CD5F),
            // so without B-P the next read starts where the last one ended
            // and returns 0 bytes (measured 2026-12-14: dumps stopped after
            // 6-316 blocks with a short block and a 00, OK status).
            char blockStatus[64] = { 0 };
            host.readStatus(devnr, blockStatus, sizeof(blockStatus));
            if (blockStatus[0] && strncmp(blockStatus, "00", 2) != 0)
                Serial.printf("  U1 %u/%u status: %s\r\n",
                              (unsigned) track, (unsigned) sector, blockStatus);
            if (!iecSendBlockCommand(host, devnr, "B-P 2 0"))
            {
                snprintf(reason, sizeof(reason), "B-P %u/%u failed: %s",
                         (unsigned) track, (unsigned) sector, host.lastError());
                ok = false;
                break;
            }

            // The status above is the U1 result; a sector the drive could not
            // read leaves an error line on the channel instead of 256 bytes,
            // so a short read below also names the problem. Do not read the
            // status AFTER the block read: a TALK 15 that follows a JiffyDOS
            // block read is refused now and then (measured 2026-12-14), while
            // the TALK 2 that reads the block never is.
            bool eoi = false;
            uint16_t n = host.readChannel(devnr, IEC_BLOCK_CHANNEL, block,
                                          IEC_BLOCK_SIZE, eoi);

            // One more try of the whole block: the drive can still have been
            // busy with the first U1, which leaves nothing to read. A short
            // block also leaves channel 2 without a talker now and then
            // (measured 2026-12-14 at block 294 and 295), so the recovery
            // closes channel 15 (which closes every file) and opens both
            // channels again before the U1 is repeated.
            if (n != IEC_BLOCK_SIZE)
            {
                // The U1 status is above; do not TALK 15 right after the block
                // read, which a JiffyDOS drive refuses now and then.
                Serial.printf("\r\n  short %u/%u (%u bytes) status: %s\r\n",
                              (unsigned) track, (unsigned) sector, (unsigned) n,
                              blockStatus[0] ? blockStatus : "no status");

                // Retry the whole recovery: the drive can stay busy with the
                // sector it was reading for several seconds, and a reset that
                // arrives in that window is ignored.
                for (uint8_t attempt = 0; attempt < 3 && n != IEC_BLOCK_SIZE; attempt++)
                {
                    vTaskDelay(pdMS_TO_TICKS(1000));
                    host.resetStatusChannel(devnr);
                    bool reopened = host.openCommandChannel(devnr) &&
                                    host.openForRead(devnr, IEC_BLOCK_CHANNEL, "#");
                    vTaskDelay(pdMS_TO_TICKS(1000));
                    if (!reopened || !iecSendBlockCommand(host, devnr, cmd))
                        continue;
                    char recoveredStatus[64] = { 0 };
                    host.readStatus(devnr, recoveredStatus, sizeof(recoveredStatus));
                    if (recoveredStatus[0] && strncmp(recoveredStatus, "00", 2) != 0)
                        Serial.printf("  U1 %u/%u status: %s\r\n",
                                      (unsigned) track, (unsigned) sector, recoveredStatus);
                    if (!iecSendBlockCommand(host, devnr, "B-P 2 0"))
                        continue;
                    eoi = false;
                    n = host.readChannel(devnr, IEC_BLOCK_CHANNEL, block,
                                         IEC_BLOCK_SIZE, eoi);
                }
            }

            if (n != IEC_BLOCK_SIZE)
            {
                char why[64] = { 0 };
                host.readStatus(devnr, why, sizeof(why));
                snprintf(reason, sizeof(reason),
                         "block %u/%u short (%u bytes, eoi %u, %s)%s%.40s",
                         (unsigned) track, (unsigned) sector, (unsigned) n,
                         eoi ? 1u : 0u, host.lastError(), why[0] ? ": " : "", why);
                shortStop = true;
                ok = false;
                break;
            }

            if (out->write(block, IEC_BLOCK_SIZE) != IEC_BLOCK_SIZE)
            {
                snprintf(reason, sizeof(reason), "write failed after %lu blocks",
                         (unsigned long) blocks);
                ok = false;
                break;
            }

            blocks++;
            if ((blocks % 64) == 0)
                Serial.printf("\r  %lu blocks", (unsigned long) blocks);

            if (ESP32Console::cancel_requested())
            {
                snprintf(reason, sizeof(reason), "cancelled after %lu blocks",
                         (unsigned long) blocks);
                ok = false;
                break;
            }
        }
    }

    host.closeChannel(devnr, IEC_BLOCK_CHANNEL);
    host.closeChannel(devnr, IEC_CHANNEL_CMD);
    out->close();

    if (blocks >= 64) Serial.printf("\r\n");

    // A drive that is not a 1541 runs out of the 1541 track list; that is the
    // end of what this dump addresses, not a failure.
    bool pass = ok || (!is1541 && shortStop && blocks > 0);

    if (!pass)
        dst->remove();
    else if (!is1541)
        Serial.printf("  not a 1541: %lu raw 256-byte blocks\r\n", (unsigned long) blocks);

    Serial.printf("%s: %lu blocks (%lu bytes)%s%s\r\n",
                  pass ? "PASS" : "FAIL",
                  (unsigned long) blocks, (unsigned long)(blocks * IEC_BLOCK_SIZE),
                  reason[0] ? " -- " : "", reason);
    return pass ? EXIT_SUCCESS : EXIT_FAILURE;
}


// "iec write {id} {file}": put every 256-byte block of a local file back on the
// drive with U2, from track 1 sector 0 on. The file must be a whole number of
// blocks; a .D64 is 683 of them.
static int iecWrite(int argc, char **argv)
{
    uint8_t devnr = 0;
    if (!iecParseDevice(argc, argv, &devnr, 2)) return EXIT_FAILURE;

    if (argc < 4)
    {
        Serial.printf("Usage: iec write [id] {file}\r\n");
        return EXIT_FAILURE;
    }

    const char *filename = argv[3];
    std::unique_ptr<MFile> src(ESP32Console::resolveConsolePath(filename));
    if (src == nullptr || !src->exists() || src->isDirectory())
    {
        Serial.printf("write: cannot read '%s'\r\n", filename);
        return EXIT_FAILURE;
    }

    auto in = src->getSourceStream(std::ios_base::in);
    if (!in || !in->isOpen())
    {
        Serial.printf("write: cannot open '%s'\r\n", filename);
        return EXIT_FAILURE;
    }

    uint32_t size = in->size();
    if (size == 0 || (size % IEC_BLOCK_SIZE) != 0)
    {
        Serial.printf("write: '%s' must be a whole number of %u-byte blocks\r\n",
                      filename, (unsigned) IEC_BLOCK_SIZE);
        return EXIT_FAILURE;
    }

    uint32_t totalBlocks = size / IEC_BLOCK_SIZE;
    if (totalBlocks > 683)
    {
        Serial.printf("write: '%s' is %lu blocks; the 1541 has 683\r\n",
                      filename, (unsigned long) totalBlocks);
        return EXIT_FAILURE;
    }

    Serial.printf("write \"%s\" to #%u (%lu blocks):\r\n",
                  filename, (unsigned) devnr, (unsigned long) totalBlocks);

    IECHost host(IEC);
    host.setTimeout(20000);

    // Clear any partial command left by an earlier run; see iecDump(). This
    // must come BEFORE the block channel is opened: CLOSE 15 closes every
    // open file, so doing it after the OPEN of channel 2 would close that too.
    host.resetStatusChannel(devnr);

    if (!host.openForWrite(devnr, IEC_BLOCK_CHANNEL, "#"))
    {
        Serial.printf("FAIL: cannot open the block channel: %s\r\n", host.lastError());
        return EXIT_FAILURE;
    }
    Serial.printf("  protocol: %s\r\n",
                  host.lastWriteUsedJiffy() ? "JiffyDOS" : "standard");

    // One OPEN of the command channel for the whole write; each U2 below is
    // PRINT#15 (LISTEN + REOPEN 15). See iecDump() for why 15 stays open.
    if (!host.openCommandChannel(devnr))
    {
        Serial.printf("FAIL: cannot open the command channel: %s\r\n", host.lastError());
        return EXIT_FAILURE;
    }

    uint8_t block[IEC_BLOCK_SIZE];
    uint32_t blocks = 0;
    uint16_t track = 1;
    uint8_t sector = 0;
    bool ok = true;
    char reason[96] = { 0 };

    while (ok && blocks < totalBlocks)
    {
        if (in->read(block, IEC_BLOCK_SIZE) != IEC_BLOCK_SIZE)
        {
            snprintf(reason, sizeof(reason), "short read at block %lu",
                     (unsigned long) blocks);
            ok = false;
            break;
        }

        // No EOI on the last byte: PRINT#2 does not flag one either, and the
        // block is complete at 256 bytes.
        if (!host.writeChannel(devnr, IEC_BLOCK_CHANNEL, block, IEC_BLOCK_SIZE, false))
        {
            snprintf(reason, sizeof(reason), "block write %u/%u failed: %s",
                     (unsigned) track, (unsigned) sector, host.lastError());
            ok = false;
            break;
        }

        char cmd[32];
        snprintf(cmd, sizeof(cmd), "U2 %u 0 %u %u", (unsigned) IEC_BLOCK_CHANNEL,
                 (unsigned) track, (unsigned) sector);
        if (!host.sendCommandReopen(devnr, cmd))
        {
            snprintf(reason, sizeof(reason), "U2 %u/%u failed: %s",
                     (unsigned) track, (unsigned) sector, host.lastError());
            ok = false;
            break;
        }

        // A sector write takes about 20 ms; a status read during it gets no
        // answer.
        vTaskDelay(pdMS_TO_TICKS(100));

        char status[64] = { 0 };
        if (host.readStatus(devnr, status, sizeof(status)) == 0 || !iecIsOkStatus(status))
        {
            snprintf(reason, sizeof(reason), "U2 %u/%u: %s",
                     (unsigned) track, (unsigned) sector, status[0] ? status : "no status");
            ok = false;
            break;
        }

        blocks++;
        sector++;
        if (sector >= iecSectorsPerTrack(track))
        {
            sector = 0;
            track++;
        }

        if ((blocks % 64) == 0)
            Serial.printf("\r  %lu blocks", (unsigned long) blocks);

        if (ESP32Console::cancel_requested())
        {
            snprintf(reason, sizeof(reason), "cancelled after %lu blocks",
                     (unsigned long) blocks);
            ok = false;
            break;
        }
    }

    host.closeChannel(devnr, IEC_BLOCK_CHANNEL);
    host.closeChannel(devnr, IEC_CHANNEL_CMD);

    if (blocks >= 64) Serial.printf("\r\n");

    Serial.printf("%s: %lu of %lu blocks written%s%s\r\n",
                  ok ? "PASS" : "FAIL",
                  (unsigned long) blocks, (unsigned long) totalBlocks,
                  reason[0] ? " -- " : "", reason);
    return ok ? EXIT_SUCCESS : EXIT_FAILURE;
}


static int iec(int argc, char **argv)
{
    if (argc < 2)
    {
        iecStatus();
        return EXIT_SUCCESS;
    }

    if (strcmp(argv[1], "sleep") == 0)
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
        return iecDump(argc, argv);
    }
    else if (strcmp(argv[1], "write") == 0)
    {
        return iecWrite(argc, argv);
    }
    else if (strcmp(argv[1], "atn") == 0)
    {
        return iecAtnTest(argc, argv);
    }
    else if (strcmp(argv[1], "state") == 0)
    {
        // "iec state reset" zeroes the counters before it prints them
        if (argc > 2 && strcmp(argv[2], "reset") == 0)
            IEC.debugReset();

        char buf[256];
        IEC.debugState(buf, sizeof(buf));
        Serial.printf("%s\r\n", buf);
        Serial.printf("hand[last %lu us, delay %lu us, max %lu us, %lu of %lu over 60 us]\r\n",
                      (unsigned long)IEC.handLastUs(), (unsigned long)IEC.handDelayUs(),
                      (unsigned long)IEC.handMaxUs(), (unsigned long)IEC.handSlow(),
                      (unsigned long)IEC.handCount());
        const auto &js = IEC.jiffyStats();
        Serial.printf("jiffy[rx %lu, tx %lu, rx anchor miss %lu, tx no ack %lu]\r\n",
                      (unsigned long)js.rxBytes, (unsigned long)js.txBytes,
                      (unsigned long)js.rxAnchorMiss, (unsigned long)js.txNoAck);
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

    Serial.printf("Usage: iec [sleep|wake [id]|scan [start] [end]|dir [id]|load [id] {file}|save [id] {file}|dump [id] {file}|write [id] {file}|jiffy [id]|jiffy enable|jiffy disable|atn [ms]|state [reset]|reset]\r\n");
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

    ESP32Console::cancel_begin();

    // EOI ends the read as it ends an INPUT#: a REL channel raises it on each
    // record's last byte and would otherwise run on into the next record.
    bool cancelled = false;
    bool ended = false;
    size_t total = ESP32Console::dos_read_loop(
        limit,
        [drive, channel, &ended](uint8_t *buf, uint8_t len) -> uint8_t {
            if (ended)
                return 0;
            bool eoi = false;
            uint8_t n = drive->consoleRead(channel, buf, len, &eoi);
            ended = eoi;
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
            "Show/control the IEC bus. Usage: iec [sleep|wake|exclusive [id]|scan [start] [end]|dir [id]|load [id] {file}|save [id] {file}|dump [id] {file}|write [id] {file}|jiffy [id]|jiffy enable|jiffy disable|atn [ms]|state|reset]");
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
