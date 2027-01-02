// The bus commands shared by the firmware's console and the VICE library
// ("iec scan", "iec state", "iec send"), run against the real
// IECBusCommands.cpp. The bus itself is faked: only the bodies of the
// IECHost/IECBusHandler/IECDevice members these commands call are here, the
// declarations are the real ones.

#include <unity.h>

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>

#include "../../../lib/console/Commands/IECBusCommands.cpp"

// ---------------------------------------------------------------------------
// The fake bus
// ---------------------------------------------------------------------------

static std::string out;                 // printed text and store calls, in order
static std::map<uint8_t, IECDeviceInfo> onBus;
static int  scanResult;
static bool scanTruncated;
static IECDevice *virtualDevice;
static int  queueRoom;                  // bytes sendSRQByte() still takes
static std::string queued;
static bool storeSaves;

static void print(const char *format, ...)
{
    char buf[1024];
    va_list args;
    va_start(args, format);
    vsnprintf(buf, sizeof(buf), format, args);
    va_end(args);
    out += buf;
}

IECDevice::IECDevice(uint8_t devnr) : m_isActive(true), m_devnr(devnr) {}
uint8_t IECDevice::write(uint8_t *, uint8_t, bool) { return 0; }
uint8_t IECDevice::read(uint8_t *, uint8_t) { return 0; }

bool IECRegion::swaps() { return false; }

IECBusHandler::IECBusHandler(uint8_t, uint8_t, uint8_t, uint8_t, uint8_t, uint8_t) {}
IECDevice *IECBusHandler::findDevice(uint8_t devnr, bool)
{
    return virtualDevice != nullptr && devnr == 8 ? virtualDevice : nullptr;
}
void IECBusHandler::debugState(char *buf, int len) { snprintf(buf, len, "the state"); }
void IECBusHandler::debugReset() { out += "{reset}"; }
void IECBusHandler::fail(const char *why)
{
    m_lastError = why;
    m_lastLevels = 2;       // CLK low
}
bool IECBusHandler::sendSRQByte(uint8_t data)
{
    if (queueRoom == 0) return false;
    queueRoom--;
    queued += (char) data;
    return true;
}

IECHost::IECHost(IECBusHandler &bus) : m_bus(bus) {}
int IECHost::scanBus(uint8_t first, uint8_t last, bool *truncated)
{
    // The real one has an entry for every number that it probed.
    m_devices = onBus;
    if (!scanTruncated && scanResult != SCAN_REFUSED)
        for (uint8_t devnr = first; devnr <= last; devnr++)
            m_devices.insert({devnr, IECDeviceInfo{}});
    *truncated = scanTruncated;
    if (scanResult == SCAN_REFUSED) m_bus.fail("the bus is not idle (CLK is held low)");
    return scanResult;
}
IECDriveType IECHost::detectDrive(uint8_t) { return IEC_DRV_1571; }
const char *iecDriveName(IECDriveType) { return "1571"; }

std::string ESP32Console::encodeDosCommand(const std::string &text) { return "<" + text + ">"; }

struct FakeStore : IecScanStore
{
    void forgetPhysical(uint8_t devnr) override { out += "{forget " + std::to_string(devnr) + "}"; }
    void recordPhysical(uint8_t devnr, const char *kind, const char *type) override
    {
        out += "{physical " + std::to_string(devnr) + " " + kind + " " + type + "}";
    }
    void recordVirtualDisabled(uint8_t devnr) override { out += "{disabled " + std::to_string(devnr) + "}"; }
    const char *virtualTypeLabel(uint8_t) override { return "drive"; }
    bool save() override { out += "{save}"; return storeSaves; }
};

static IECBusHandler &bus()
{
    static IECBusHandler b(0xFF, 0xFF, 0xFF);
    return b;
}

static int scan(const char *first = nullptr, const char *last = nullptr)
{
    FakeStore store;
    const char *argv[] = {"iec", "scan", first, last};
    return iecScan(bus(), store, print, last ? 4 : first ? 3 : 2, (char **) argv);
}

static IECDeviceInfo device(uint8_t kind, const char *status)
{
    IECDeviceInfo info = {};
    info.present = true;
    info.kind = kind;
    strcpy(info.status, status);
    return info;
}

void setUp()
{
    out.clear();
    onBus.clear();
    queued.clear();
    scanResult = 0;
    scanTruncated = false;
    virtualDevice = nullptr;
    queueRoom = 100;
    storeSaves = true;
}
void tearDown() {}

// ---------------------------------------------------------------------------
// iecParseScanRange
// ---------------------------------------------------------------------------

static bool parse(int argc, const char *first, const char *last,
                  uint8_t &from, uint8_t &to, const char *&error)
{
    const char *argv[] = {"iec", "scan", first, last};
    error = nullptr;
    return iecParseScanRange(argc, (char **) argv, from, to, error);
}

static void test_scan_range_defaults_to_4_to_30()
{
    uint8_t first = 0, last = 0;
    const char *error;
    TEST_ASSERT_TRUE(parse(2, nullptr, nullptr, first, last, error));
    TEST_ASSERT_EQUAL_UINT8(4, first);
    TEST_ASSERT_EQUAL_UINT8(30, last);
}

