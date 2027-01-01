// The device side of Fast Serial against a simulated C128. Every pin access of the
// device takes simulated time; what the C128 does is a queue of timed events.
#include <unity.h>

#include <functional>
#include <map>
#include <vector>

#include "../../../lib/bus/iec/protocol/fastserial_device.h"

using fastserial::Announcement;
using fastserial::Result;

struct Bus
{
    // open collector: a line is high if both sides released it
    bool devClk = true, devData = true, devSrq = true;
    bool hostClk = true, hostData = true, hostSrq = true;
    bool atn = false;                  // the C128 asserted ATN

    double t = 0;                      // microseconds
    double stallAt = -1, stallFor = 0; // the device loses this time at the first access after stallAt
    int breaths = 0;
    std::multimap<double, std::function<void()>> events;
    std::function<void(bool)> onClk, onData, onSrq;

    void at(double when, std::function<void()> f) { events.emplace(when, f); }
    void in(double us, std::function<void()> f) { at(t + us, f); }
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
    bool clk()  { step(0.15); return devClk && hostClk; }
    bool data() { step(0.15); return devData && hostData; }
    bool srq()  { step(0.15); return devSrq && hostSrq; }
    bool attention() { step(0.15); return atn; }
    void set(bool &line, bool level, std::function<void(bool)> &call)
    {
        step(0.15);
        if (line == level) return;
        line = level;
        if (call) call(level);
    }
    void setClk(bool l)  { set(devClk, l, onClk); }
    void setData(bool l) { set(devData, l, onData); }
    void setSrq(bool l)  { set(devSrq, l, onSrq); }
    uint32_t now() { step(0.05); return (uint32_t)(int64_t)(t * 240); }
    uint32_t ticksPerUs() { return 240; }
    void breathe() { breaths++; }

    // --- the C128 as talker: sends once the device has released DATA
    bool clkFirst = true;   // it pulls CLK before the clocks of a fast byte
    void fastByte(double when, uint8_t value, int clocks = 8)
    {
        if (clkFirst) at(when, [=] { hostClk = false; });
        when += 15;
        for (int i = 0; i < clocks; i++, when += 10) {
            bool bit = (value >> (7 - i)) & 1;
            at(when, [=] { hostSrq = false; hostData = bit; });
            at(when + 5, [=] { hostSrq = true; });
        }
        at(when, [=] { hostData = true; });
    }
    void standardByte(double when, uint8_t value)
    {
        at(when, [=] { hostClk = false; });
        for (int i = 0; i < 8; i++, when += 90) {
            bool bit = (value >> i) & 1;
            at(when + 40, [=] { hostData = bit; });
            at(when + 60, [=] { hostClk = true; });
            at(when + 90, [=] { hostClk = false; hostData = true; });
        }
    }
};

static Bus *bus;
void setUp() { bus = new Bus; }
void tearDown() { delete bus; }

#define OK(call) TEST_ASSERT_EQUAL((int) Result::Ok, (int) (call))

// ---- Detection

static void test_eight_clocks_before_atn()
{
    Announcement a;
    a.see(3, 100);
    a.see(3, 90000);
    a.see(11, 90100);
    TEST_ASSERT_TRUE(a.fast(11, 90400));
}
static void test_polled_in_the_middle_of_the_clocks()
{
    Announcement a;
    a.see(0, 50000);
    a.see(5, 50040);
    a.see(8, 50080);
    TEST_ASSERT_TRUE(a.fast(8, 50300));
}
static void test_first_seen_at_atn()
{
    Announcement a;
    a.see(0, 50000);
    TEST_ASSERT_TRUE(a.fast(8, 50300));
}
static void test_a_fast_byte_just_before_adds_eight()
{
    Announcement a;
    a.see(0, 50000);
    a.see(8, 50100);
    TEST_ASSERT_TRUE(a.fast(16, 50400));
}
static void test_no_or_other_counts_are_not_an_announcement()
{
    for (int n : { 0, 1, 7, 9, 12, 17 }) {
        Announcement a;
        a.see(0, 50000);
        TEST_ASSERT_FALSE(a.fast(n, 50100));
    }
}
static void test_old_clocks_are_ignored()
{
    Announcement a;
    a.see(0, 50000);
    a.see(8, 50100);
    TEST_ASSERT_FALSE(a.fast(8, 51200));
}
static void test_an_old_stray_pulse_does_not_spoil_the_count()
{
    Announcement a;
    a.see(0, 50000);
    a.see(1, 50100);
    TEST_ASSERT_TRUE(a.fast(9, 90000));
}
static void test_own_clocks_are_cleared()
{
    Announcement a;
    a.see(0, 50000);
    a.clear(8, 50100);
    TEST_ASSERT_FALSE(a.fast(8, 50200));
    TEST_ASSERT_TRUE(a.fast(16, 50300));
}
// The counter starts again at 0 when it gets to Announcement::COUNT_LIMIT
static void test_count_and_time_wrap()
{
    Announcement a;
    a.clear(Announcement::COUNT_LIMIT - 4, 0xFFFFFFF0u);
    TEST_ASSERT_FALSE(Announcement(a).fast(3, 0x40));
    TEST_ASSERT_TRUE(Announcement(a).fast(4, 0x40));
}

