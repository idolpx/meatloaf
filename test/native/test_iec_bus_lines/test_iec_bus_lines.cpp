// IECBusHandler on simulated lines: what happens to a transfer when ATN goes low and high
// again without a command byte in between.

#include <unity.h>

#include <cstdint>
#include <initializer_list>

#include "bus_lines.h"

#include "../../../lib/bus/iec/IECBusHandler.cpp"
#include "../../../lib/bus/iec/IECDevice.cpp"
#include "../../../lib/bus/iec/IECSrqTx.cpp"
#include "../../../lib/bus/iec/fastload.cpp"

// On the host all timed code is resident, so there is nothing to copy.
void IECRegion::begin() { load(IECImage::Standard); }
void IECRegion::load(IECImage image) { m_current = image; }

// The fast loaders, which no test here starts
bool IECBusHandler::receiveEpyxHeader() { return false; }
bool IECBusHandler::transmitEpyxBlock() { return false; }
bool IECBusHandler::finishEpyxSectorCommand() { return false; }
bool IECBusHandler::transmitHypraLoadBlock() { return false; }
bool IECBusHandler::transmitTurbodiskBlock() { return false; }
int8_t IECBusHandler::transmitFC3Block() { return 0; }
int8_t IECBusHandler::transmitFC3ImageBlock() { return 0; }
int8_t IECBusHandler::receiveFC3Block() { return 0; }
int8_t IECBusHandler::transmitAR6Block(bool) { return 0; }
int8_t IECBusHandler::receiveAR6Block() { return 0; }
bool IECBusHandler::transmitJiffyBlock(uint8_t *, uint8_t) { return false; }
bool IECBusHandler::transmitJiffyByte(uint8_t) { return false; }
bool IECBusHandler::receiveJiffyByte(bool) { return false; }

namespace
{

constexpr uint8_t DEVICE = 8;
constexpr uint8_t LISTEN = 0x20 | DEVICE;
constexpr uint8_t TALK = 0x40 | DEVICE;
constexpr uint8_t UNLISTEN = 0x3F;
constexpr uint8_t UNTALK = 0x5F;
constexpr uint8_t DATA_CHANNEL = 0x62;

class TestDevice : public IECDevice
{
public:
    TestDevice() : IECDevice(DEVICE) {}

    bool is_listening = false;
    bool is_talking = false;
    int received = -1;

    void listen(uint8_t) override { is_listening = true; }
    void unlisten() override { is_listening = false; }
    void talk(uint8_t) override { is_talking = true; }
    void untalk() override { is_talking = false; }
    int8_t canWrite() override { return 1; }
    void write(uint8_t data, bool) override { received = data; }
    int8_t canRead() override { return -1; } // nothing to send yet
};

class Bus
{
public:
    Bus()
    {
        bus_lines = BusLines{};
        handler.attachDevice(&device);
        handler.begin();
    }

    TestDevice device;

    // Sends the bytes of a command as the host does, with ATN low.
    void send_command(std::initializer_list<uint8_t> bytes)
    {
        bus_lines.pull_at(0, PIN_ATN, true);
        bus_lines.pull_at(0, PIN_CLK, true);
        bus_lines.pull_at(0, PIN_DATA, false);
        uint32_t time = 1000;
        for (uint8_t byte : bytes)
            time = send_byte(time, byte);
        bus_lines.pull_at(time, PIN_ATN, false);
        if (*bytes.begin() == TALK)
        {
            // The device takes over CLK
            bus_lines.pull_at(time + 50, PIN_DATA, true);
            bus_lines.pull_at(time + 50, PIN_CLK, false);
        }
        run(time + 300);
    }

    // A byte for the listening device, with ATN high.
    void send_data(uint8_t byte) { run(send_byte(0, byte)); }

    // ATN goes low and high again with no address byte in between.
    void pulse_atn(uint32_t length)
    {
        bus_lines.pull_at(0, PIN_ATN, true);
        bus_lines.pull_at(length, PIN_ATN, false);
        run(length + 200);
    }

private:
    IECBusHandler handler{PIN_ATN, PIN_CLK, PIN_DATA};

    // Returns the time at which the next byte can start.
    static uint32_t send_byte(uint32_t time, uint8_t byte)
    {
        bus_lines.pull_at(time, PIN_CLK, false);
        time += 60;
        for (uint8_t mask = 1; mask != 0; mask <<= 1)
        {
            bus_lines.pull_at(time, PIN_CLK, true);
            bus_lines.pull_at(time + 20, PIN_DATA, (byte & mask) == 0);
            bus_lines.pull_at(time + 60, PIN_CLK, false);
            time += 120;
        }
        bus_lines.pull_at(time, PIN_CLK, true);
        bus_lines.pull_at(time, PIN_DATA, false);
        return time + 300;
    }

    void run(uint32_t length)
    {
        uint32_t start = bus_lines.now;
        while (bus_lines.now - start < length)
            handler.task();
    }
};

// Less than the 100us the handler waits before it looks for a command, and more, with CLK
// still held low
constexpr uint32_t PULSE_LENGTHS[] = {50, 500};

} // namespace

void setUp(void) {}
void tearDown(void) {}

void test_listening_device_goes_on_after_atn_without_command(void)
{
    for (uint32_t length : PULSE_LENGTHS)
    {
        Bus bus;
        bus.send_command({LISTEN, DATA_CHANNEL});
        TEST_ASSERT_TRUE(bus.device.is_listening);

        bus.pulse_atn(length);
        TEST_ASSERT_TRUE(bus_lines.device_pulls(PIN_DATA));
        TEST_ASSERT_FALSE(bus_lines.device_pulls(PIN_CLK));

        bus.send_data(0xA5);
        TEST_ASSERT_EQUAL_HEX8(0xA5, bus.device.received);

        bus.send_command({UNLISTEN});
        TEST_ASSERT_FALSE(bus.device.is_listening);
        TEST_ASSERT_FALSE(bus_lines.device_pulls(PIN_DATA));
    }
}

void test_talking_device_releases_lines_after_atn_without_command(void)
{
    for (uint32_t length : PULSE_LENGTHS)
    {
        Bus bus;
        bus.send_command({TALK, DATA_CHANNEL});
        TEST_ASSERT_TRUE(bus.device.is_talking);
        TEST_ASSERT_TRUE(bus_lines.device_pulls(PIN_CLK));

        bus.pulse_atn(length);
        TEST_ASSERT_FALSE(bus_lines.device_pulls(PIN_DATA));
        TEST_ASSERT_FALSE(bus_lines.device_pulls(PIN_CLK));

        bus.send_command({UNTALK});
        TEST_ASSERT_FALSE(bus.device.is_talking);

        bus.send_command({TALK, DATA_CHANNEL});
        TEST_ASSERT_TRUE(bus_lines.device_pulls(PIN_CLK));
    }
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_listening_device_goes_on_after_atn_without_command);
    RUN_TEST(test_talking_device_releases_lines_after_atn_without_command);
    return UNITY_END();
}
