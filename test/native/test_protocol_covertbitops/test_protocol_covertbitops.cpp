// The Covert Bitops loader as a protocol file (tools/iec_protocols/covertbitops.cpp)
// against a simulated computer. It does what loader.s of the loader does, with the
// times of a PAL or an NTSC computer.
#include <unity.h>
#include <string.h>
#include <deque>
#include <vector>

#include "../../../tools/iec_protocols/covertbitops.cpp"

static const uint32_t PER_US = 240;

static uint32_t now, regs[3];               // regs: inputs, CLK out, DATA out
static IECProtocolApi api;
static uint8_t sectorBuffer[256];

// ---- the computer: it moves on whenever the code under test looks at the clock

enum State { NEXT, SEND_READY, SEND_ACK, SECTOR_READY, CLK_LOW, READING, STOPPED };
static State state;
static uint32_t since, clockHz, waitUs;     // waitUs: before it does the next thing
static bool clkLow, dataLow, atnLow, resetNow;
static std::deque<uint8_t> toSend;
struct Job { std::vector<uint8_t> send; bool load; };
static std::deque<Job> jobs;
static std::vector<uint8_t> file;
static std::vector<std::vector<uint8_t>> files;
static uint8_t sector[256], value;
static int bits, pairs, count;
static uint32_t beforeSectorUs, slowByte;

static bool irqOff;
static uint32_t irqOffSince, irqOffLongest;

static bool clkHigh()  { return !clkLow && api.clkOut.read(); }
static bool dataHigh() { return !dataLow && api.dataOut.read(); }
static void lines() { regs[0] = (atnLow ? 0 : 1) | (clkHigh() ? 2 : 0) | (dataHigh() ? 4 : 0); }
static void to(State s, uint32_t us = 0) { state = s; since = now; waitUs = us; }

static void computer()
{
    if (now - since < waitUs * PER_US) return;
    const double cycles = (double) (now - since) / PER_US * clockHz / 1e6;
    switch (state)
    {
    case NEXT:
        if (jobs.empty()) { atnLow = true; to(STOPPED); break; }   // the KERNAL
        toSend.assign(jobs.front().send.begin(), jobs.front().send.end());
        file.clear(); bits = 0;
        to(SEND_READY, 30);
        break;
    case SEND_READY:
        if (!clkHigh() || !dataHigh()) break;
        (toSend.front() >> bits & 1 ? dataLow : clkLow) = true;
        to(SEND_ACK, 10);
        break;
    case SEND_ACK:
        if (clkHigh() || dataHigh()) break;
        clkLow = dataLow = false;
        if (++bits == 8) { bits = 0; toSend.pop_front(); }
        if (!toSend.empty()) { to(SEND_READY, 10); break; }
        count = 0;
        if (jobs.front().load) to(SECTOR_READY, 40);
        else { jobs.pop_front(); to(NEXT); }
        break;
    case SECTOR_READY:
        if (count == 0 && !dataHigh()) break;
        if (count == 0) { count = -1; to(SECTOR_READY, 300); break; }   // waits for sprites
        if (count < 0) count = 0;
        clkLow = true; to(CLK_LOW);
        break;
    case CLK_LOW:
        if (cycles < 8) break;
        clkLow = false; pairs = 0; value = 0; state = READING;     // "since" stays
        break;
    case READING:
        if (cycles < (clockHz > 1000000 ? 15 : 14) + 8 * pairs) break;
        value |= (clkHigh() | dataHigh() << 1) << 2 * pairs;
        if (++pairs < 4) break;
        sector[count++] = value;
        if (count < 256) { to(SECTOR_READY, (uint32_t) count == slowByte ? 30000 : 42); break; }
        count = 0;
        if (sector[0]) file.insert(file.end(), sector + 2, sector + 256);
        else if (sector[1]) file.insert(file.end(), sector + 2, sector + sector[1] + 1);
        else { files.push_back(file); jobs.pop_front(); to(NEXT); break; }
        to(SECTOR_READY, beforeSectorUs);
        break;
    case STOPPED: break;
    }
}

uint32_t protocolCycles() { now += 24; computer(); lines(); return now; }      // 0.1 us

// ---- the drive

static uint8_t disk[4][256];                // 18/1, and the file 1/0 to 1/2
static int failures;

static bool lastFile(void *, uint8_t *, uint8_t *) { return false; }
static bool readDisk(void *, uint8_t track, uint8_t sector, uint8_t *data)
{
    TEST_ASSERT_FALSE(irqOff);
    TEST_ASSERT_FALSE(dataHigh());          // busy
    if (failures > 0) { failures--; return false; }
    if (track == 18) TEST_ASSERT_EQUAL(1, sector); else TEST_ASSERT_TRUE(track == 1 && sector < 3);
    memcpy(data, disk[track == 18 ? 0 : 1 + sector], 256);
    for (int i = 0; i < 1000; i++) protocolCycles();
    return true;
}
static bool resetIdle(void *) { protocolCycles(); return !resetNow; }
static void irqs(bool on)
{
    if (!on && !irqOff) irqOffSince = now;
    if (on && irqOff && now - irqOffSince > irqOffLongest) irqOffLongest = now - irqOffSince;
    irqOff = !on;
}

