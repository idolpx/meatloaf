// Protocol files: the source of the first one (tools/iec_protocols/nostalgia.cpp)
// against a simulated computer, and what the firmware refuses about a file.
#include <unity.h>
#include <string.h>
#include <vector>

#include "../../../lib/bus/iec/iec_protocol.h"
#include "../../../lib/bus/iec/iec_protocol_files.h"
#include "../../../tools/iec_protocols/nostalgia.cpp"

static const uint32_t PER_US = 240;

// ---- the computer: it moves on whenever the code under test looks at the clock

static uint32_t now, regs[3];               // regs: inputs, CLK out, DATA out
static IECProtocolApi api;
static uint8_t sectorBuffer[256];

enum State { WAIT_DATA, ATN_LOW, READING, PAUSE, KERNAL };
static State state;
static uint32_t since, pauseUs;
static int pairs;
static uint8_t value;
static std::vector<uint8_t> received;
static size_t kernalAfter;                  // pulls ATN for good after that many bytes
static size_t slowAfter;                    // does something else for a while
static bool resetNow, irqOff;
static uint32_t irqOffSince, irqOffLongest;

static bool released(const IECProtocolLine &line) { return line.read(); }
static void setATN(bool high) { if (high == (api.atnIn.released != 0)) regs[0] |= 1; else regs[0] &= ~1u; }

uint32_t protocolCycles()
{
    now += 24;                              // 0.1 us
    const uint32_t us10 = (now - since) / 24;
    switch (state)
    {
    case WAIT_DATA:
        if (!released(api.dataOut)) break;
        if (received.size() == kernalAfter) { state = KERNAL; setATN(false); break; }
        if (us10 < 40) break;
        state = ATN_LOW; since = now; setATN(false);
        break;
    case ATN_LOW:
        if (us10 < 120) break;
        state = READING; since = now; pairs = 0; value = 0; setATN(true);
        break;
    case READING:                           // 16, 24, 32 and 40 cycles of a PAL computer
        if (us10 * 985 < (uint32_t) (16 + 8 * pairs) * 10000) break;
        value |= (released(api.clkOut) | released(api.dataOut) << 1) << 2 * pairs;
        if (++pairs < 4) break;
        received.push_back(value);
        pauseUs = received.size() == slowAfter ? 700000 : 12;
        state = PAUSE; since = now;
        break;
    case PAUSE:
        if (us10 >= pauseUs * 10) { state = WAIT_DATA; since = now; }
        break;
    case KERNAL: break;
    }
    return now;
}

// ---- the drive

static uint8_t disk[2][256];
static bool readFails;

static bool lastFile(void *, uint8_t *track, uint8_t *sector) { *track = 1; *sector = 0; return true; }
static bool readSector(void *, uint8_t track, uint8_t sector, uint8_t *data)
{
    TEST_ASSERT_EQUAL(1, track);
    // the computer must find the drive busy
    TEST_ASSERT_FALSE(released(api.dataOut));
    if (readFails) return false;
    memcpy(data, disk[sector], 256);
    return true;
}
static bool resetIdle(void *) { return !resetNow; }
static void irqs(bool on)
{
    if (!on && !irqOff) irqOffSince = now;
    if (on && irqOff && now - irqOffSince > irqOffLongest) irqOffLongest = now - irqOffSince;
    irqOff = !on;
}

static void start(bool inverted)
{
    memset(regs, 0, sizeof(regs));
    api = { PER_US,
            { &regs[0], 1, inverted ? 0u : 1u }, { &regs[0], 2, 2 }, { &regs[0], 4, 4 },
            { &regs[1], 8, inverted ? 0u : 8u }, { &regs[2], 16, inverted ? 0u : 16u },
            sectorBuffer, nullptr, resetIdle, irqs, 250000, lastFile, readSector };
    setATN(true);
    api.dataOut.write(false);               // the firmware holds it
    state = WAIT_DATA; now = since = 0;
    received.clear();
    kernalAfter = slowAfter = 1000000;
    resetNow = irqOff = readFails = false; irqOffLongest = 0;
    disk[0][0] = 1; disk[0][1] = 1;
    disk[1][0] = 0; disk[1][1] = 100;       // the last byte is 100
    for (int i = 2; i < 256; i++) { disk[0][i] = i * 7; disk[1][i] = i ^ 0x5A; }
}

