// The host side of Fast Serial against a simulated drive. Every pin access of the
// host takes simulated time; what the drive does is a queue of timed events.
#include <unity.h>

#include <functional>
#include <map>
#include <memory>
#include <vector>

#include "../../../lib/bus/iec/protocol/fastserial.h"

using fastserial::Result;

struct Bus
{
    // open collector: a line is high if both sides released it
    bool hostClk = true, hostData = true, hostSrq = true;
    bool driveClk = true, driveData = true, driveSrq = true;

    double t = 0;                      // microseconds
    double stallAt = -1, stallFor = 0; // the host loses this time at the first access after stallAt
    int breaths = 0;
    std::multimap<double, std::function<void()>> events;
    std::function<void(bool)> onClk, onData, onSrq;

    void at(double when, std::function<void()> f) { events.emplace(when, f); }
    void step(double us)
    {
        if (stallAt >= 0 && t >= stallAt) { us += stallFor; stallAt = -1; }
        double end = t + us;
        while (!events.empty() && events.begin()->first <= end) {
            auto f = events.begin()->second;
            t = events.begin()->first;
            events.erase(events.begin());
            f();
        }
        t = end;
    }

    // --- Pins
    bool clk()  { step(0.15); return hostClk && driveClk; }
    bool data() { step(0.15); return hostData && driveData; }
    bool srq()  { step(0.15); return hostSrq && driveSrq; }
    void set(bool &line, bool level, std::function<void(bool)> &call)
    {
        step(0.15);
        if (line == level) return;
        line = level;
        if (call) call(level);
    }
    void setClk(bool l)  { set(hostClk, l, onClk); }
    void setData(bool l) { set(hostData, l, onData); }
    void setSrq(bool l)  { set(hostSrq, l, onSrq); }
    uint32_t now() { step(0.05); return (uint32_t)(int64_t)(t * 240); }
    uint32_t ticksPerUs() { return 240; }
    void breathe() { breaths++; }

    // --- what a drive does. Times of a 1571: 3 us low, 4 us high.
    double low = 3, high = 4;
    void sendFast(double when, uint8_t value, int clocks = 8)
    {
        for (int i = 0; i < clocks; i++) {
            bool bit = (value >> (7 - i)) & 1;
            at(when, [=] { driveSrq = false; driveData = bit; });
            at(when + low, [=] { driveSrq = true; });
            when += low + high;
        }
        at(when, [=] { driveData = true; });
    }
    // Collects what the host clocks out
    std::vector<uint8_t> received;
    uint8_t shift = 0;
    int bits = 0;
    std::function<void()> onByte;
    void listenFast()
    {
        onSrq = [=](bool level) {
            if (!level) return;
            shift = (shift << 1) | (hostData && driveData);
            if (++bits < 8) return;
            bits = 0;
            received.push_back(shift);
            if (onByte) onByte();
        };
    }
};

static Bus *bus;
void setUp() { bus = new Bus; }
void tearDown() { delete bus; }

static void test_send_is_highest_bit_first()
{
    bus->listenFast();
    fastserial::sendByte(*bus, 0xA7);
    fastserial::sendByte(*bus, 0x01);
    TEST_ASSERT_EQUAL(2, bus->received.size());
    TEST_ASSERT_EQUAL_HEX8(0xA7, bus->received[0]);
    TEST_ASSERT_EQUAL_HEX8(0x01, bus->received[1]);
    TEST_ASSERT_TRUE(bus->hostData);
    TEST_ASSERT_TRUE(bus->hostSrq);
}

// A drive that answers each CLK change with the next byte, until `count` bytes are out
static void burstDrive(std::vector<uint8_t> bytes)
{
    auto next = std::make_shared<size_t>(0);
    bus->onClk = [=](bool) {
        if (*next < bytes.size()) bus->sendFast(bus->t + 40, bytes[(*next)++]);
    };
}

