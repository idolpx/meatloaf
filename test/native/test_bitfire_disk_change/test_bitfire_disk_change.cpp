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

// A disk change in the Bitfire loader, run against the real bitfire.cpp and
// clocked.cpp on a simulated bus. The computer asks for a disk by its id and
// waits until the drive releases DATA, which tells it that the disk is in.

#include <unity.h>

#include <cstdint>
#include <cstring>

// Stands in for IECBusHandlerInternal.h: the pins are simulated, and time only
// passes when the loader looks at a pin or the clock.
#define IECBUSHANDLERINTERNAL_H
#ifndef EXTRA_FASTLOADERS
#define EXTRA_FASTLOADERS
#endif
#include "../../../lib/bus/iec/fastload.cpp"

#define LOW  0
#define HIGH 1
#define RAMFUNC(name) name
#define IEC_IMAGE_CODE(image, name) name
#define interrupts()
#define noInterrupts()
#define timer_reset()

static uint32_t simMicros;
static void simStep(uint32_t us);

static uint32_t micros() { simStep(1); return simMicros; }
static void delay(uint32_t ms) { simStep(ms * 1000); }
static void delayMicrosecondsISafe(uint32_t us) { simStep(us); }

struct FakeDrive
{
    int id;                 // of the disk in the drive, -1: can't be read
    uint32_t generation;

    bool epyxReadSector(uint8_t, uint8_t, uint8_t *buffer)
    {
        simStep(5000);
        if (id < 0) return false;
        memset(buffer, 0, 256);
        buffer[3] = (uint8_t) id;
        return true;
    }
    uint8_t sectorsPerTrack(uint8_t) { return 19; }
    uint32_t mediaGeneration() { return generation; }
};

static struct { bool atn, clk, data, reset; } computer;
static struct { bool clk, data; } drive;

enum class IECImage { Clocked };

struct IECBusHandler
{
    struct { void load(IECImage) {} } m_region;
    struct BitfireSession {
        uint8_t variant, dirSector, interleave, nextFile, track, sector, offset;
        uint16_t fileCrc;
        const uint8_t *hdr;
    };

    FakeDrive *m_currentDevice;
    uint8_t m_buffer[260];

    bool readPinATN()  { simStep(1); return computer.atn; }
    bool readPinCLK()  { simStep(1); return computer.clk && drive.clk; }
    bool readPinDATA() { simStep(1); return computer.data && drive.data; }
    bool isResetPinIdle() { return !computer.reset; }
    void writePinCLK(bool v)  { drive.clk = v; }
    void writePinDATA(bool v) { drive.data = v; }
    bool isATNInterruptEnabled() { return true; }
    void setATNInterruptEnabled(bool) {}
    void atnRequest() {}

    bool fastWaitATN(bool state, uint32_t timeoutMs);
    bool clockedWriteByte(uint8_t b, uint32_t timeoutMs);
    bool waitForDiskChange(bool atnWaiting = false);
    bool receiveBitfireByte(uint8_t rxtx, uint8_t &data);
    bool bitfireLoadDrivecode(uint8_t variant);
    bool bitfireLoadDir(uint8_t *dirBuf, uint8_t sector);
    void bitfireIterateSector(BitfireSession &s);
    void bitfireIterateFile(BitfireSession &s, const uint8_t *dirBuf, uint8_t file);
    void bitfireDirEntry(BitfireSession &s, const uint8_t *dirBuf, uint8_t i,
                         uint16_t &addr, uint16_t &length);
    bool bitfireLoadFile(BitfireSession &s, uint8_t *dirBuf, uint8_t file);
    bool runBitfireLoader(uint8_t rxtx, uint8_t variant, uint8_t proto);
};

#include "../../../lib/bus/iec/protocol/clocked.cpp"
#include "../../../lib/bus/iec/protocol/bitfire.cpp"

static const uint8_t DISK_A = 0xF0;
static const uint8_t DISK_B = 0xF1;

// What happens in the drive while the computer waits
struct Event { uint32_t at; int id; };