static void checkFile()
{
    TEST_ASSERT_EQUAL(254 + 99, received.size());
    for (int i = 0; i < 254; i++) TEST_ASSERT_EQUAL_HEX8(disk[0][i + 2], received[i]);
    for (int i = 0; i < 99; i++) TEST_ASSERT_EQUAL_HEX8(disk[1][i + 2], received[254 + i]);
    TEST_ASSERT_FALSE(irqOff);
    TEST_ASSERT_FALSE(released(api.clkOut));
    TEST_ASSERT_FALSE(released(api.dataOut));
}

void test_sends_the_file() { start(false); run(&api, 0, nullptr, 0); checkFile(); }
void test_inverted_lines() { start(true); run(&api, 0, nullptr, 0); checkFile(); }

void test_computer_that_takes_its_time()
{
    start(false);
    slowAfter = 10;
    run(&api, 0, nullptr, 0);
    checkFile();
    TEST_ASSERT_GREATER_THAN(200000 * PER_US, irqOffLongest);
    TEST_ASSERT_LESS_THAN(251000 * PER_US, irqOffLongest);
}

void test_ends_when_the_kernal_talks()
{
    start(false);
    kernalAfter = 20;
    run(&api, 0, nullptr, 0);
    TEST_ASSERT_EQUAL(20, received.size());
    TEST_ASSERT_FALSE(irqOff);
}

void test_ends_at_a_reset_and_a_read_error()
{
    start(false);
    resetNow = true;
    run(&api, 0, nullptr, 0);
    TEST_ASSERT_EQUAL(0, received.size());
    TEST_ASSERT_FALSE(irqOff);
    start(false);
    readFails = true;
    run(&api, 0, nullptr, 0);
    TEST_ASSERT_EQUAL(0, received.size());
}

// ---- headers

static IECProtocolHeader good()
{
    IECProtocolHeader h = info;
    h.address = 0x40080410; h.words = 200; h.entry = 4;
    return h;
}
static const char *problem(const IECProtocolHeader &h) { return iecProtocolProblem(h, 0x40080410, 1024); }

void test_headers()
{
    IECProtocolHeader h = good();
    TEST_ASSERT_NULL(problem(h));
    h = good(); h.magic++;                     TEST_ASSERT_NOT_NULL(problem(h));
    h = good(); h.interface++;                 TEST_ASSERT_NOT_NULL(problem(h));
    h = good(); h.address = 0x40374410;        TEST_ASSERT_NOT_NULL(problem(h));
    h = good(); h.words = 0;                   TEST_ASSERT_NOT_NULL(problem(h));
    h = good(); h.words = 1025;                TEST_ASSERT_NOT_NULL(problem(h));
    h = good(); h.entry = 800;                 TEST_ASSERT_NOT_NULL(problem(h));
    h = good(); h.hold = 4;                    TEST_ASSERT_NOT_NULL(problem(h));
    h = good(); h.name[0] = 0;                 TEST_ASSERT_NOT_NULL(problem(h));
    h = good(); memset(h.name, 'a', 16);       TEST_ASSERT_NOT_NULL(problem(h));
    h = good(); h.name[2] = '\n';              TEST_ASSERT_NOT_NULL(problem(h));
    h = good(); h.rows[0].used = 0;            TEST_ASSERT_NOT_NULL(problem(h));
}

void setUp() {}
void tearDown() {}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_sends_the_file);
    RUN_TEST(test_inverted_lines);
    RUN_TEST(test_computer_that_takes_its_time);
    RUN_TEST(test_ends_when_the_kernal_talks);
    RUN_TEST(test_ends_at_a_reset_and_a_read_error);
    RUN_TEST(test_headers);
    return UNITY_END();
}
