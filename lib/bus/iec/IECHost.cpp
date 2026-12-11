// -----------------------------------------------------------------------------
// IECHost.cpp — Commodore IEC serial bus master for Meatloaf
//
// Uses IECBusHandler's private pin/wait/timer methods (via friend access) so
// all bus-line timing goes through the same code paths as device mode.
// ATN interrupt is disabled for the duration of every host operation.
// -----------------------------------------------------------------------------

#include "IECHost.h"

#if defined(ARDUINO)
#include <Arduino.h>
#elif defined(ESP_PLATFORM)
#include "../../../include/esp-idf-arduino.h"
#endif

#include <string.h>
#include <stdlib.h>

// ---------------------------------------------------------------------------
// P_ATN flag value — matches the file-local define in IECBusHandler.cpp.
// We keep m_bus.m_flags in sync so IECBusHandler::waitPinCLK/DATA correctly
// avoid treating our own ATN assertion as a spurious ATN change.
// ---------------------------------------------------------------------------
static constexpr uint8_t HOST_P_ATN = 0x80;

// ---------------------------------------------------------------------------
// Cycle-counted timer for JiffyDOS sampling (needs ~1 µs precision).
// Mirrors the timer_* macros in IECBusHandler.cpp.
// ---------------------------------------------------------------------------
#if defined(ESP_PLATFORM)

#if ESP_IDF_VERSION < ESP_IDF_VERSION_VAL(5, 0, 0)
#include "esp_clk.h"
#define esp_cpu_cycle_count_t uint32_t
#define esp_cpu_get_cycle_count  esp_cpu_get_ccount
#define esp_rom_get_cpu_ticks_per_us() (esp_clk_cpu_freq() / 1000000)
#endif

static DRAM_ATTR uint32_t h_timer_start;
static DRAM_ATTR uint32_t h_cycles_per_us_div2;

#define H_TIMER_INIT()      h_cycles_per_us_div2 = esp_rom_get_cpu_ticks_per_us() / 2
#define H_TIMER_RESET()     h_timer_start = esp_cpu_get_cycle_count()
#define H_WAIT_UNTIL(us)  { uint32_t _to = (uint32_t)((us)*2) * h_cycles_per_us_div2; \
                             while ((esp_cpu_get_cycle_count() - h_timer_start) < _to); }

#else  // non-ESP32 fallback

static unsigned long h_timer_start;
#define H_TIMER_INIT()
#define H_TIMER_RESET()    h_timer_start = micros()
#define H_WAIT_UNTIL(us)   while ((micros() - h_timer_start) < (unsigned long)(us))

#endif

// ---------------------------------------------------------------------------
// Constructor
// ---------------------------------------------------------------------------

IECHost::IECHost(IECBusHandler& bus)
    : m_bus(bus), m_wasATNEnabled(false), m_deadlineMs(2000), m_startedUs(0),
      m_lastError(nullptr), m_lastLevels(0)
{
    H_TIMER_INIT();
}

void IECHost::fail(const char* why)
{
    m_lastError = why;
    m_lastLevels = (m_bus.readPinATN()  ? 0 : 1)
                 | (m_bus.readPinCLK()  ? 0 : 2)
                 | (m_bus.readPinDATA() ? 0 : 4);
}

// ---------------------------------------------------------------------------
// Host mode entry / exit
// ---------------------------------------------------------------------------

void IECHost::enterHostMode()
{
    m_startedUs = micros();   // this transaction's deadline starts here
    m_wasATNEnabled = m_bus.isATNInterruptEnabled();
    m_bus.setATNInterruptEnabled(false);
    m_bus.setHostMode(true);
}

void IECHost::exitHostMode()
{
    // Release CLK and DATA: a failed transfer can leave one of them driven LOW,
    // which loads the bus until the C64 happens to use it again.
    m_bus.writePinCLK(true);
    m_bus.writePinDATA(true);
    m_bus.setHostMode(false);
    m_bus.setATNInterruptEnabled(m_wasATNEnabled);
}

// ---------------------------------------------------------------------------
// atnTest — assert ATN, hold it, and read the lines back.
//
// Does not wait for a device to acknowledge: the point is to see whether the
// board drives ATN at all. If the bus was already busy the levels cannot be
// trusted, so that is reported too rather than refused.
// ---------------------------------------------------------------------------