static FakeDrive disk;
static const Event *events;
static enum { START, UPLOAD, UPLOADED, READY, SEND, WAIT, ENDED } phase;
static uint32_t phaseStart, giveUpAt;
static int idWhenReleased;

static void enter(decltype(phase) next) { phase = next; phaseStart = simMicros; }

static void simStep(uint32_t us)
{
    simMicros += us;
    uint32_t t = simMicros - phaseStart;

    switch (phase)
    {
    case START:         // the drive pulls DATA when it is ready
        if (!drive.data) enter(UPLOAD);
        break;
    case UPLOAD:        // ATN low, then an empty drive code upload
        if (!drive.data) phaseStart = simMicros;
        else if (t > 1000)
        {
            computer.atn = true;
            enter(UPLOADED);
        }
        break;
    case UPLOADED:      // the drive holds DATA once it has noticed the end
        if (!drive.data) enter(READY);
        break;
    case READY:
        if (drive.data) enter(SEND);
        break;
    case SEND:          // the id of the disk, low bit first, clocked by DATA
    {
        uint32_t bit = t / 100;
        computer.data = bit < 8 ? (bit & 1) : true;
        computer.clk  = bit < 8 ? (DISK_B >> bit) & 1 : true;
        if (bit >= 8 && !drive.data) enter(WAIT);
        break;
    }
    case WAIT:
        while (events->at != 0 && t >= events->at)
        {
            disk.id = events->id;
            disk.generation++;
            events++;
        }
        if (giveUpAt != 0 && t >= giveUpAt) computer.atn = false;
        if (drive.data)
        {
            idWhenReleased = disk.id;
            enter(ENDED);
        }
        else if (t > 2000000)
            enter(ENDED);
        break;
    case ENDED:
        computer.reset = true;
        break;
    }
}

static void changeDisk(int before, const Event *list, uint32_t giveUp = 0)
{
    simMicros = 0;
    computer = { false, true, true, false };
    drive = { true, true };
    disk = { before, 1 };
    events = list;
    giveUpAt = giveUp;
    idWhenReleased = -2;    // DATA was never released
    enter(START);

    IECBusHandler bus;
    bus.m_currentDevice = &disk;
    bus.runBitfireLoader(IEC_FLRX_BITFIRE_CLOCK, IEC_FLV_BITFIRE_12, 6);
    TEST_ASSERT_EQUAL(ENDED, phase);
}

void setUp(void) {}
void tearDown(void) {}

void test_disk_is_already_in(void)
{
    static const Event none[] = { { 0, 0 } };
    changeDisk(DISK_B, none);
    TEST_ASSERT_EQUAL_HEX8(DISK_B, idWhenReleased);
}

void test_waits_for_the_other_disk(void)
{
    static const Event swap[] = { { 300000, DISK_B }, { 0, 0 } };
    changeDisk(DISK_A, swap);
    TEST_ASSERT_EQUAL_HEX8(DISK_B, idWhenReleased);
}

void test_wrong_disk_first(void)
{
    static const Event swap[] = { { 300000, DISK_A }, { 600000, DISK_B }, { 0, 0 } };
    changeDisk(DISK_A, swap);
    TEST_ASSERT_EQUAL_HEX8(DISK_B, idWhenReleased);
}

// DATA must not go while the new disk can't be read yet
void test_unreadable_disk_keeps_waiting(void)
{
    static const Event swap[] = { { 300000, -1 }, { 600000, DISK_B }, { 0, 0 } };
    changeDisk(DISK_A, swap);
    TEST_ASSERT_EQUAL(DISK_B, idWhenReleased);
}

void test_computer_gives_up(void)
{
    static const Event none[] = { { 0, 0 } };
    changeDisk(DISK_A, none, 300000);
    TEST_ASSERT_EQUAL_HEX8(DISK_A, idWhenReleased);
    TEST_ASSERT_LESS_THAN(1000000, simMicros);
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_disk_is_already_in);
    RUN_TEST(test_waits_for_the_other_disk);
    RUN_TEST(test_wrong_disk_first);
    RUN_TEST(test_unreadable_disk_keeps_waiting);
    RUN_TEST(test_computer_gives_up);
    return UNITY_END();
}
