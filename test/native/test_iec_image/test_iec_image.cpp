// Native tests for lib/bus/iec/iec_image.h: which code image a transfer needs,
// whether the build stored the images, and who may use the region.
#include <unity.h>
#include <atomic>
#include <initializer_list>
#include <thread>
#include "../../../lib/bus/iec/iec_image.h"

void setUp() {}
void tearDown() {}

void test_image_for_transfer()
{
    // jiffy, fast, dolphin, speeddos: in the order in which task() tests them
    TEST_ASSERT_TRUE(iecTransferImage(false, false, false, false) == IECImage::Standard);
    TEST_ASSERT_TRUE(iecTransferImage(true,  false, false, false) == IECImage::JiffyDOS);
    TEST_ASSERT_TRUE(iecTransferImage(false, true,  false, false) == IECImage::FastDevice);
    TEST_ASSERT_TRUE(iecTransferImage(false, true,  true,  true)  == IECImage::FastDevice);
    TEST_ASSERT_TRUE(iecTransferImage(false, false, true,  false) == IECImage::DolphinDOS);
    TEST_ASSERT_TRUE(iecTransferImage(false, false, false, true)  == IECImage::None);
    TEST_ASSERT_TRUE(iecTransferImage(true,  true,  true,  true)  == IECImage::JiffyDOS);
    TEST_ASSERT_TRUE(iecTransferImage(false, false, true,  true)  == IECImage::DolphinDOS);
}

// Going back to standard after a loader must not undo what a plain transfer loaded
void test_transfer_images_are_not_loader_images()
{
    for (IECImage image : { IECImage::None, IECImage::Standard, IECImage::JiffyDOS, IECImage::Host,
                            IECImage::Fast, IECImage::FastDevice, IECImage::DolphinDOS })
        TEST_ASSERT_FALSE(iecIsLoaderImage(image));
    TEST_ASSERT_TRUE(iecIsLoaderImage(IECImage::Epyx));
    TEST_ASSERT_TRUE(iecIsLoaderImage((IECImage) IEC_IMAGE_COUNT));
}

void test_image_names()
{
    TEST_ASSERT_EQUAL_STRING("none", iecImageName(IECImage::None));
    TEST_ASSERT_EQUAL_STRING("standard", iecImageName(IECImage::Standard));
    TEST_ASSERT_EQUAL_STRING("ultraboot", iecImageName((IECImage) IEC_IMAGE_COUNT));
}

void test_directory_entry()
{
    TEST_ASSERT_FALSE(iecImageStored(0x1ECCA5E5));      // the marker of an unfilled table
    TEST_ASSERT_FALSE(iecImageStored(0));
    TEST_ASSERT_FALSE(iecImageStored(24u << 16));       // not in this build
    TEST_ASSERT_TRUE(iecImageStored(24u << 16 | 1024));
    TEST_ASSERT_FALSE(iecImageStored(24u << 16 | 1025));
    TEST_ASSERT_EQUAL_UINT32(24, iecImageStart(24u << 16 | 300));
    TEST_ASSERT_EQUAL_UINT32(300, iecImageWords(24u << 16 | 300));
}

void test_gate_keeps_the_bus_out_while_host_waits_or_runs()
{
    IECRegionGate gate;
    TEST_ASSERT_TRUE(gate.enterBus());
    gate.requestHost();
    TEST_ASSERT_FALSE(gate.enterHost());
    TEST_ASSERT_FALSE(gate.hostIsIn());     // the transfer still runs by the bus task's rules
    gate.leaveBus();
    TEST_ASSERT_TRUE(gate.enterHost());
    TEST_ASSERT_TRUE(gate.hostIsIn());
    TEST_ASSERT_FALSE(gate.enterBus());
    TEST_ASSERT_TRUE(gate.hostIsIn());
    gate.releaseHost();
    TEST_ASSERT_FALSE(gate.hostIsIn());
    TEST_ASSERT_TRUE(gate.enterBus());
}

// The console is up before the bus is. Until the bus task has run once the region
// is not ready, so a host command must wait.
void test_gate_makes_the_host_wait_for_the_first_bus_pass()
{
    IECRegionGate gate;
    gate.requestHost();
    TEST_ASSERT_FALSE(gate.enterHost());
    TEST_ASSERT_FALSE(gate.enterBus());
    TEST_ASSERT_TRUE(gate.enterHost());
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
            while (!gate.enterHost()) std::this_thread::yield();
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
    RUN_TEST(test_transfer_images_are_not_loader_images);
    RUN_TEST(test_image_names);
    RUN_TEST(test_directory_entry);
    RUN_TEST(test_gate_keeps_the_bus_out_while_host_waits_or_runs);
    RUN_TEST(test_gate_makes_the_host_wait_for_the_first_bus_pass);
    RUN_TEST(test_gate_never_lets_both_in);
    return UNITY_END();
}