// ---- Listening

static void test_answer_is_eight_clocks_with_data_held()
{
    int clocks = 0;
    bool dataHeld = true;
    double fell = 0, shortest = 100;
    bus->devData = false;
    bus->onSrq = [&](bool level) {
        if (!level) { fell = bus->t; return; }
        clocks++;
        dataHeld = dataHeld && !bus->devData;
        shortest = std::min(shortest, bus->t - fell);
    };
    fastserial::listenAnswer(*bus);
    TEST_ASSERT_EQUAL(8, clocks);
    TEST_ASSERT_TRUE(dataHeld);
    TEST_ASSERT_TRUE(shortest >= 3);
    TEST_ASSERT_TRUE(bus->devSrq);
}

static void listenFor(uint8_t want, bool wantEoi, double late = 0, double lateFor = 0)
{
    uint8_t got = ~want;
    bool eoi = !wantEoi;
    if (lateFor > 0) { bus->stallAt = late; bus->stallFor = lateFor; }
    OK(fastserial::listenByte(*bus, got, eoi));
    TEST_ASSERT_EQUAL_HEX8(want, got);
    TEST_ASSERT_EQUAL(wantEoi, eoi);
    TEST_ASSERT_TRUE(bus->devData);   // the caller acknowledges
}
static void onRelease(std::function<void()> f) { bus->devData = false; bus->onData = [=](bool l) { if (l) f(); }; }

static void test_listen_fast()
{
    onRelease([] { bus->fastByte(bus->t + 40, 0xA6); });
    listenFor(0xA6, false);
}
static void test_listen_fast_without_clk()
{
    bus->clkFirst = false;
    onRelease([] { bus->fastByte(bus->t + 40, 0x31); });
    listenFor(0x31, false);
}
static void test_listen_standard()
{
    onRelease([] { bus->standardByte(bus->t + 40, 0xA6); });
    listenFor(0xA6, false);
}
// the C128 sends its last byte in standard form
static void test_listen_standard_eoi()
{
    bus->devData = false;
    double pulled = -1, held = 0;
    bus->onData = [&](bool l) {
        if (!l) { pulled = bus->t; return; }
        if (pulled < 0) return;
        held = bus->t - pulled;
        bus->standardByte(bus->t + 40, 0x2C);
    };
    listenFor(0x2C, true);
    TEST_ASSERT_TRUE(held >= 60);
}

static void test_listen_ends_with_atn()
{
    for (double when : { 20.0, 60.0, 250.0, 100.0 }) {
        Bus b;
        b.devData = false;
        b.at(when, [&] { b.atn = true; });
        // the last one stops in the middle of a standard byte
        if (when == 100.0) b.at(50, [&] { b.hostClk = false; });
        uint8_t got;
        bool eoi;
        TEST_ASSERT_NOT_EQUAL((int) Result::Ok, (int) fastserial::listenByte(b, got, eoi));
        TEST_ASSERT_TRUE(b.t < when + 100);
    }
}

static void test_listen_lost_clock()
{
    onRelease([] { bus->fastByte(bus->t + 40, 0xFF, 6); });
    uint8_t got;
    bool eoi;
    TEST_ASSERT_EQUAL((int) Result::LostClock, (int) fastserial::listenByte(*bus, got, eoi));
}

// Stalls of up to 3 us happen even with interrupts off. They must not fail a byte from a
// C128, and a longer one must never pass a wrong byte.
static void test_listen_stalls()
{
    int caught = 0;
    for (double stall = 1; stall < 30; stall += 1.3)
        for (double when = 38; when < 150; when += 0.7) {
            Bus b, *keep = bus;
            bus = &b;
            onRelease([] { bus->fastByte(bus->t + 40, 0x5A); });
            b.stallAt = when;
            b.stallFor = stall;
            uint8_t got = 0;
            bool eoi;
            Result r = fastserial::listenByte(b, got, eoi);
            bus = keep;
            if (r == Result::Ok) TEST_ASSERT_EQUAL_HEX8(0x5A, got);
            else {
                caught++;
                TEST_ASSERT_TRUE(stall > 3);
            }
        }
    TEST_ASSERT_TRUE(caught > 0);
}

// ---- Talking

// The C128 as listener: DATA held; ready 50 us after CLK is released; takes eight clocks
struct Listener
{
    std::vector<uint8_t> bytes;
    std::vector<bool> eoi;
    uint8_t shift = 0;
    int bits = 0, waits = 0;
    bool isEoi = false, clkHeld = true, acks = true;
    double shortestHigh = 100, rose = -1;

