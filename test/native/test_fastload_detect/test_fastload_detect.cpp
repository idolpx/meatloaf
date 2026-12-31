// IECFastLoadDetect: arming a loader that is resident in the drive's DOS
// rather than uploaded (CMD HD/FD GEOS turbo, see CmdHdDos::cmdGeos()).
#define EXTRA_FASTLOADERS
#include "../../../lib/bus/iec/fastload.cpp"
#include <unity.h>

static IECFastLoadDetect d;
void setUp()    { d.reset(); }
void tearDown() {}

static uint8_t exec040f(bool *matched) { uint8_t p = 0; return d.memExec(0x040f, &p, matched); }

void test_unarmed_exec_matches_nothing() {
    bool m = true;
    TEST_ASSERT_EQUAL_UINT8(IEC_FLV_NONE, exec040f(&m));
    TEST_ASSERT_FALSE(m);
}

void test_armed_exec_starts_geos_1581() {
    d.setResident(IEC_FLV_GEOS_S23_1581, IEC_FLRX_GEOS_2MHZ);
    // read before memExec, as IECFileDevice::isFastLoaderRequest() does
    TEST_ASSERT_EQUAL_UINT8(IEC_FLRX_GEOS_2MHZ, d.rxtx());
    bool m = false;
    TEST_ASSERT_EQUAL_UINT8(IEC_FLV_GEOS_S23_1581, exec040f(&m));
    TEST_ASSERT_TRUE(m);
}

// gateWay sends GEOS once, then a bare M-E $040F on every later turbo entry.
void test_rearm_survives_repeated_exec() {
    d.setResident(IEC_FLV_GEOS_S23_1581, IEC_FLRX_GEOS_2MHZ);
    bool m = false;
    exec040f(&m);
    for (int i = 0; i < 3; i++) {
        m = false;
        TEST_ASSERT_EQUAL_UINT8(IEC_FLRX_GEOS_2MHZ, d.rxtx());
        TEST_ASSERT_EQUAL_UINT8(IEC_FLV_GEOS_S23_1581, exec040f(&m));
        TEST_ASSERT_TRUE(m);
    }
}

// A real upload after GEOS: its own CRC decides, the armed loader is gone.
void test_mw_after_arm_clears_it() {
    d.setResident(IEC_FLV_GEOS_S23_1581, IEC_FLRX_GEOS_2MHZ);
    const uint8_t junk[4] = { 0xea, 0xea, 0xea, 0x60 };
    d.memWrite(0x0500, junk, sizeof junk);
    bool m = true;
    TEST_ASSERT_EQUAL_UINT8(IEC_FLV_NONE, exec040f(&m));
    TEST_ASSERT_FALSE(m);
}

void test_reset_clears_arm() {
    d.setResident(IEC_FLV_GEOS_S23_1581, IEC_FLRX_GEOS_2MHZ);
    d.reset();
    bool m = true;
    TEST_ASSERT_EQUAL_UINT8(IEC_FLV_NONE, exec040f(&m));
    TEST_ASSERT_FALSE(m);
}

// A loader CRC already matched mid-upload, with no M-E yet, must not outrank
// the arm: GEOS means the resident turbo, whatever was half-uploaded before.
void test_arm_overrides_pending_detection() {
    // two bytes that bring the CRC to GEOS 64 stage 1's (0xb979)
    uint8_t up[2] = { 0, 0 };
    bool found = false;
    for (unsigned v = 0; v < 0x10000 && !found; v++) {
        up[0] = v & 0xff; up[1] = v >> 8;
        found = iecCrc16Update(iecCrc16Update(0xFFFF, up[0]), up[1]) == 0xb979;
    }
    TEST_ASSERT_TRUE(found);
    TEST_ASSERT_EQUAL_UINT8(IEC_FLV_GEOS_S1_64, d.memWrite(0x0500, up, 2));

    d.setResident(IEC_FLV_GEOS_S23_1581, IEC_FLRX_GEOS_2MHZ);
    bool m = false;
    TEST_ASSERT_EQUAL_UINT8(IEC_FLV_GEOS_S23_1581, exec040f(&m));
    TEST_ASSERT_TRUE(m);
}

// Two bytes that bring the upload CRC to `crc`.
static bool bytesForCrc(uint16_t crc, uint8_t up[2]) {
    for (unsigned v = 0; v < 0x10000; v++) {
        up[0] = v & 0xff; up[1] = v >> 8;
        if (iecCrc16Update(iecCrc16Update(0xFFFF, up[0]), up[1]) == crc) return true;
    }
    return false;
}