IECLineLevels IECHost::atnTest(uint32_t holdMs)
{
    IECLineLevels levels;
    levels.idle = false;
    levels.atn = levels.clk = levels.data = false;

    enterHostMode();
    levels.idle = m_bus.readPinATN() && m_bus.readPinCLK();

    hAssertATN();
    m_bus.writePinCLK(true);    // release CLK, so only ATN is driven
    m_bus.writePinDATA(true);

    // How long the device(s) take to pull DATA low. The IEC standard allows
    // 1 ms, so anything slower means the acknowledge is late or missing.
    uint32_t t0 = micros();
    levels.ackUs = waitPinDataLow(holdMs * 1000u)
                       ? (uint32_t)(micros() - t0) : 0xFFFFFFFFu;

    delay(holdMs);

    levels.atn  = !m_bus.readPinATN();
    levels.clk  = !m_bus.readPinCLK();
    levels.data = !m_bus.readPinDATA();

    hReleaseATN();
    exitHostMode();

    return levels;
}

bool IECHost::deadlineExpired() const
{
    return (uint32_t)(micros() - m_startedUs) > (m_deadlineMs * 1000u);
}

// ---------------------------------------------------------------------------
// ATN line control
//
// IECBusHandler treats ATN as INPUT (it's a C64 output in device mode).
// In host mode we drive it: OUTPUT+LOW = asserted, INPUT = released.
// We also update m_flags so IECBusHandler's waitPin* ATN-change checks work.
// ---------------------------------------------------------------------------

void IECHost::hAssertATN()
{
#ifdef IEC_SPLIT_ATN
    if (m_bus.m_pinATNout == 0xFF) return;
#if defined(IEC_USE_INVERTED_LINE_DRIVERS)
    digitalWrite(m_bus.m_pinATNout, HIGH);
#else
    digitalWrite(m_bus.m_pinATNout, LOW);
#endif
#else
    digitalWrite(m_bus.m_pinATN, LOW);
    pinMode(m_bus.m_pinATN, OUTPUT);
#endif
    m_bus.m_flags |= HOST_P_ATN;
    delayMicroseconds(10);
}

void IECHost::hReleaseATN()
{
#ifdef IEC_SPLIT_ATN
    if (m_bus.m_pinATNout == 0xFF) return;
#if defined(IEC_USE_INVERTED_LINE_DRIVERS)
    digitalWrite(m_bus.m_pinATNout, LOW);
#else
    digitalWrite(m_bus.m_pinATNout, HIGH);
#endif
#else
    pinMode(m_bus.m_pinATN, INPUT);
#endif
    m_bus.m_flags &= ~HOST_P_ATN;
    delayMicroseconds(20);   // Tbb: ≥20 µs before first CLK transition
}

// ---------------------------------------------------------------------------
// waitPinDataLow / waitPinDataHigh — read DATA directly, with a timeout.
//
// IECBusHandler::waitPinDATA() returns true for DATA LOW whenever we hold ATN
// (it assumes a device only sees DATA LOW on an ATN edge). Our host mode holds
// ATN, so that function cannot be used to see a listener acknowledge.
// ---------------------------------------------------------------------------

bool IECHost::waitPinDataLow(uint16_t timeoutUs)
{
    uint32_t start = micros();
    while (m_bus.readPinDATA())
        if ((uint32_t)(micros() - start) > (uint32_t)timeoutUs) return false;
    return true;
}

bool IECHost::waitPinDataHigh(uint16_t timeoutUs)
{
    uint32_t start = micros();
    while (!m_bus.readPinDATA())
        if ((uint32_t)(micros() - start) > (uint32_t)timeoutUs) return false;
    return true;
}

// ---------------------------------------------------------------------------
// hBeginATN — assert ATN and wait for any device to acknowledge (DATA LOW).
// Returns false immediately if another bus master holds ATN, or if nothing
// responds within 1 ms. ATN stays LOW on return; caller must hReleaseATN().
//
// CLK is left RELEASED while ATN goes LOW: a device answers ATN by pulling
// DATA LOW, and a measured 1541 releases it again as soon as it sees CLK high.
// Holding CLK LOW here hides that acknowledge (see hSendByte, which pulls CLK
// to start the first command byte).
// ---------------------------------------------------------------------------