static void test_scan_range_takes_both_numbers()
{
    uint8_t first = 0, last = 0;
    const char *error;
    TEST_ASSERT_TRUE(parse(4, "8", "11", first, last, error));
    TEST_ASSERT_EQUAL_UINT8(8, first);
    TEST_ASSERT_EQUAL_UINT8(11, last);
}

static void test_scan_range_refuses_bad_numbers()
{
    uint8_t first = 0, last = 0;
    const char *error;
    TEST_ASSERT_FALSE(parse(3, "31", nullptr, first, last, error));
    TEST_ASSERT_EQUAL_STRING("Invalid start device ID. Must be 0-30.", error);
    TEST_ASSERT_FALSE(parse(4, "8", "31", first, last, error));
    TEST_ASSERT_EQUAL_STRING("Invalid end device ID. Must be 0-30.", error);
    TEST_ASSERT_FALSE(parse(4, "9", "8", first, last, error));
    TEST_ASSERT_EQUAL_STRING("Invalid range: start device ID must be <= end device ID.", error);
}

// ---------------------------------------------------------------------------
// The commands: text, order and return codes
// ---------------------------------------------------------------------------

static void test_scan_reports_a_bad_range()
{
    TEST_ASSERT_EQUAL(EXIT_FAILURE, scan("9", "8"));
    TEST_ASSERT_EQUAL_STRING("Invalid range: start device ID must be <= end device ID.\r\n", out.c_str());
}

static void test_scan_without_a_bus_keeps_what_is_stored()
{
    scanResult = -1;
    TEST_ASSERT_EQUAL(EXIT_FAILURE, scan("8", "9"));
    TEST_ASSERT_EQUAL_STRING("Scanning IEC devices in range 8-9 ...\r\n"
                             "IEC bus not connected (RESET line is low) -- aborting scan.\r\n", out.c_str());
}

static void test_scan_that_was_refused_keeps_what_is_stored()
{
    scanResult = IECHost::SCAN_REFUSED;
    TEST_ASSERT_EQUAL(EXIT_FAILURE, scan("8", "9"));
    TEST_ASSERT_EQUAL_STRING("Scanning IEC devices in range 8-9 ...\r\n"
                             "The scan was not run: the bus is not idle (CLK is held low). "
                             "Lines: ATN[1] CLK[0] DATA[1]\r\n", out.c_str());
}

static void test_scan_that_found_nothing_forgets_what_is_stored()
{
    TEST_ASSERT_EQUAL(EXIT_SUCCESS, scan("8", "9"));
    TEST_ASSERT_NOT_NULL(strstr(out.c_str(), "{forget 8}{forget 9}No physical IEC devices discovered.\r\n"));
    TEST_ASSERT_NOT_NULL(strstr(out.c_str(), "{save}"));
}

static void test_scan_records_devices_and_disables_the_virtual_one()
{
    IECDevice virt(8);
    virtualDevice = &virt;
    scanResult = 2;
    onBus[4] = device(IEC_KIND_PRINTER, "");
    onBus[5] = {};
    onBus[8] = device(IEC_KIND_DRIVE, "73,CBM DOS");

    TEST_ASSERT_EQUAL(EXIT_SUCCESS, scan("8", "9"));
    TEST_ASSERT_EQUAL_STRING("Scanning IEC devices in range 8-9 ...\r\n"
                             "{forget 8}{forget 9}"
                             "Discovered 2 physical IEC device(s):\r\n"
                             " #4 :  printer  \r\n"
                             "{physical 4 printer }"
                             " #8 :  drive    73,CBM DOS\r\n"
                             "          type[1571]\r\n"
                             "{physical 8 drive 1571}"
                             "{disabled 8}"
                             " #8 : disabled conflicting virtual drive device\r\n"
                             "{save}"
                             "Conflict fix saved to devices.json.\r\n", out.c_str());
    TEST_ASSERT_FALSE(virt.isActive());
}

static void test_scan_does_not_claim_to_save()
{
    IECDevice virt(8);
    virtualDevice = &virt;
    scanResult = 1;
    onBus[8] = device(IEC_KIND_DRIVE, "73,CBM DOS");
    storeSaves = false;

    TEST_ASSERT_EQUAL(EXIT_SUCCESS, scan("8", "8"));
    TEST_ASSERT_NOT_NULL(strstr(out.c_str(), "#8 : disabled conflicting virtual drive device"));
    TEST_ASSERT_NULL(strstr(out.c_str(), "saved"));
}

static void test_scan_cut_short_keeps_what_it_did_not_probe()
{
    scanTruncated = true;
    scanResult = 1;
    onBus[8] = {};
    onBus[9] = device(IEC_KIND_PRINTER, "");
    TEST_ASSERT_EQUAL(EXIT_FAILURE, scan("8", "11"));
    TEST_ASSERT_EQUAL_STRING("Scanning IEC devices in range 8-11 ...\r\n"
                             "{forget 8}{forget 9}"
                             "Discovered 1 physical IEC device(s):\r\n"
                             " #9 :  printer  \r\n"
                             "{physical 9 printer }"
                             "{save}"
                             "Scan stopped early: the bus became busy. Results are partial.\r\n", out.c_str());
}