static void readBurst(double low, double high)
{
    bus->low = low;
    bus->high = high;
    std::vector<uint8_t> bytes;
    for (int i = 0; i < 257; i++) bytes.push_back(i * 7 + 1);
    burstDrive(bytes);

    bool clk = true;
    for (uint8_t want : bytes) {
        uint8_t got = ~want;
        TEST_ASSERT_EQUAL((int) Result::Ok, (int) fastserial::burstByte(*bus, clk, got, 1000));
        TEST_ASSERT_EQUAL_HEX8(want, got);
    }
    TEST_ASSERT_FALSE(clk);
}
static void test_burst_read_1571() { readBurst(3, 4); }
static void test_burst_read_quicker_clock() { readBurst(2, 2); }

static void test_burst_drive_stops()
{
    burstDrive({ 1, 2, 3 });
    bool clk = true;
    uint8_t got;
    for (int i = 0; i < 3; i++)
        TEST_ASSERT_EQUAL((int) Result::Ok, (int) fastserial::burstByte(*bus, clk, got, 1000));
    double before = bus->t;
    TEST_ASSERT_EQUAL((int) Result::NoStart, (int) fastserial::burstByte(*bus, clk, got, 100000));
    TEST_ASSERT_TRUE(bus->t - before < 101000);
}

static void test_burst_stops_in_a_byte()
{
    bus->onClk = [=](bool) { bus->sendFast(bus->t + 40, 0x55, 5); };
    bool clk = true;
    uint8_t got;
    double before = bus->t;
    TEST_ASSERT_EQUAL((int) Result::LostClock, (int) fastserial::burstByte(*bus, clk, got, 100000));
    TEST_ASSERT_TRUE(bus->t - before < 1000);
}

// Whatever the length of a stall and wherever it falls, a wrong byte is never reported as good
static void test_stall_is_never_a_good_wrong_byte()
{
    int caught = 0;
    for (double stall = 1; stall < 30; stall += 1.3)
        for (double when = 38; when < 98; when += 0.7) {
            Bus b;
            bus->events.clear();
            Bus *keep = bus;
            bus = &b;
            burstDrive({ 0x5A });
            b.stallAt = when;
            b.stallFor = stall;
            bool clk = true;
            uint8_t got = 0;
            Result r = fastserial::burstByte(b, clk, got, 1000);
            bus = keep;
            if (r == Result::Ok) TEST_ASSERT_EQUAL_HEX8(0x5A, got);
            else caught++;
        }
    TEST_ASSERT_TRUE(caught > 0);
}

static void test_long_wait_lets_interrupts_run()
{
    bus->onClk = [=](bool) { bus->sendFast(bus->t + 1500000, 0x42); };
    bool clk = true;
    uint8_t got;
    TEST_ASSERT_EQUAL((int) Result::Ok, (int) fastserial::burstByte(*bus, clk, got, 4000000));
    TEST_ASSERT_EQUAL_HEX8(0x42, got);
    TEST_ASSERT_EQUAL(4, bus->breaths);
}

// The drive changes CLK for each byte it wants, and sends a status once CLK is pulled after the last
static void test_burst_write()
{
    bus->listenFast();
    size_t want = 256;
    auto request = [=] { bus->at(bus->t + 60, [=] { bus->driveClk = !bus->driveClk; }); };
    bus->onByte = [=] { if (bus->received.size() < want) request(); };
    bus->onClk = [=](bool level) { if (!level) bus->sendFast(bus->t + 20000, 0x08); };
    request();

    bool seen = true;
    for (size_t i = 0; i < want; i++)
        TEST_ASSERT_EQUAL((int) Result::Ok, (int) fastserial::burstSend(*bus, seen, i ^ 0x5A, 1000));
    TEST_ASSERT_TRUE(seen);
    TEST_ASSERT_EQUAL(want, bus->received.size());
    for (size_t i = 0; i < want; i++) TEST_ASSERT_EQUAL_HEX8(i ^ 0x5A, bus->received[i]);

    uint8_t status = 0;
    TEST_ASSERT_EQUAL((int) Result::Ok, (int) fastserial::burstStatus(*bus, status, 100000));
    TEST_ASSERT_EQUAL_HEX8(0x08, status);
    TEST_ASSERT_TRUE(bus->hostClk);

    TEST_ASSERT_EQUAL((int) Result::NoStart, (int) fastserial::burstSend(*bus, seen, 0, 1000));
}