bool IECHost::hBeginATN()
{
#ifdef IEC_SPLIT_ATN
    if (m_bus.m_pinATNout == 0xFF)
        return false;
#endif
    // Release our own lines first: a byte transfer leaves CLK LOW, and the
    // open-drain lines need a moment to rise.
    m_bus.writePinCLK(true);
    m_bus.writePinDATA(true);
    delayMicroseconds(50);

    // ATN LOW means another master is using the bus. CLK LOW alone does not:
    // a C64 holds CLK low from reset, and a talker we addressed holds it low
    // between its bytes. scanBus() checks CLK once, when the bus must be idle.
    if (!m_bus.readPinATN()) {
        fail("another bus master holds ATN low");
        return false;
    }

    hAssertATN();

    if (!waitPinDataLow(1000)) {
        fail("no device pulled DATA low after ATN");
        hReleaseATN();
        m_bus.writePinCLK(true);
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// hSendByte — host sends one byte (host drives CLK).
//
// This is the sender side of IECBusHandler::receiveIECByteATN():
//   1. Release CLK ("ready"), wait for the listener to release DATA (HIGH)
//      = "ready for data".
//   2. For EOI, keep CLK HIGH: the listener waits 200 µs, then pulls DATA LOW
//      for 80 µs to say it saw the EOI.
//   3. CLK LOW = "ready to send", then 8 bits LSB first: DATA changes while
//      CLK is LOW, and CLK HIGH is the edge at which the listener reads it.
//   4. Release DATA and wait for DATA LOW = the byte was taken.
// ---------------------------------------------------------------------------

bool IECHost::hSendByte(uint8_t data, bool eoi)
{
    // Step 1: release CLK, wait for every listener to release DATA. A receiver
    // may hold DATA up to 1 ms after the previous byte, and a 1541 that has
    // just been told to TALK takes longer than that to release it.
    m_bus.writePinCLK(true);
    if (!waitPinDataHigh(20000)) {
        fail("listener did not release DATA before the byte");
        return false;
    }

    // Step 2: EOI is CLK staying HIGH longer than 200 µs
    if (eoi) {
        if (!waitPinDataLow(1000))  return false;   // DATA LOW = EOI seen
        if (!waitPinDataHigh(1000)) return false;   // the 80 µs pulse ended
    }

    // Step 3: CLK LOW = data not valid. Hold it for 60 µs before the first
    // bit: the listener waits for this CLK LOW as its "ready to send" edge, so
    // a shorter pulse can be missed and every bit then shifts by one.
    m_bus.writePinCLK(false);
    m_bus.writePinDATA(true);
    if (!m_bus.waitTimeout(60)) { fail("ATN changed before the first bit"); return false; }

    for (uint8_t i = 0; i < 8; i++) {
        // Place the bit while CLK is LOW and give it 60 µs to settle: the
        // listener reads DATA right after the CLK edge, and a bit that changes
        // with the edge can be read as the previous value.
        m_bus.writePinDATA((data & 1) != 0);
        data >>= 1;
        if (!m_bus.waitTimeout(60)) { fail("ATN changed during the byte"); return false; }

        m_bus.writePinCLK(true);                  // CLK HIGH = data valid
        if (!m_bus.waitTimeout(60)) { fail("ATN changed during the byte"); return false; }

        m_bus.writePinCLK(false);                 // CLK LOW = data not valid
        // Release DATA after each bit. DATA then reads HIGH between bits, so a
        // LOW later is a real acknowledge and not our own last bit still falling.
        m_bus.writePinDATA(true);
        if (!m_bus.waitTimeout(60)) { fail("ATN changed during the byte"); return false; }
    }

    // Step 4: the listener pulls DATA LOW to acknowledge receipt
    if (!waitPinDataLow(1000)) {
        fail("listener did not acknowledge the byte");
        return false;
    }

    return true;
}

// ---------------------------------------------------------------------------
// hRecvByte — host receives one byte from a talking device (device drives CLK).
//
// This is the receiver side of IECBusHandler::transmitIECByte():
//   1. Wait for the talker to release CLK = "ready to send".
//   2. Release DATA = "ready for data".
//   3. The talker pulls CLK within 200 µs ("data not valid"). If it does not,
//      this is the last byte (EOI): pull DATA for 60 µs to acknowledge.
//   4. 8 bits LSB first: DATA is valid while CLK is released.
//   5. Pull DATA = "busy, data accepted".
// ---------------------------------------------------------------------------

bool IECHost::hRecvByte(uint8_t& data, bool& eoi)
{
    eoi = false;

    // Step 1: wait for CLK to be released. The talker may need milliseconds
    // after being addressed before it has the first byte ready.
    if (!m_bus.waitPinCLK(true, 5000)) {
        fail("talker never released CLK");
        return false;
    }

    // Step 2: release DATA = ready for data
    m_bus.writePinDATA(true);

    // Step 3: the talker pulls CLK, or delays to signal EOI. The delay is
    // 200-256 µs (a longer one at >512 µs means an empty stream), so wait
    // past 256 µs before this is read as EOI.
    if (!m_bus.waitPinCLK(false, 350)) {
        eoi = true;
        m_bus.writePinDATA(false);          // acknowledge EOI
        if (!m_bus.waitTimeout(60)) return false;
        m_bus.writePinDATA(true);

        if (!m_bus.waitPinCLK(false, 5000)) {
            fail("talker did not pull CLK after the EOI acknowledge");
            return false;
        }
    }

    // Step 4: 8 bits, LSB first. A bit is valid while CLK is released.
    data = 0;
    for (uint8_t i = 0; i < 8; i++) {
        if (!m_bus.waitPinCLK(true, 5000)) {
            fail("talker did not release CLK for a bit");
            return false;
        }
        data >>= 1;
        if (m_bus.readPinDATA()) data |= 0x80;

        if (!m_bus.waitPinCLK(false, 5000)) {
            fail("talker did not pull CLK after a bit");
            return false;
        }
    }

    // Step 5: pull DATA = "busy" (data accepted)
    m_bus.writePinDATA(false);
    return true;
}

// ---------------------------------------------------------------------------
// hJiffyRecvByte — JiffyDOS C64-side receive (host receives from device).
//
// Mirrors the HOST perspective of IECBusHandler::transmitJiffyByte:
//   Device releases CLK HIGH = "ready to send"
//   Host releases DATA HIGH  = "ready to receive" → starts device timer
//   Device outputs 2 bits simultaneously on CLK+DATA at precise intervals
//   Host samples at ~16, 27, 39, 50 µs from DATA HIGH
//   At ~61 µs: CLK HIGH = EOI, DATA HIGH = error
//   Host pulls DATA LOW to acknowledge
// ---------------------------------------------------------------------------

bool IRAM_ATTR IECHost::hJiffyRecvByte(uint8_t& data, bool& eoi)
{
    eoi = false;
    data = 0;

    H_TIMER_INIT();

    portDISABLE_INTERRUPTS();

    // Wait for device to release CLK HIGH ("ready to send")
    // Device holds CLK LOW until it has data ready.
    // Use a generous timeout (5 ms) in case the device is slow.
    {
        uint32_t t0 = micros();
        while (!m_bus.readPinCLK()) {
            if (!m_bus.readPinATN()) { portENABLE_INTERRUPTS(); return false; }
            if ((micros() - t0) > 5000) { portENABLE_INTERRUPTS(); return false; }
        }
    }

    // Release DATA HIGH = "ready to receive"
    // This starts the device's timer — from this moment on, timing is critical.
    m_bus.writePinDATA(true);
    H_TIMER_RESET();

    // The device sets bits 0,1 on CLK,DATA immediately after DATA goes HIGH.
    // We sample at ~16 µs.
    H_WAIT_UNTIL(16);
    if (!m_bus.readPinCLK())  data |= (1 << 0);
    if (!m_bus.readPinDATA()) data |= (1 << 1);

    // Bits 2, 3 at ~27 µs
    H_WAIT_UNTIL(27);
    if (!m_bus.readPinCLK())  data |= (1 << 2);
    if (!m_bus.readPinDATA()) data |= (1 << 3);

    // Bits 4, 5 at ~39 µs
    H_WAIT_UNTIL(39);
    if (!m_bus.readPinCLK())  data |= (1 << 4);
    if (!m_bus.readPinDATA()) data |= (1 << 5);

    // Bits 6, 7 at ~50 µs
    H_WAIT_UNTIL(50);
    if (!m_bus.readPinCLK())  data |= (1 << 6);
    if (!m_bus.readPinDATA()) data |= (1 << 7);

    // EOI / more / error status at ~61 µs:
    //   CLK=LOW,  DATA=HIGH → more data follows
    //   CLK=HIGH, DATA=LOW  → EOI (last byte)
    //   CLK=HIGH, DATA=HIGH → error
    H_WAIT_UNTIL(61);
    bool clk_hi = m_bus.readPinCLK();
    bool dat_hi = m_bus.readPinDATA();
    eoi = (clk_hi && !dat_hi);

    // Acknowledge: pull DATA LOW
    m_bus.writePinDATA(false);

    portENABLE_INTERRUPTS();

    // Error: CLK=HIGH, DATA=HIGH
    if (clk_hi && dat_hi) return false;

    return true;
}

// ---------------------------------------------------------------------------
// hJiffySendByte — JiffyDOS C64-side send (host sends to listening device).
//
// Mirrors the HOST perspective of IECBusHandler::receiveJiffyByte:
//   Device releases DATA HIGH = "ready for data"
//   Host releases CLK HIGH    = "ready to send" → starts device timer
//   Host outputs 2 bits simultaneously on CLK+DATA at precise intervals
//   (note: bit ordering differs from receive — this is how the 1541 ROM does it)
//   At ~64 µs: EOI is signaled on CLK (HIGH = EOI)
//   Device acknowledges at ~83 µs by pulling DATA LOW
// ---------------------------------------------------------------------------

bool IRAM_ATTR IECHost::hJiffySendByte(uint8_t data, bool eoi)
{
    H_TIMER_INIT();

    portDISABLE_INTERRUPTS();

    // Wait for device to release DATA HIGH = "ready for data"
    {
        uint32_t t0 = micros();
        while (!m_bus.readPinDATA()) {
            if (!m_bus.readPinATN()) { portENABLE_INTERRUPTS(); return false; }
            if ((micros() - t0) > 5000) { portENABLE_INTERRUPTS(); return false; }
        }
    }

    // Release CLK HIGH = "ready to send"
    // This starts the device's timer.
    m_bus.writePinCLK(true);
    H_TIMER_RESET();

    // Device reads pairs at 14, 27, 38, 51 µs from CLK HIGH.
    // Bit ordering (from 1541 JiffyDOS ROM FC51–FC6B):
    //   bits 4,5 at ~14 µs
    //   bits 6,7 at ~27 µs
    //   bits 3,1 at ~38 µs
    //   bits 2,0 at ~51 µs

    // Bits 4, 5 — set before 14 µs
    m_bus.writePinCLK((data >> 4) & 1);
    m_bus.writePinDATA((data >> 5) & 1);
    H_WAIT_UNTIL(14);

    // Bits 6, 7 — set before 27 µs
    m_bus.writePinCLK((data >> 6) & 1);
    m_bus.writePinDATA((data >> 7) & 1);
    H_WAIT_UNTIL(27);

    // Bits 3, 1 — set before 38 µs
    m_bus.writePinCLK((data >> 3) & 1);
    m_bus.writePinDATA((data >> 1) & 1);
    H_WAIT_UNTIL(38);

    // Bits 2, 0 — set before 51 µs
    m_bus.writePinCLK((data >> 2) & 1);
    m_bus.writePinDATA((data >> 0) & 1);
    H_WAIT_UNTIL(51);

    // EOI signal at ~61 µs: CLK HIGH = EOI, CLK LOW = more data
    m_bus.writePinCLK(eoi);
    m_bus.writePinDATA(true);   // release DATA
    H_WAIT_UNTIL(64);

    portENABLE_INTERRUPTS();

    // Wait for device to acknowledge (DATA LOW)
    if (!m_bus.waitPinDATA(LOW, 1000)) return false;

    return true;
}

// ---------------------------------------------------------------------------
// probeDevice — detect whether a device with address devnr is on the bus.
//
// IEC listener-based probe:
//   1. Assert ATN; all devices acknowledge by pulling DATA LOW.
//      If nothing responds, the bus is empty — return false immediately.
//   2. Send LISTEN | devnr under ATN to address the specific device.
//   3. Release ATN.
//   4. Check DATA: the addressed listener holds DATA LOW (listener holdoff).
//      Unaddressed devices release DATA.  DATA LOW → device present.
//   5. Broadcast UNLISTEN under ATN to release the listener cleanly.
// ---------------------------------------------------------------------------

bool IECHost::probeDevice(uint8_t devnr)
{
    enterHostMode();

    // Assert ATN; if no device responds within 1 ms the bus is empty
    if (!hBeginATN()) {
        exitHostMode();
        return false;
    }

    // Address the specific device as a listener under ATN
    bool ok = hSendByte(IEC_CMD_LISTEN | (devnr & 0x1F), false);

    // With ATN HIGH, unaddressed devices release DATA and the one we just
    // addressed pulls it LOW ("I am here") until UNLISTEN. The drive's DOS is
    // not instant, so poll rather than sampling once.
    hReleaseATN();
    bool present = false;
    if (ok) {
        // Let the devices we did not address release DATA (a 1541 keeps it up
        // to ~150 µs) before this can be read as an answer for this ID.
        delayMicroseconds(300);
        present = waitPinDataLow(20000);
        if (!present)
            fail("no device kept DATA low for this address");
    }

    // UNLISTEN — broadcast cleanup so the listener is released
    if (hBeginATN())
        hSendByte(IEC_CMD_UNLISTEN, false);
    hReleaseATN();

    exitHostMode();

    if (present) {
        auto it = m_devices.find(devnr);
        if (it != m_devices.end()) {
            it->second.present  = true;
            it->second.protocol = IEC_HOST_PROT_NONE;
            // Future: run JiffyDOS / SpeedDOS / DolphinDOS protocol negotiation here
        }
    }

    return present;
}

// ---------------------------------------------------------------------------
// identify — ask a device what it is.
//
// The answer to "UI" on the command channel is the status line, e.g.
// "73,CBM DOS V2.6 1541,00,00" from a 1541 or "73,CMD HD,00,00" from a CMD
// unit. Addresses below the disk range never get the command: a CBM printer
// PRINTS whatever arrives on its data channel, so a probe written to one would
// appear on paper. Those IDs are reported as printers and left alone.
// ---------------------------------------------------------------------------

bool IECHost::identify(uint8_t devnr)
{
    auto it = m_devices.find(devnr);
    if (it == m_devices.end())
    {
        IECDeviceInfo fresh;
        memset(&fresh, 0, sizeof(fresh));
        it = m_devices.insert(std::make_pair(devnr, fresh)).first;
    }

    IECDeviceInfo& info = it->second;
    info.kind       = IEC_KIND_UNKNOWN;
    info.status[0]  = '\0';
    info.statusCode = 0xFF;
    m_lastError     = nullptr;   // so a failure here reports its own reason

    if (devnr < IEC_DEV_DISK_MIN)
    {
        info.kind = IEC_KIND_PRINTER;
        return false;
    }

    if (!sendCommand(devnr, "UI", 2)) {
        fail("the device did not accept the UI command");
        return false;
    }

    // 255, not sizeof(buf): the length is a uint8_t and 256 would wrap to 0.
    char buf[sizeof(info.status)];
    uint8_t len = readStatus(devnr, buf, (uint8_t)(sizeof(buf) - 1));
    if (len == 0) {
        if (m_lastError == nullptr)
            fail("the device did not return a status line");
        return false;
    }

    IECDeviceIdentity id;
    if (!iecParseIdentity(buf, &id))
        return false;

    memcpy(info.status, buf, sizeof(info.status));
    info.status[sizeof(info.status) - 1] = '\0';
    info.statusCode = id.code;
    info.kind       = (uint8_t) id.kind;

    return true;
}

// ---------------------------------------------------------------------------
// isBusConnected
// ---------------------------------------------------------------------------

bool IECHost::isBusConnected()
{
    return m_bus.isResetPinIdle();
}

// ---------------------------------------------------------------------------
// scanBus
// ---------------------------------------------------------------------------

int IECHost::scanBus(uint8_t fromDevnr, uint8_t toDevnr, bool* truncated)
{
    if (truncated) *truncated = false;

    if (!isBusConnected())
        return -1;

    // Take the bus only while it is idle. CLK counts here: a C64 holds it low
    // after reset and no transfer can clock until it releases the line.
    if (!m_bus.readPinATN() || !m_bus.readPinCLK()) {
        fail("the bus is not idle (ATN or CLK is held low)");
        return 0;
    }

    int found = 0;
    for (uint8_t d = fromDevnr; d <= toDevnr; d++)
    {
        // Another master using the bus (a C64 mid-transfer) makes a probe
        // useless: hBeginATN() refuses and the ID would be reported as absent.
        // The line level is only trusted once a device has answered, because a
        // bus with nothing on it has no pull-ups and can read low on its own.
        if (found > 0 && !m_bus.readPinATN())
        {
            if (truncated) *truncated = true;
            break;
        }

        // Pre-populate entry so probeDevice can update protocol field
        IECDeviceInfo info;
        memset(&info, 0, sizeof(info));
        info.present   = false;
        info.protocol  = IEC_HOST_PROT_NONE;
        info.statusCode = 0xFF;
        m_devices[d] = info;

        if (probeDevice(d)) {
            m_devices[d].present = true;
            identify(d);
            found++;
        }
    }
    return found;
}

// ---------------------------------------------------------------------------
// initDevice
// ---------------------------------------------------------------------------

bool IECHost::initDevice(uint8_t devnr)
{
    if (devnr == 0) {
        bool allOk = true;
        for (auto& kv : m_devices)
            if (kv.second.present)
                allOk &= initDevice(kv.first);
        return allOk;
    }

    bool ok = sendCommand(devnr, "I0", 2);
    if (ok) {
        auto it = m_devices.find(devnr);
        if (it != m_devices.end())
            it->second.initialized = true;

        char buf[256];
        uint8_t len = readStatus(devnr, buf, (uint8_t)(sizeof(buf) - 1));
        if (len > 0 && it != m_devices.end()) {
            strncpy(it->second.status, buf, sizeof(it->second.status) - 1);
            it->second.status[sizeof(it->second.status) - 1] = '\0';
            it->second.statusCode = (uint8_t)atoi(buf);
        }
    }
    return ok;
}

// ---------------------------------------------------------------------------
// sendCommand — send a CBM-DOS command string to channel 15.
//
//   [ATN] LISTEN|devnr, OPEN|15  [/ATN]
//   [data] cmd bytes              [/data]
//   [ATN] UNLISTEN               [/ATN]
// ---------------------------------------------------------------------------

bool IECHost::sendCommand(uint8_t devnr, const char* cmd, uint8_t len)
{
    if (len == 0) len = (uint8_t)strlen(cmd);

    enterHostMode();

    if (!hBeginATN()) { exitHostMode(); return false; }

    bool ok = hSendByte(IEC_CMD_LISTEN | (devnr & 0x1F), false);
    if (ok) ok = hSendByte(IEC_CMD_OPEN | IEC_CHANNEL_CMD, false);

    hReleaseATN();

    for (uint8_t i = 0; i < len && ok; i++)
        ok = hSendByte((uint8_t)cmd[i], (i == len - 1));

    // UNLISTEN
    if (hBeginATN())
        hSendByte(IEC_CMD_UNLISTEN, false);
    hReleaseATN();
    m_bus.writePinCLK(true);
    m_bus.writePinDATA(true);

    exitHostMode();
    return ok;
}

// ---------------------------------------------------------------------------
// readStatus — read status string from channel 15.
// Uses the device's negotiated protocol for the data phase.
// ---------------------------------------------------------------------------

uint8_t IECHost::readStatus(uint8_t devnr, char* buf, uint8_t bufSize)
{
    if (bufSize == 0) return 0;

    enterHostMode();

    if (!hBeginATN()) { exitHostMode(); return 0; }

    bool ok = hSendByte(IEC_CMD_TALK | (devnr & 0x1F), false);
    if (!ok && m_lastError == nullptr)
        fail("the device refused TALK");

    if (ok) {
        ok = hSendByte(IEC_CMD_REOPEN | IEC_CHANNEL_CMD, false);
        if (!ok && m_lastError == nullptr)
            fail("the device refused the talk secondary address");
    }

    // Turn-around: release ATN, host releases CLK, device takes CLK as talker
    hReleaseATN();

    if (!ok) {
        m_bus.writePinCLK(true);
        m_bus.writePinDATA(true);
        exitHostMode();
        return 0;
    }

    // Role reversal: the new talker waits for CLK HIGH and DATA LOW from us
    m_bus.writePinDATA(false);
    m_bus.writePinCLK(true);

    // Wait for the device to pull CLK LOW (talker turn-around, ≤80 µs)
    if (!m_bus.waitPinCLK(false, 1000)) {
        fail("no talker turn-around after TALK");
        m_bus.writePinDATA(true);
        exitHostMode();
        return 0;
    }

    // Determine which receive function to use
    uint8_t prot = IEC_HOST_PROT_NONE;
    {
        auto it = m_devices.find(devnr);
        if (it != m_devices.end())
            prot = it->second.protocol;
    }

    uint8_t count = 0;
    bool eoi = false;

    // A status line always ends with CR, so this reads until CR rather than
    // until EOI: a talker that is slow between bytes must not end the line.
    while (count < (uint8_t)(bufSize - 1)) {
        if (deadlineExpired()) break;
        uint8_t byte;
        bool recvOk;

        if (prot == IEC_HOST_PROT_JIFFY)
            recvOk = hJiffyRecvByte(byte, eoi);
        else
            recvOk = hRecvByte(byte, eoi);

        if (!recvOk) break;
        if (byte == 0x0D) break;  // CR = end of status string
        buf[count++] = (char)byte;
    }
    buf[count] = '\0';

    if (count == 0)
        fail("the talker sent no data");

    // UNTALK
    if (hBeginATN())
        hSendByte(IEC_CMD_UNTALK, false);
    hReleaseATN();
    m_bus.writePinCLK(true);
    m_bus.writePinDATA(true);

    exitHostMode();
    return count;
}

// ---------------------------------------------------------------------------
// cmdOpen — full OPEN sequence
//   [ATN] LISTEN|devnr, OPEN|ch  [/ATN]  [data] filename  [/data]  [ATN] UNLISTEN [/ATN]
// ---------------------------------------------------------------------------

bool IECHost::cmdOpen(uint8_t devnr, uint8_t channel,
                      const char* filename, uint8_t nameLen)
{
    enterHostMode();

    if (!hBeginATN()) { exitHostMode(); return false; }

    bool ok = hSendByte(IEC_CMD_LISTEN | (devnr & 0x1F), false);
    if (ok) ok = hSendByte(IEC_CMD_OPEN | (channel & 0x0F), false);

    hReleaseATN();

    for (uint8_t i = 0; i < nameLen && ok; i++)
        ok = hSendByte((uint8_t)filename[i], (i == nameLen - 1));

    if (hBeginATN())
        hSendByte(IEC_CMD_UNLISTEN, false);
    hReleaseATN();
    m_bus.writePinCLK(true);
    m_bus.writePinDATA(true);

    exitHostMode();
    return ok;
}

// ---------------------------------------------------------------------------
// cmdClose — LISTEN|devnr, CLOSE|ch, UNLISTEN  (all under one ATN assertion)
// ---------------------------------------------------------------------------

bool IECHost::cmdClose(uint8_t devnr, uint8_t channel)
{
    enterHostMode();

    if (!hBeginATN()) { exitHostMode(); return false; }

    bool ok = hSendByte(IEC_CMD_LISTEN  | (devnr   & 0x1F), false);
    if (ok) ok = hSendByte(IEC_CMD_CLOSE  | (channel & 0x0F), false);
    if (ok) ok = hSendByte(IEC_CMD_UNLISTEN,                   false);

    hReleaseATN();
    m_bus.writePinCLK(true);
    m_bus.writePinDATA(true);

    exitHostMode();
    return ok;
}

// ---------------------------------------------------------------------------
// Public high-level I/O
// ---------------------------------------------------------------------------

bool IECHost::openForWrite(uint8_t devnr, uint8_t channel, const char* filename)
{
    return cmdOpen(devnr, channel, filename, (uint8_t)strlen(filename));
}

bool IECHost::writeData(uint8_t devnr, uint8_t channel,
                        const uint8_t* data, uint8_t len)
{
    if (len == 0) return true;

    enterHostMode();

    if (!hBeginATN()) { exitHostMode(); return false; }

    bool ok = hSendByte(IEC_CMD_LISTEN | (devnr   & 0x1F), false);
    if (ok) ok = hSendByte(IEC_CMD_REOPEN | (channel & 0x0F), false);

    hReleaseATN();

    // Determine protocol
    uint8_t prot = IEC_HOST_PROT_NONE;
    {
        auto it = m_devices.find(devnr);
        if (it != m_devices.end()) prot = it->second.protocol;
    }

    for (uint8_t i = 0; i < len && ok; i++) {
        if (deadlineExpired()) { ok = false; break; }
        bool isLast = (i == len - 1);
        if (prot == IEC_HOST_PROT_JIFFY)
            ok = hJiffySendByte(data[i], isLast);
        else
            ok = hSendByte(data[i], isLast);
    }

    if (hBeginATN())
        hSendByte(IEC_CMD_UNLISTEN, false);
    hReleaseATN();
    m_bus.writePinCLK(true);
    m_bus.writePinDATA(true);

    exitHostMode();
    return ok;
}

bool IECHost::openForRead(uint8_t devnr, uint8_t channel, const char* filename)
{
    return cmdOpen(devnr, channel, filename, (uint8_t)strlen(filename));
}

uint8_t IECHost::readData(uint8_t devnr, uint8_t channel,
                           uint8_t* buf, uint8_t bufSize, bool& eoi)
{
    eoi = false;
    if (bufSize == 0) return 0;

    enterHostMode();

    if (!hBeginATN()) { exitHostMode(); return 0; }

    bool ok = hSendByte(IEC_CMD_TALK   | (devnr   & 0x1F), false);
    if (ok) ok = hSendByte(IEC_CMD_REOPEN | (channel & 0x0F), false);

    hReleaseATN();

    if (!ok) {
        m_bus.writePinCLK(true);
        m_bus.writePinDATA(true);
        exitHostMode();
        return 0;
    }

    // Role reversal: the new talker waits for CLK HIGH and DATA LOW from us
    m_bus.writePinDATA(false);
    m_bus.writePinCLK(true);

    if (!m_bus.waitPinCLK(false, 1000)) {
        m_bus.writePinDATA(true);
        exitHostMode();
        return 0;
    }

    uint8_t prot = IEC_HOST_PROT_NONE;
    {
        auto it = m_devices.find(devnr);
        if (it != m_devices.end()) prot = it->second.protocol;
    }

    uint8_t count = 0;
    while (!eoi && count < bufSize) {
        if (deadlineExpired()) break;
        uint8_t byte;
        bool recvOk;

        if (prot == IEC_HOST_PROT_JIFFY)
            recvOk = hJiffyRecvByte(byte, eoi);
        else
            recvOk = hRecvByte(byte, eoi);

        if (!recvOk) break;
        buf[count++] = byte;
    }

    // UNTALK
    if (hBeginATN())
        hSendByte(IEC_CMD_UNTALK, false);
    hReleaseATN();
    m_bus.writePinCLK(true);
    m_bus.writePinDATA(true);

    exitHostMode();
    return count;
}

bool IECHost::closeChannel(uint8_t devnr, uint8_t channel)
{
    return cmdClose(devnr, channel);
}

// ---------------------------------------------------------------------------
// resetBus — pulse the RESET line
// ---------------------------------------------------------------------------

void IECHost::resetBus()
{
#ifdef IEC_SPLIT_RESET
    if (m_bus.m_pinRESETout == 0xFF) return;
#if defined(IEC_USE_INVERTED_LINE_DRIVERS)
    digitalWrite(m_bus.m_pinRESETout, HIGH);
#else
    digitalWrite(m_bus.m_pinRESETout, LOW);
#endif
    delayMicroseconds(500);
#if defined(IEC_USE_INVERTED_LINE_DRIVERS)
    digitalWrite(m_bus.m_pinRESETout, LOW);
#else
    digitalWrite(m_bus.m_pinRESETout, HIGH);
#endif
#else
    if (m_bus.m_pinRESET == 0xFF) return;

    digitalWrite(m_bus.m_pinRESET, LOW);
    pinMode(m_bus.m_pinRESET, OUTPUT);
    delayMicroseconds(500);
    pinMode(m_bus.m_pinRESET, INPUT);
#endif
    for (int i = 0; i < 500; i++)
        delayMicroseconds(1000);  // 500 ms re-init wait
}