    void attach(double readyAfter = 50)
    {
        bus->hostData = false;
        bus->devClk = false;
        bus->onClk = [=](bool level) {
            if (!level) { waits++; return; }
            isEoi = false;
            int mine = ++waits;
            bus->in(readyAfter, [=] { bus->hostData = true; });
            bus->in(readyAfter + 250, [=] {
                if (waits != mine) return;
                isEoi = true;
                bus->hostData = false;
                bus->in(60, [=] { bus->hostData = true; });
            });
        };
        bus->onSrq = [=](bool level) {
            if (!level) {
                if (bits > 0) shortestHigh = std::min(shortestHigh, bus->t - rose);
                return;
            }
            rose = bus->t;
            clkHeld = clkHeld && !bus->devClk;
            shift = (shift << 1) | (bus->devData && bus->hostData);
            if (++bits < 8) return;
            bits = 0;
            bytes.push_back(shift);
            eoi.push_back(isEoi);
            if (acks) bus->in(40, [=] { bus->hostData = false; });
        };
    }
};

static void test_talk_fast()
{
    Listener l;
    l.attach();
    std::vector<uint8_t> want = { 0xA7, 0x00, 0xFF, 0x01 };
    for (size_t i = 0; i < want.size(); i++) {
        bool last = i == want.size() - 1;
        OK(fastserial::talkReady(*bus, last ? 1 : 2));
        TEST_ASSERT_FALSE(bus->devClk);
        OK(fastserial::talkByte(*bus, want[i]));
        bus->step(100);
    }
    TEST_ASSERT_EQUAL(want.size(), l.bytes.size());
    for (size_t i = 0; i < want.size(); i++) {
        TEST_ASSERT_EQUAL_HEX8(want[i], l.bytes[i]);
        TEST_ASSERT_EQUAL(i == want.size() - 1, l.eoi[i]);
    }
    TEST_ASSERT_TRUE(l.clkHeld);
    TEST_ASSERT_TRUE(l.shortestHigh >= 4);
    TEST_ASSERT_TRUE(bus->devData);
    TEST_ASSERT_TRUE(bus->devSrq);
    TEST_ASSERT_FALSE(bus->devClk);
}

static void test_talk_waits_as_long_as_the_computer()
{
    Listener l;
    l.attach(1500000);
    OK(fastserial::talkReady(*bus, 2));
    TEST_ASSERT_TRUE(bus->breaths >= 3);
}

// DATA already released before CLK: the computer pulls it when it likes, then releases it
static void test_talk_with_data_released_before()
{
    bus->devClk = false;
    bus->at(900000, [] { bus->hostData = false; });
    bus->at(900060, [] { bus->hostData = true; });
    OK(fastserial::talkReady(*bus, 2));
    TEST_ASSERT_TRUE(bus->t > 900060);
}

static void test_talk_ends_with_atn()
{
    bus->hostData = false;
    bus->at(2000, [] { bus->atn = true; });
    TEST_ASSERT_NOT_EQUAL((int) Result::Ok, (int) fastserial::talkReady(*bus, 2));
    TEST_ASSERT_TRUE(bus->t < 2100);
}

// With nothing to send CLK stays released, which the computer takes as an error
static void test_talk_nothing_to_send()
{
    Listener l;
    l.attach();
    TEST_ASSERT_NOT_EQUAL((int) Result::Ok, (int) fastserial::talkReady(*bus, 0));
    TEST_ASSERT_TRUE(bus->devClk);
}

static void test_talk_not_acknowledged()
{
    Listener l;
    l.attach();
    l.acks = false;
    OK(fastserial::talkReady(*bus, 2));
    TEST_ASSERT_NOT_EQUAL((int) Result::Ok, (int) fastserial::talkByte(*bus, 0x55));
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_eight_clocks_before_atn);
    RUN_TEST(test_polled_in_the_middle_of_the_clocks);
    RUN_TEST(test_first_seen_at_atn);
    RUN_TEST(test_a_fast_byte_just_before_adds_eight);
    RUN_TEST(test_no_or_other_counts_are_not_an_announcement);
    RUN_TEST(test_old_clocks_are_ignored);
    RUN_TEST(test_an_old_stray_pulse_does_not_spoil_the_count);
    RUN_TEST(test_own_clocks_are_cleared);
    RUN_TEST(test_count_and_time_wrap);
    RUN_TEST(test_answer_is_eight_clocks_with_data_held);
    RUN_TEST(test_listen_fast);
    RUN_TEST(test_listen_fast_without_clk);
    RUN_TEST(test_listen_standard);
    RUN_TEST(test_listen_standard_eoi);
    RUN_TEST(test_listen_ends_with_atn);
    RUN_TEST(test_listen_lost_clock);
    RUN_TEST(test_listen_stalls);
    RUN_TEST(test_talk_fast);
    RUN_TEST(test_talk_waits_as_long_as_the_computer);
    RUN_TEST(test_talk_with_data_released_before);
    RUN_TEST(test_talk_ends_with_atn);
    RUN_TEST(test_talk_nothing_to_send);
    RUN_TEST(test_talk_not_acknowledged);
    return UNITY_END();
}