// Wheels 64's CMD HD drivers (native $E885, emulation $4ECA) get timing
// derived from Wheels' own C64 transfer routines, not sd2iec's WHEELS_2MHZ;
// the C64 then re-enters with a bare M-E $0300, which must keep both.
static void checkWheelsHd(uint16_t crc) {
    uint8_t up[2];
    TEST_ASSERT_TRUE(bytesForCrc(crc, up));
    TEST_ASSERT_EQUAL_UINT8(IEC_FLV_WHEELS_S2, d.memWrite(0x0300, up, 2));
    for (int i = 0; i < 2; i++) {
        TEST_ASSERT_EQUAL_UINT8(IEC_FLRX_WHEELS_CMDHD, d.rxtx());
        uint8_t p = 0; bool m = false;
        TEST_ASSERT_EQUAL_UINT8(IEC_FLV_WHEELS_S2, d.memExec(0x0300, &p, &m));
        TEST_ASSERT_TRUE(m);
    }
}
void test_wheels64_hd_native_uses_cmdhd_timing()    { checkWheelsHd(0xe885); }
void test_wheels64_hd_emulation_uses_cmdhd_timing() { checkWheelsHd(0x4eca); }

// The other 2 MHz Wheels drivers keep sd2iec's timing (their C64 code is unread).
void test_wheels64_1581_keeps_2mhz_timing() {
    uint8_t up[2];
    TEST_ASSERT_TRUE(bytesForCrc(0x9804, up));
    TEST_ASSERT_EQUAL_UINT8(IEC_FLV_WHEELS_S2, d.memWrite(0x0300, up, 2));
    TEST_ASSERT_EQUAL_UINT8(IEC_FLRX_WHEELS_2MHZ, d.rxtx());
}

void test_exclusive_bus_loaders() {
    TEST_ASSERT_TRUE(iecFastLoadRequiresExclusiveBus(IEC_FLV_DREAMLOAD, IEC_FLRX_NONE));
    TEST_ASSERT_TRUE(iecFastLoadRequiresExclusiveBus(IEC_FLV_SAMSJOURNEY, IEC_FLRX_NONE));
    TEST_ASSERT_TRUE(iecFastLoadRequiresExclusiveBus(IEC_FLV_NIPPON, IEC_FLRX_NONE));
    TEST_ASSERT_TRUE(iecFastLoadRequiresExclusiveBus(IEC_FLV_KRILL_R164, IEC_FLRX_KRILL_CLOCK));
    TEST_ASSERT_TRUE(iecFastLoadRequiresExclusiveBus(IEC_FLV_BOOZE, IEC_FLRX_NONE));
    TEST_ASSERT_TRUE(iecFastLoadRequiresExclusiveBus(IEC_FLV_SPINDLE_21, IEC_FLRX_NONE));
    TEST_ASSERT_TRUE(iecFastLoadRequiresExclusiveBus(IEC_FLV_BITFIRE_12, IEC_FLRX_BITFIRE_DATA));
    TEST_ASSERT_TRUE(iecFastLoadRequiresExclusiveBus(IEC_FLV_SPARKLE_32, IEC_FLRX_NONE));
    TEST_ASSERT_TRUE(iecFastLoadRequiresExclusiveBus(IEC_FLV_HYPRALOAD, IEC_FLRX_HYPRALOAD_10));
}

void test_non_exclusive_bus_loaders() {
    TEST_ASSERT_FALSE(iecFastLoadRequiresExclusiveBus(IEC_FLV_NONE, IEC_FLRX_NONE));
    TEST_ASSERT_FALSE(iecFastLoadRequiresExclusiveBus(IEC_FLV_KRILL_SLEEP, IEC_FLRX_NONE));
    TEST_ASSERT_FALSE(iecFastLoadRequiresExclusiveBus(IEC_FLV_SPINDLE_SLEEP, IEC_FLRX_NONE));
    TEST_ASSERT_FALSE(iecFastLoadRequiresExclusiveBus(IEC_FLV_BITFIRE_SLEEP, IEC_FLRX_NONE));
    TEST_ASSERT_FALSE(iecFastLoadRequiresExclusiveBus(IEC_FLV_TRANSWARP_SLEEP, IEC_FLRX_NONE));
    TEST_ASSERT_FALSE(iecFastLoadRequiresExclusiveBus(IEC_FLV_HYPRALOAD, IEC_FLRX_HYPRALOAD_21));
    TEST_ASSERT_FALSE(iecFastLoadRequiresExclusiveBus(IEC_FLV_GEOS_S23_1541, IEC_FLRX_GEOS_1MHZ));
    TEST_ASSERT_FALSE(iecFastLoadRequiresExclusiveBus(IEC_FLV_WHEELS_S2, IEC_FLRX_WHEELS_2MHZ));
    TEST_ASSERT_FALSE(iecFastLoadRequiresExclusiveBus(IEC_FLV_TURBODISK, IEC_FLRX_NONE));
}