// A talker with one byte: ready, waits for DATA, then sends it fast or standard
static void talker(uint8_t value, bool fast, bool last)
{
    bus->hostData = false;
    bus->driveClk = false;
    bus->at(100, [=] { bus->driveClk = true; });
    auto sent = std::make_shared<bool>(false);
    auto send = [=](double t) {
        *sent = true;
        bus->at(t, [=] { bus->driveClk = false; });
        if (fast) { bus->sendFast(t + 20, value); return; }
        for (int i = 0; i < 8; i++) {
            bool bit = (value >> i) & 1;
            bus->at(t + 60, [=] { bus->driveData = bit; });
            bus->at(t + 80, [=] { bus->driveClk = true; });
            bus->at(t + 120, [=] { bus->driveClk = false; bus->driveData = true; });
            t += 120;
        }
    };
    auto released = std::make_shared<int>(0);
    bus->onData = [=](bool level) {
        if (!level || *sent) return;
        ++*released;
        if (!last || *released == 2) send(bus->t + 50);
    };
}

static void checkSerial(uint8_t value, bool isFast, bool isLast)
{
    talker(value, isFast, isLast);
    uint8_t got = ~value;
    bool eoi = !isLast, fast = !isFast;
    TEST_ASSERT_EQUAL((int) Result::Ok, (int) fastserial::serialByte(*bus, got, eoi, fast, 10000));
    TEST_ASSERT_EQUAL_HEX8(value, got);
    TEST_ASSERT_EQUAL(isFast, fast);
    TEST_ASSERT_EQUAL(isLast, eoi);
    TEST_ASSERT_FALSE(bus->hostData);
}
static void test_serial_fast()         { checkSerial(0x93, true, false); }
static void test_serial_fast_eoi()     { checkSerial(0x00, true, true); }
static void test_serial_standard()     { checkSerial(0x93, false, false); }
static void test_serial_standard_eoi() { checkSerial(0xC4, false, true); }

static void test_serial_nothing_to_send()
{
    bus->hostData = false;
    bus->driveClk = false;
    uint8_t got;
    bool eoi, fast;
    TEST_ASSERT_EQUAL((int) Result::NoStart, (int) fastserial::serialByte(*bus, got, eoi, fast, 10000));
}

static void test_answer()
{
    for (bool fast : { true, false }) {
        Bus b;
        b.hostClk = false;
        b.driveData = false;
        b.onClk = [&](bool level) {
            if (!level) return;
            if (fast) for (int i = 0; i < 8; i++) {
                b.at(b.t + 45 + i * 7, [&] { b.driveSrq = false; });
                b.at(b.t + 48 + i * 7, [&] { b.driveSrq = true; });
            }
            b.at(b.t + 200, [&] { b.driveData = true; });
        };
        bool ready = false;
        TEST_ASSERT_EQUAL(fast ? 8 : 0, fastserial::countAnswer(b, ready, 50000));
        TEST_ASSERT_TRUE(ready);
        TEST_ASSERT_FALSE(b.hostClk);
    }

    bus->driveData = false;
    bool ready = true;
    TEST_ASSERT_EQUAL(0, fastserial::countAnswer(*bus, ready, 50000));
    TEST_ASSERT_FALSE(ready);
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_send_is_highest_bit_first);
    RUN_TEST(test_burst_read_1571);
    RUN_TEST(test_burst_read_quicker_clock);
    RUN_TEST(test_burst_drive_stops);
    RUN_TEST(test_burst_stops_in_a_byte);
    RUN_TEST(test_stall_is_never_a_good_wrong_byte);
    RUN_TEST(test_long_wait_lets_interrupts_run);
    RUN_TEST(test_burst_write);
    RUN_TEST(test_serial_fast);
    RUN_TEST(test_serial_fast_eoi);
    RUN_TEST(test_serial_standard);
    RUN_TEST(test_serial_standard_eoi);
    RUN_TEST(test_serial_nothing_to_send);
    RUN_TEST(test_answer);
    return UNITY_END();
}
