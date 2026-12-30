// Native tests for lib/bus/iec/iec_image.h: which code image a transfer needs,
// whether the build stored the images, and who may use the region.
#include <unity.h>
#include <atomic>
#include <thread>
#include "../../../lib/bus/iec/iec_image.h"

void setUp() {}
void tearDown() {}

void test_image_for_transfer()
{
    TEST_ASSERT_TRUE(iecTransferImage(false, false) == IECImage::Standard);
    TEST_ASSERT_TRUE(iecTransferImage(true,  false) == IECImage::JiffyDOS);
    TEST_ASSERT_TRUE(iecTransferImage(false, true)  == IECImage::None);
    TEST_ASSERT_TRUE(iecTransferImage(true,  true)  == IECImage::JiffyDOS);  // task() tests JiffyDOS first
}

void test_unfilled_slot_is_not_stored()
{
    const uint32_t empty[2] = {0x1ECCA5E5, 0}, zero[2] = {0, 0}, code[2] = {0x3ff44004, 1};
    TEST_ASSERT_FALSE(iecImageStored(empty));
    TEST_ASSERT_FALSE(iecImageStored(zero));
    TEST_ASSERT_TRUE(iecImageStored(code));
}

void test_gate_keeps_the_bus_out_while_host_waits_or_runs()
{
    IECRegionGate gate;
    TEST_ASSERT_TRUE(gate.enterBus());
    gate.requestHost();
    TEST_ASSERT_TRUE(gate.hostActive());
    TEST_ASSERT_FALSE(gate.busIsOut());
    gate.leaveBus();
    TEST_ASSERT_TRUE(gate.busIsOut());
    TEST_ASSERT_FALSE(gate.enterBus());
    TEST_ASSERT_TRUE(gate.busIsOut());
    gate.releaseHost();
    TEST_ASSERT_FALSE(gate.hostActive());
    TEST_ASSERT_TRUE(gate.enterBus());
}

void test_gate_never_lets_both_in()
{
    const int rounds = 200000;
    IECRegionGate gate;
    std::atomic<int> inside{0}, worst{0};
    auto visit = [&] {
        if (inside.fetch_add(1) != 0) worst = 2;
        inside.fetch_sub(1);
    };

    std::thread bus([&] {
        for (int i = 0; i < rounds; i++)
            if (gate.enterBus()) { visit(); gate.leaveBus(); }
    });
    std::thread host([&] {
        for (int i = 0; i < rounds; i++)
        {
            gate.requestHost();
            while (!gate.busIsOut()) std::this_thread::yield();
            visit();
            gate.releaseHost();
        }
    });
    bus.join();
    host.join();
    TEST_ASSERT_EQUAL(0, worst.load());
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_image_for_transfer);
    RUN_TEST(test_unfilled_slot_is_not_stored);
    RUN_TEST(test_gate_keeps_the_bus_out_while_host_waits_or_runs);
    RUN_TEST(test_gate_never_lets_both_in);
    return UNITY_END();
}