static void checkCatchAll(uint16_t address, uint8_t expectedParam) {
    d.reset();
    uint8_t p = 0xAA;
    bool m = false;
    TEST_ASSERT_EQUAL_UINT8(IEC_FLV_NONE, d.memExec(address, &p, &m));
    TEST_ASSERT_TRUE(m);
    TEST_ASSERT_EQUAL_UINT8(expectedParam, p);
}
void test_catch_all_rows(void) {
    checkCatchAll(0x0205, 0);
    checkCatchAll(0x020b, 1);
    checkCatchAll(0x020a, 2);
    checkCatchAll(0x0209, 0);
    checkCatchAll(0x0417, 0);

    d.reset();
    for (int i = 0; i < 2; i++) {
        uint8_t p = 0xAA;
        bool m = false;
        TEST_ASSERT_EQUAL_UINT8(IEC_FLV_NONE, d.memExec(0x0205, &p, &m));
        TEST_ASSERT_TRUE(m);
        TEST_ASSERT_EQUAL_UINT8(0, p);
    }
}

// Loaders from protocol files: 0xF32B is one that the firmware has too (Nostalgia,
// $0500), 0x1234 is in no table.
static const IECProtocolRow fileRows[3] = {
    { 0xf32b, 0x0500, 0, 1 }, { 0xf32b, 0x0600, 0, 0 }, { 0x1234, 0x0300, 0, 1 } };

static void upload(uint16_t crc) {
    uint8_t up[2];
    TEST_ASSERT_TRUE(bytesForCrc(crc, up));
    d.memWrite(0x0500, up, 2);
}
static void exec(uint16_t address) { uint8_t p = 0; bool m = false; d.memExec(address, &p, &m); }

void test_file_rows(void) {
    IECFastLoadDetect::setFileRows(fileRows, 3);
    TEST_ASSERT_EQUAL(-1, d.fileRow(0x0500));

    upload(0xf32b);
    exec(0x0500);
    TEST_ASSERT_EQUAL(0, d.fileRow(0x0500));
    TEST_ASSERT_EQUAL(-1, d.fileRow(0x0600));       // not in use
    exec(0x0500);
    TEST_ASSERT_EQUAL(0, d.fileRow(0x0500));        // started again without an upload

    upload(0x1234);                                 // the next upload is another loader
    TEST_ASSERT_EQUAL(-1, d.fileRow(0x0500));
    TEST_ASSERT_EQUAL(2, d.fileRow(0x0300));
    const uint8_t more = 0;
    d.memWrite(0x0502, &more, 1);                   // recognized before its last block
    exec(0x0300);
    TEST_ASSERT_EQUAL(2, d.fileRow(0x0300));

    d.memWrite(0x0500, &more, 1);                   // something unknown
    exec(0x0300);
    TEST_ASSERT_EQUAL(-1, d.fileRow(0x0300));

    upload(0x1234);
    d.reset();
    TEST_ASSERT_EQUAL(-1, d.fileRow(0x0300));
    upload(0x1234);
    IECFastLoadDetect::setFileRows(nullptr, 0);
    TEST_ASSERT_EQUAL(-1, d.fileRow(0x0300));
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_unarmed_exec_matches_nothing);
    RUN_TEST(test_armed_exec_starts_geos_1581);
    RUN_TEST(test_rearm_survives_repeated_exec);
    RUN_TEST(test_mw_after_arm_clears_it);
    RUN_TEST(test_reset_clears_arm);
    RUN_TEST(test_arm_overrides_pending_detection);
    RUN_TEST(test_wheels64_hd_native_uses_cmdhd_timing);
    RUN_TEST(test_wheels64_hd_emulation_uses_cmdhd_timing);
    RUN_TEST(test_wheels64_1581_keeps_2mhz_timing);
    RUN_TEST(test_exclusive_bus_loaders);
    RUN_TEST(test_non_exclusive_bus_loaders);
    RUN_TEST(test_catch_all_rows);
    RUN_TEST(test_file_rows);
    return UNITY_END();
}
