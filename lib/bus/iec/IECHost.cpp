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
// Constructor
// ---------------------------------------------------------------------------

IECHost::IECHost(IECBusHandler& bus)
    : m_bus(bus), m_wasATNEnabled(false), m_deadlineMs(2000), m_startedUs(0),
      m_dataTrace(0), m_probeByTalk(false)
{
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

    m_bus.writePinATN(false);
    delayMicroseconds(10);
    m_bus.writePinCLK(true);    // release CLK, so only ATN is driven
    m_bus.writePinDATA(true);

    // How long the device(s) take to pull DATA low. The IEC standard allows
    // 1 ms, so anything slower means the acknowledge is late or missing.
    // waitPinDATA() takes a 16-bit timeout, so poll in 1 ms steps.
    uint32_t t0 = micros();
    levels.ackUs = 0xFFFFFFFFu;
    for (uint32_t waited = 0; waited < holdMs * 1000u; waited += 1000)
        if (m_bus.waitPinDATA(LOW, 1000))
        {
            levels.ackUs = (uint32_t)(micros() - t0);
            break;
        }

    delay(holdMs);

    levels.atn  = !m_bus.readPinATN();
    levels.clk  = !m_bus.readPinCLK();
    levels.data = !m_bus.readPinDATA();

    m_bus.endATNSequenceHost();
    exitHostMode();

    return levels;
}