// A drive that hangs, or the computer that began to use the bus: nobody knows.
static IECDeviceInfo answeredOnce()
{
    IECDeviceInfo info = {};
    info.answeredOnce = true;
    strcpy(info.error, "no status");
    info.errorLevels = 4;
    return info;
}

static void test_answered_once_changes_nothing()
{
    IECDevice virt(8);
    virtualDevice = &virt;
    scanResult = 1;
    onBus[8] = answeredOnce();
    onBus[9] = device(IEC_KIND_PRINTER, "");

    TEST_ASSERT_EQUAL(EXIT_SUCCESS, scan("8", "9"));
    TEST_ASSERT_EQUAL_STRING("Scanning IEC devices in range 8-9 ...\r\n"
                             "{forget 9}"
                             "Discovered 1 physical IEC device(s):\r\n"
                             " #9 :  printer  \r\n"
                             "{physical 9 printer }"
                             " #8 : answered once, then not again\r\n"
                             "          no status. Lines at the failure: ATN[1] CLK[1] DATA[0]\r\n"
                             "{save}", out.c_str());
    TEST_ASSERT_TRUE(virt.isActive());
}

static void test_answered_once_and_nothing_else()
{
    onBus[8] = answeredOnce();
    TEST_ASSERT_EQUAL(EXIT_SUCCESS, scan("8", "9"));
    TEST_ASSERT_NOT_NULL(strstr(out.c_str(), "{forget 9}No physical IEC devices discovered.\r\n"
                                             " #8 : answered once, then not again\r\n"));
    TEST_ASSERT_NULL(strstr(out.c_str(), "{forget 8}"));
}

static void test_refused_scan_shows_what_answered_once()
{
    scanResult = IECHost::SCAN_REFUSED;
    onBus[8] = answeredOnce();
    TEST_ASSERT_EQUAL(EXIT_FAILURE, scan("8", "9"));
    TEST_ASSERT_NOT_NULL(strstr(out.c_str(), "DATA[1]\r\n #8 : answered once, then not again\r\n"));
    TEST_ASSERT_NULL(strstr(out.c_str(), "{"));
}

static void test_state_prints_three_lines()
{
    const char *argv[] = {"iec", "state"};
    TEST_ASSERT_EQUAL(EXIT_SUCCESS, iecState(bus(), print, 2, (char **) argv));
    TEST_ASSERT_EQUAL_STRING_LEN("the state\r\nhand[last ", out.c_str(), 21);
    TEST_ASSERT_NOT_NULL(strstr(out.c_str(), "\r\njiffy[rx "));
}

static void test_state_reset_zeroes_first()
{
    const char *argv[] = {"iec", "state", "reset"};
    TEST_ASSERT_EQUAL(EXIT_SUCCESS, iecState(bus(), print, 3, (char **) argv));
    TEST_ASSERT_EQUAL_STRING_LEN("{reset}the state\r\n", out.c_str(), 18);
}

static void test_send_joins_its_arguments()
{
    const char *argv[] = {"iec", "send", "ab", "0x0d"};
    TEST_ASSERT_EQUAL(EXIT_FAILURE, iecSend(bus(), print, 2, (char **) argv));
    TEST_ASSERT_EQUAL(EXIT_SUCCESS, iecSend(bus(), print, 4, (char **) argv));
    TEST_ASSERT_EQUAL_STRING("<ab 0x0d>", queued.c_str());
    queueRoom = 3;
    TEST_ASSERT_EQUAL(EXIT_FAILURE, iecSend(bus(), print, 4, (char **) argv));
    TEST_ASSERT_EQUAL_STRING("Usage: iec send {text or 0xXX bytes}\r\n"
                             "queued 9 byte(s)\r\n"
                             "FAIL: could not queue byte 3 (no SRQ output, or queue full)\r\n", out.c_str());
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_scan_range_defaults_to_4_to_30);
    RUN_TEST(test_scan_range_takes_both_numbers);
    RUN_TEST(test_scan_range_refuses_bad_numbers);
    RUN_TEST(test_scan_reports_a_bad_range);
    RUN_TEST(test_scan_without_a_bus_keeps_what_is_stored);
    RUN_TEST(test_scan_that_was_refused_keeps_what_is_stored);
    RUN_TEST(test_scan_that_found_nothing_forgets_what_is_stored);
    RUN_TEST(test_scan_records_devices_and_disables_the_virtual_one);
    RUN_TEST(test_scan_does_not_claim_to_save);
    RUN_TEST(test_scan_cut_short_keeps_what_it_did_not_probe);
    RUN_TEST(test_answered_once_changes_nothing);
    RUN_TEST(test_answered_once_and_nothing_else);
    RUN_TEST(test_refused_scan_shows_what_answered_once);
    RUN_TEST(test_state_prints_three_lines);
    RUN_TEST(test_state_reset_zeroes_first);
    RUN_TEST(test_send_joins_its_arguments);
    return UNITY_END();
}