static void entry(int n, uint8_t type, const char *name, uint8_t sector)
{
    uint8_t *e = disk[0] + n * 32;
    e[2] = type; e[3] = 1; e[4] = sector;
    memset(e + 5, 0xA0, 16); memcpy(e + 5, name, strlen(name));
}

void setUp()
{
    memset(regs, 0, sizeof(regs));
    api = { PER_US, { &regs[0], 1, 1 }, { &regs[0], 2, 2 }, { &regs[0], 4, 4 },
            { &regs[1], 8, 8 }, { &regs[2], 16, 16 },
            sectorBuffer, nullptr, resetIdle, irqs, 750000, lastFile, readDisk };
    now = 0; clockHz = 985248;
    clkLow = dataLow = atnLow = resetNow = irqOff = false;
    irqOffLongest = 0; failures = 0; beforeSectorUs = 50; slowByte = 0;
    jobs.clear(); files.clear();
    api.clkOut.write(true); api.dataOut.write(false);       // the firmware holds it
    lines(); to(NEXT, 100);

    memset(disk, 0, sizeof(disk));
    disk[0][1] = 0xFF;
    entry(0, 0x82, "GAME", 2);
    entry(1, 0x81, "0A", 2);                                // not a PRG
    entry(2, 0x82, "0A", 0);
    entry(3, 0x82, "0B", 2);
    for (int s = 1; s < 4; s++) for (int i = 2; i < 256; i++) disk[s][i] = i * (2 * s + 1) ^ s;
    disk[1][0] = 1; disk[1][1] = 1; disk[2][0] = 1; disk[2][1] = 2;
    disk[3][0] = 0; disk[3][1] = 2;                         // one byte in the last one
}
void tearDown() {}

static void go()
{
    run(&api, 0, nullptr, 0);
    TEST_ASSERT_FALSE(irqOff);
}

static void checkLongFile(const std::vector<uint8_t> &f)
{
    TEST_ASSERT_EQUAL(254 + 254 + 1, f.size());
    TEST_ASSERT_EQUAL_MEMORY(disk[1] + 2, f.data(), 254);
    TEST_ASSERT_EQUAL_MEMORY(disk[2] + 2, f.data() + 254, 254);
    TEST_ASSERT_EQUAL_HEX8(disk[3][2], f[508]);
}

void test_loads_files()
{
    for (uint32_t hz : { 985248, 1022727 })
    {
        setUp(); clockHz = hz;
        jobs = { { { 0x0A, 0 }, true }, { { 0x0B, 0 }, true }, { { 0x0A, 0 }, true } };
        go();
        TEST_ASSERT_EQUAL(3, files.size());
        checkLongFile(files[0]);
        TEST_ASSERT_EQUAL(1, files[1].size());
        checkLongFile(files[2]);
    }
}

void test_missing_file_is_empty()
{
    jobs = { { { 0x55, 0 }, true }, { { 0x0A, 0 }, true } };
    go();
    TEST_ASSERT_EQUAL(2, files.size());
    TEST_ASSERT_EQUAL(0, files[0].size());
    checkLongFile(files[1]);
}

void test_saved_bytes_are_taken()
{
    std::vector<uint8_t> save = { 0x0A, 0x80, 0x03, 0x01 };
    for (int i = 0; i < 0x103; i++) save.push_back(i * 5);
    jobs = { { save, false }, { { 0x0A, 0 }, true } };
    go();
    TEST_ASSERT_EQUAL(1, files.size());
    checkLongFile(files[0]);
}

// between two sectors a game may do anything, and interrupts may not be off for that
void test_computer_that_takes_its_time()
{
    for (uint32_t us : { 99000, 100100, 101000, 149900, 151000, 2000000 })
    {
        setUp();
        beforeSectorUs = us; slowByte = 100;
        jobs = { { { 0x0A, 0 }, true } };
        go();
        TEST_ASSERT_EQUAL(1, files.size());
        checkLongFile(files[0]);
        TEST_ASSERT_LESS_THAN(api.maxOffUs * PER_US, irqOffLongest);
    }
}

void test_reads_again_after_an_error()
{
    failures = 3;
    jobs = { { { 0x0A, 0 }, true } };
    go();
    TEST_ASSERT_EQUAL(1, files.size());
    checkLongFile(files[0]);
}

void test_ends_at_a_reset()
{
    resetNow = true;
    jobs = { { { 0x0A, 0 }, true } };
    go();
    TEST_ASSERT_EQUAL(0, files.size());
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_loads_files);
    RUN_TEST(test_missing_file_is_empty);
    RUN_TEST(test_saved_bytes_are_taken);
    RUN_TEST(test_computer_that_takes_its_time);
    RUN_TEST(test_reads_again_after_an_error);
    RUN_TEST(test_ends_at_a_reset);
    return UNITY_END();
}