bool IECHost::deadlineExpired() const
{
    return (uint32_t)(micros() - m_startedUs) > (m_deadlineMs * 1000u);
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
//   5. If DATA stays high, try the talker turn-around: only the device with
//      this number ever answers TALK by pulling CLK. A measured 1541 (JiffyDOS
//      5.0 ROM) does not keep DATA low after LISTEN, so step 4 alone reports
//      it missing.
//   6. Broadcast UNLISTEN (and UNTALK) under ATN to release the device.
// ---------------------------------------------------------------------------

bool IECHost::talkTurnaround(uint8_t devnr)
{
    if (!m_bus.beginATNSequenceHost()) return false;
    if (!m_bus.transmitIECByteHost(IEC_CMD_TALK | (devnr & 0x1F), false)) return false;
    m_bus.endATNSequenceHost();

    // Bus turn-around: the new receiver pulls DATA and releases CLK; the new
    // talker answers by pulling CLK. Nothing else on the bus does that.
    m_bus.writePinDATA(false);
    m_bus.writePinCLK(true);
    bool ok = m_bus.waitPinCLK(false, 5000);
    m_bus.writePinDATA(true);

    // UNTALK, so the drive stops talking again
    if (m_bus.beginATNSequenceHost())
        m_bus.transmitIECByteHost(IEC_CMD_UNTALK, false);
    m_bus.endATNSequenceHost();
    return ok;
}

bool IECHost::probeDevice(uint8_t devnr)
{
    enterHostMode();

    // Assert ATN; if no device responds within 1 ms the bus is empty
    if (!m_bus.beginATNSequenceHost()) {
        exitHostMode();
        return false;
    }

    // Address the specific device as a listener under ATN
    bool ok = m_bus.transmitIECByteHost(IEC_CMD_LISTEN | (devnr & 0x1F), false);

    // With ATN HIGH, unaddressed devices release DATA and the one we just
    // addressed pulls it LOW ("I am here") until UNLISTEN. The drive's DOS is
    // not instant, so poll rather than sampling once.
    m_bus.endATNSequenceHost();
    bool present = false;
    if (ok) {
        // Let the devices we did not address release DATA (a 1541 keeps it up
        // to ~150 µs) before this can be read as an answer for this ID.
        // Sample for ~1 ms: an addressed listener holds DATA low ("I am here")
        // and keeps it low until the next command. The trace shows when.
        delayMicroseconds(300);
        m_dataTrace = 0;
        for (uint8_t i = 0; i < 8; i++) {
            if (!m_bus.readPinDATA()) m_dataTrace |= (uint8_t)(1u << i);
            delayMicroseconds(150);
        }
        present = (m_dataTrace & 1) != 0;
        if (!present)
            m_bus.fail("no device kept DATA low for this address");
    }

    // A drive that released DATA at once is still present if it answers TALK.
    m_probeByTalk = false;
    if (!present) {
        present = talkTurnaround(devnr);
        m_probeByTalk = present;
        if (!present)
            m_bus.fail("no device kept DATA low for this address and none answered TALK");
    }

    // UNLISTEN — broadcast cleanup so the listener is released
    if (!m_probeByTalk && m_bus.beginATNSequenceHost())
        m_bus.transmitIECByteHost(IEC_CMD_UNLISTEN, false);
    m_bus.endATNSequenceHost();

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
    m_bus.clearLastError();      // so a failure here reports its own reason

    if (devnr < IEC_DEV_DISK_MIN)
    {
        info.kind = IEC_KIND_PRINTER;
        return false;
    }

    if (!sendCommand(devnr, "UI", 2)) {
        m_bus.fail("the device did not accept the UI command");
        return false;
    }

    // 255, not sizeof(buf): the length is a uint8_t and 256 would wrap to 0.
    char buf[sizeof(info.status)];
    uint8_t len = readStatus(devnr, buf, (uint8_t)(sizeof(buf) - 1));
    if (len == 0) {
        if (!m_bus.hasLastError())
            m_bus.fail("the device did not return a status line");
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
        m_bus.fail("the bus is not idle (ATN or CLK is held low)");
        return 0;
    }

    int found = 0;
    for (uint8_t d = fromDevnr; d <= toDevnr; d++)
    {
        // Another master using the bus (a C64 mid-transfer) makes a probe
        // useless: m_bus.beginATNSequenceHost() refuses and the ID would be reported as absent.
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

    if (!m_bus.beginATNSequenceHost()) { exitHostMode(); return false; }

    bool ok = m_bus.transmitIECByteHost(IEC_CMD_LISTEN | (devnr & 0x1F), false);
    if (ok) ok = m_bus.transmitIECByteHost(IEC_CMD_OPEN | IEC_CHANNEL_CMD, false);

    m_bus.endATNSequenceHost();

    for (uint8_t i = 0; i < len && ok; i++)
        ok = m_bus.transmitIECByteHost((uint8_t)cmd[i], (i == len - 1));

    // UNLISTEN
    if (m_bus.beginATNSequenceHost())
        m_bus.transmitIECByteHost(IEC_CMD_UNLISTEN, false);
    m_bus.endATNSequenceHost();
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

    if (!m_bus.beginATNSequenceHost()) { exitHostMode(); return 0; }

    bool ok = m_bus.transmitIECByteHost(IEC_CMD_TALK | (devnr & 0x1F), false);
    if (!ok && !m_bus.hasLastError())
        m_bus.fail("the device refused TALK");

    if (ok) {
        ok = m_bus.transmitIECByteHost(IEC_CMD_REOPEN | IEC_CHANNEL_CMD, false);
        if (!ok && !m_bus.hasLastError())
            m_bus.fail("the device refused the talk secondary address");
    }

    // Turn-around: release ATN, host releases CLK, device takes CLK as talker
    m_bus.endATNSequenceHost();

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
        m_bus.fail("no talker turn-around after TALK");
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
            recvOk = m_bus.receiveJiffyByteHost(byte, eoi);
        else
            recvOk = m_bus.receiveIECByteHost(byte, eoi);

        if (!recvOk) break;
        if (byte == 0x0D) break;  // CR = end of status string
        buf[count++] = (char)byte;
    }
    buf[count] = '\0';

    // Keep the byte-level reason: it says which handshake failed.
    if (count == 0 && !m_bus.hasLastError())
        m_bus.fail("the talker sent no data");

    // UNTALK
    if (m_bus.beginATNSequenceHost())
        m_bus.transmitIECByteHost(IEC_CMD_UNTALK, false);
    m_bus.endATNSequenceHost();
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

    if (!m_bus.beginATNSequenceHost()) { exitHostMode(); return false; }

    bool ok = m_bus.transmitIECByteHost(IEC_CMD_LISTEN | (devnr & 0x1F), false);
    if (ok) ok = m_bus.transmitIECByteHost(IEC_CMD_OPEN | (channel & 0x0F), false);

    m_bus.endATNSequenceHost();

    for (uint8_t i = 0; i < nameLen && ok; i++)
        ok = m_bus.transmitIECByteHost((uint8_t)filename[i], (i == nameLen - 1));

    if (m_bus.beginATNSequenceHost())
        m_bus.transmitIECByteHost(IEC_CMD_UNLISTEN, false);
    m_bus.endATNSequenceHost();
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

    if (!m_bus.beginATNSequenceHost()) { exitHostMode(); return false; }

    bool ok = m_bus.transmitIECByteHost(IEC_CMD_LISTEN  | (devnr   & 0x1F), false);
    if (ok) ok = m_bus.transmitIECByteHost(IEC_CMD_CLOSE  | (channel & 0x0F), false);
    if (ok) ok = m_bus.transmitIECByteHost(IEC_CMD_UNLISTEN,                   false);

    m_bus.endATNSequenceHost();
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

    if (!m_bus.beginATNSequenceHost()) { exitHostMode(); return false; }

    bool ok = m_bus.transmitIECByteHost(IEC_CMD_LISTEN | (devnr   & 0x1F), false);
    if (ok) ok = m_bus.transmitIECByteHost(IEC_CMD_REOPEN | (channel & 0x0F), false);

    m_bus.endATNSequenceHost();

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
            ok = m_bus.transmitJiffyByteHost(data[i], isLast);
        else
            ok = m_bus.transmitIECByteHost(data[i], isLast);
    }

    if (m_bus.beginATNSequenceHost())
        m_bus.transmitIECByteHost(IEC_CMD_UNLISTEN, false);
    m_bus.endATNSequenceHost();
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

    if (!m_bus.beginATNSequenceHost()) { exitHostMode(); return 0; }

    bool ok = m_bus.transmitIECByteHost(IEC_CMD_TALK   | (devnr   & 0x1F), false);
    if (ok) ok = m_bus.transmitIECByteHost(IEC_CMD_REOPEN | (channel & 0x0F), false);

    m_bus.endATNSequenceHost();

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
            recvOk = m_bus.receiveJiffyByteHost(byte, eoi);
        else
            recvOk = m_bus.receiveIECByteHost(byte, eoi);

        if (!recvOk) break;
        buf[count++] = byte;
    }

    // UNTALK
    if (m_bus.beginATNSequenceHost())
        m_bus.transmitIECByteHost(IEC_CMD_UNTALK, false);
    m_bus.endATNSequenceHost();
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
    m_bus.writePinRESET(false);        // assert
    delayMicroseconds(500);
    m_bus.writePinRESET(true);         // release

    for (int i = 0; i < 500; i++)
        delayMicroseconds(1000);  // 500 ms re-init wait
}
