// Meatloaf - A Commodore 64/128 multi-device emulator
// https://github.com/idolpx/meatloaf
// Copyright(C) 2020 James Johnston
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

// -----------------------------------------------------------------------------
// IECHost.cpp — Commodore IEC serial bus master for Meatloaf
//
// Uses IECBusHandler's private pin/wait/timer methods (via friend access) so
// all bus-line timing goes through the same code paths as device mode.
// ATN interrupt is disabled for the duration of every host operation.
// -----------------------------------------------------------------------------

#include "IECHost.h"
#include "IECBusHandlerInternal.h"   // inline pin accessors

#if defined(MEATLOAF_VICE)
#include "ml_arduino.h"
#elif defined(ARDUINO)
#include <Arduino.h>
#elif defined(ESP_PLATFORM)
#include "../../../include/esp-idf-arduino.h"
#endif

#if defined(ESP_PLATFORM)
#include <esp_heap_caps.h>
#else
#define heap_caps_malloc(n, caps)      malloc(n)
#define heap_caps_realloc(p, n, caps)  realloc(p, n)
#define heap_caps_free(p)              free(p)
#define MALLOC_CAP_SPIRAM              0
#define MALLOC_CAP_8BIT                0
#endif

#include <string.h>
#include <stdlib.h>
#include <stdio.h>



// ---------------------------------------------------------------------------
// Constructor
// ---------------------------------------------------------------------------

// JiffyDOS is used whenever a drive answers its detection, unless a console
// command turns it off ("iec jiffy disable").
bool IECHost::s_jiffyEnabled = true;

IECHost::IECHost(IECBusHandler& bus)
    : m_bus(bus), m_wasATNEnabled(false), m_deadlineMs(2000), m_startedUs(0),
      m_dataTrace(0), m_probeByTalk(false), m_statusEoi(false), m_lastReadJiffy(false),
      m_lastWriteJiffy(false)
{
}

// ---------------------------------------------------------------------------
// Host mode entry / exit
// ---------------------------------------------------------------------------

bool IECHost::enterHostMode()
{
    // A drive that is still reading or writing a sector holds DATA (and often
    // CLK) low. Its ATN acknowledge still arrives, so the command looks fine,
    // but the data phase then fails with "listener did not release DATA".
    // Wait for the drive to let go before the transaction starts: 5ms steps,
    // 10s in all. This is the one place every host transaction passes through;
    // a drive retrying a bad sector can hold the bus for seconds.
    // Once a wait has expired with a line still low, the next transactions
    // wait only briefly until the bus is idle again: a wedged drive would
    // otherwise cost 10 s per transaction, and a dump's retries minutes, before
    // the abort (final review, 2026-12-16).
    uint16_t steps = m_busHeld ? 20 : 2000;
    bool idle = false;
    for (uint16_t i = 0; i < steps && !idle; i++)
    {
        idle = m_bus.readPinATN() && m_bus.readPinCLK() && m_bus.readPinDATA();
        if (!idle) vTaskDelay(pdMS_TO_TICKS(5));
    }
    m_busHeld = !idle;

    // Keep the bus task out and wait until it has left the bus. It is in there for
    // the whole of a fast loader's session, and the ATN interrupt is its own until
    // it is out: a command that gives up here must not disturb the transfer.
    m_bus.m_gate.requestHost();
    const uint32_t asked = micros();
    while (!m_bus.m_gate.enterHost())
    {
        if ((uint32_t)micros() - asked >= 2000000)
        {
            m_bus.m_gate.releaseHost();
            m_bus.fail("the bus is busy");
            m_refused = true;
            return false;
        }
        vTaskDelay(1);
    }

    m_refused = false;
    m_wasATNEnabled = m_bus.isATNInterruptEnabled();
    m_bus.setATNInterruptEnabled(false);
    m_startedUs = micros();   // this transaction's deadline starts here
    m_bus.m_region.load(IECImage::Host);
    return true;
}

// The lines at one moment do not tell whether another master is in the middle
// of a transfer. All are high for a moment in every byte, and between the
// UNTALK and the CLOSE of a LOAD; and CLK is low while a drive looks for its
// next sector, where clearBusHold() would end the C64's LOAD. So wait until they
// stay high for 20 ms, 10 s in all as in enterHostMode(). Lines that do not
// move for 2 s count as no transfer: a C64 after power-on, or a device that
// hangs. waitForFreeBus() deals with those. A drive that retries a bad sector
// may be quiet for that long too, and then the scan can end that transfer.
bool IECHost::waitForTransferEnd()
{
    const uint32_t start = micros();
    uint32_t changed = start;
    uint8_t levels = currentLevels();
    while ((uint32_t)(micros() - changed) < (levels == 0 ? 20000UL : 2000000UL))
    {
        if ((uint32_t)(micros() - start) > 10000000UL) return false;
        if (levels != 0) vTaskDelay(pdMS_TO_TICKS(10));
        uint8_t now = currentLevels();
        if (now != levels) { levels = now; changed = micros(); }
    }
    return true;
}

void IECHost::exitHostMode()
{
    // Release CLK and DATA: a failed transfer can leave one of them driven LOW,
    // which loads the bus until the C64 happens to use it again.
    m_bus.writePinCLK(true);
    m_bus.writePinDATA(true);
    m_bus.m_region.load(IECImage::Standard);
    m_bus.m_gate.releaseHost();
    m_bus.setATNInterruptEnabled(m_wasATNEnabled);
}

// ---------------------------------------------------------------------------
// regionTest: only in host mode is nobody else using the region
// ---------------------------------------------------------------------------

bool IECHost::regionTest(uint32_t count, uint32_t &bad)
{
    static const IECImage images[] = { IECImage::Standard, IECImage::JiffyDOS, IECImage::Host };
    IECRegion &region = m_bus.m_region;
    bad = 0;

    // Host mode starts with the host image and ends with the standard one, so a
    // round starts with Standard and every load in it copies.
    while (count > 0)
    {
        if (!enterHostMode()) return false;
        for (uint32_t i = 0; i < 100 && count > 0; i++, count--)
        {
            IECImage image = images[i % 3];
            region.load(image);
            if (!region.verify(image)) bad++;
        }
        exitHostMode();
        vTaskDelay(1);      // let the bus task and the network run
    }
    return true;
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
    levels.ackUs = 0xFFFFFFFFu;

    if (!enterHostMode()) return levels;
    levels.idle = m_bus.readPinATN() && m_bus.readPinCLK();

    m_bus.writePinATN(false);
    delayMicroseconds(10);
    m_bus.writePinCLK(true);    // release CLK, so only ATN is driven
    m_bus.writePinDATA(true);

    // How long the device(s) take to pull DATA low. The IEC standard allows
    // 1 ms, so anything slower means the acknowledge is late or missing.
    // waitPinDATA() takes a 16-bit timeout, so poll in 1 ms steps.
    uint32_t t0 = micros();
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

// How long the ATN release waits for the talker's CLK-low turn-around, with
// interrupts off (see endATNSequenceReceiveHost()).
//  - standard: 1 ms, then the 1 s fallback poll; the pulse can be only 80 us.
//  - JiffyDOS: 150 us, and its absence is no error. A JiffyDOS talker pulls
//    CLK low too, 36 us after ATN on a 1541 and 40 us on a 1581, and the
//    receive takes CLK high as "ready" after a 36 us check: with the 1581 the
//    host now and then took its own released CLK for "ready", sent the Go into
//    the turn-around and read $AA as the first byte of the block (84 of 3200
//    blocks of a D81 dump, capture 2026-12-15).
#define IEC_TURN_STD_US   1000
#define IEC_TURN_JIFFY_US 150

bool IECHost::talkTurnaround(uint8_t devnr)
{
    if (!m_bus.beginATNSequenceHost()) return false;

    // A failed byte leaves ATN LOW. Every later scan would then report
    // "another bus master holds ATN low" and hide the real reason, so release
    // ATN on this path too.
    bool ok = atnByte(IEC_CMD_TALK | (devnr & 0x1F), false, true, true);

    // The TALK address alone is not enough. 1541 DOS 2.6 enters its sender at
    // $E909 and calls $D0EB ("open channel for read") at $E90A; when that open
    // has no channel to open the drive returns at $E915 and goes idle again at
    // $E8FA, without ever pulling CLK. The channel comes from the secondary
    // address byte, so send the status channel with the TALK address.
    if (ok)
        ok = atnByte(IEC_CMD_REOPEN | IEC_CHANNEL_CMD);

    if (!ok) {
        m_bus.endATNSequenceHost();
        return false;
    }

    // Bus turn-around: DATA is released and CLK goes back to the talker;
    // the new talker answers by pulling CLK. Nothing else on the bus does that.
    uint32_t t0 = micros();
    bool turned = m_bus.endATNSequenceReceiveHost(IEC_TURN_STD_US) || m_bus.waitPinCLK(false, 5000);
    m_turnUs = micros() - t0;
    m_bus.writePinDATA(true);

    // UNTALK, so the drive stops talking again
    if (m_bus.beginATNSequenceHost())
        atnByte(IEC_CMD_UNTALK);
    m_bus.endATNSequenceHost();
    return turned;
}

bool IECHost::probeDevice(uint8_t devnr)
{
    if (!enterHostMode()) return false;

    // Assert ATN; if no device responds within 1 ms the bus is empty
    if (!m_bus.beginATNSequenceHost()) {
        exitHostMode();
        return false;
    }

    // Address the specific device as a listener under ATN
    bool ok = atnByte(IEC_CMD_LISTEN | (devnr & 0x1F), false, true, true);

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
        atnByte(IEC_CMD_UNLISTEN);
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

    // UI resets the drive, and a 1581 is still doing that when the first read
    // gives up: it holds DATA under ATN for over a second (capture
    // 2026-12-15). Ask again for up to ~5 s; a drive that answered at once
    // never gets here.
    for (uint8_t i = 0; len == 0 && i < 4; i++) {
        vTaskDelay(pdMS_TO_TICKS(250));
        m_bus.clearLastError();
        len = readStatus(devnr, buf, (uint8_t)(sizeof(buf) - 1));
    }

    // Keep what came back even when it is no use: a scan that fails then shows
    // the bytes the drive sent instead of an empty status.
    memcpy(info.status, buf, sizeof(info.status));
    info.status[sizeof(info.status) - 1] = '\0';

    if (len == 0) {
        // clearLastError() leaves the text "none" behind, so test for that
        // too: without it this failure reports "none" and hides the reason.
        if (!m_bus.hasLastError() || strcmp(m_bus.lastError(), "none") == 0)
            m_bus.fail("the device did not return a status line");
        return false;
    }

    IECDeviceIdentity id;
    if (!iecParseIdentity(buf, &id)) {
        // Keep a byte-level reason if the read set one: it says which
        // handshake failed, which the parse result alone does not.
        if (!m_bus.hasLastError() || strcmp(m_bus.lastError(), "none") == 0)
            m_bus.fail("the status line did not parse");
        return false;
    }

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

// Take the bus only while it is idle. CLK and DATA count here: a C64 holds CLK
// low after reset, no transfer can clock until it releases the line, and with
// DATA low no device can be told from another.
bool IECHost::waitForFreeBus()
{
    if (!waitForTransferEnd()) {
        m_bus.fail("the bus is not idle (a transfer is running)");
        return false;
    }
    // A device left mid-handshake by a failed transfer holds CLK or DATA. One
    // ATN pulse restarts its serial code, which is better than reporting every
    // later scan as "bus is not idle". It does nothing while ATN is low.
    if (!m_bus.readPinCLK() || !m_bus.readPinDATA())
        m_bus.clearBusHold();

    if (!m_bus.readPinATN())
        m_bus.fail("the bus is not idle (ATN is held low by another master)");
    else if (!m_bus.readPinCLK())
        m_bus.fail("the bus is not idle (CLK is held low)");
    else if (!m_bus.readPinDATA())
        m_bus.fail("the bus is not idle (DATA is held low)");
    else
        return true;
    return false;
}

int IECHost::scanBus(uint8_t fromDevnr, uint8_t toDevnr, bool* truncated)
{
    if (truncated) *truncated = false;

    if (!isBusConnected())
        return -1;

    m_devices.clear();

    if (!waitForFreeBus())
        return SCAN_REFUSED;

    bool stopped = false;
    int found = probeRange(fromDevnr, toDevnr, stopped);

    // A computer that starts to use the bus while a drive is probed can hide
    // that drive, and the caller forgets the devices that are not found. So
    // believe that there is nothing only after a second look. On an empty bus
    // it takes milliseconds.
    if (found == 0 && !stopped) {
        // A drive that hung in the first look may not answer at all now.
        for (auto it = m_devices.begin(); it != m_devices.end(); )
            it = it->second.answeredOnce ? std::next(it) : m_devices.erase(it);
        if (!waitForFreeBus())
            return SCAN_REFUSED;
        found = probeRange(fromDevnr, toDevnr, stopped);
    }
    if (found == 0 && stopped)
        return SCAN_REFUSED;

    if (truncated) *truncated = stopped;
    return found;
}

int IECHost::probeRange(uint8_t fromDevnr, uint8_t toDevnr, bool& stopped)
{
    int found = 0;
    for (uint8_t d = fromDevnr; d <= toDevnr; d++)
    {
        // Another master using the bus (a C64 mid-transfer) makes a probe
        // useless: m_bus.beginATNSequenceHost() refuses and the ID would be reported as absent.
        // The line level is only trusted once a device has answered, because a
        // bus with nothing on it has no pull-ups and can read low on its own.
        if (found > 0 && !m_bus.readPinATN())
        {
            stopped = true;
            break;
        }

        IECDeviceInfo info;
        memset(&info, 0, sizeof(info));
        info.present   = false;
        info.protocol  = IEC_HOST_PROT_NONE;
        info.statusCode = 0xFF;

        if (!probeDevice(d)) {
            if (m_refused) { stopped = true; break; }   // not probed, so no entry
            m_devices.insert(std::make_pair(d, info));  // keeps answeredOnce
            continue;
        }

        m_devices[d] = info;
        IECDeviceInfo& entry = m_devices[d];
        entry.present = true;
        entry.byTalk  = m_probeByTalk;
        // lastError()/lastLevels() describe the LAST transaction on the
        // bus, which by the end of the scan is another ID's probe. Keep
        // this device's own failure with its entry.
        if (!identify(d) && m_bus.hasLastError()) {
            strncpy(entry.error, m_bus.lastError(), sizeof(entry.error) - 1);
            entry.errorLevels = m_bus.lastLevels();
        }
        // A computer that starts to use the bus during the probe pulls
        // DATA low too, and that looks like an answer. A status line
        // proves that there is a device. Without one, as from a printer,
        // it must answer a second time, when the bus is free again. If it is
        // not, more probes would only end the computer's transfer.
        if (entry.statusCode == 0xFF) {
            stopped = !waitForFreeBus();
            entry.present = !stopped && probeDevice(d);
            entry.answeredOnce = !entry.present;
            if (entry.answeredOnce && entry.error[0] == '\0') {
                strncpy(entry.error, m_bus.lastError(), sizeof(entry.error) - 1);
                entry.errorLevels = m_bus.lastLevels();
            }
            if (stopped || m_refused) { stopped = true; break; }
        }
        if (entry.present) found++;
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

    if (!enterHostMode()) return false;

    if (!m_bus.beginATNSequenceHost()) { exitHostMode(); return false; }

    // Every ATN byte asks for the JiffyDOS answer when the switch is on: a
    // Jiffy drive checks each one, so the OPEN byte needs the marker too.
    m_atnJiffy = false;
    bool ok = atnByte(IEC_CMD_LISTEN | (devnr & 0x1F), false, true, true);
    if (ok) ok = atnByte(IEC_CMD_OPEN | IEC_CHANNEL_CMD);
    bool jiffy = ok && m_atnJiffy;

    m_bus.endATNSequenceHost();

    for (uint8_t i = 0; i < len && ok; i++)
    {
        bool isLast = (i == len - 1);
        ok = jiffy ? m_bus.transmitJiffyByteHost((uint8_t)cmd[i], isLast)
                   : m_bus.transmitIECByteHost((uint8_t)cmd[i], isLast);
    }
    m_lastWriteJiffy = jiffy;
    waitListenerIdle(jiffy);

    // UNLISTEN
    if (m_bus.beginATNSequenceHost())
        atnByte(IEC_CMD_UNLISTEN);
    m_bus.endATNSequenceHost();
    m_bus.writePinCLK(true);
    m_bus.writePinDATA(true);

    exitHostMode();
    return ok;
}

// ---------------------------------------------------------------------------
// openCommandChannel — OPEN 15 with no name.
//
// The 1541 associates channel 15 with a buffer on every OPEN, and its CLOSE
// for secondary address 15 branches to "close all files" (DOS 2.6 $DAD4: CMP
// #$0F, BEQ -> CLSALL). So a session opens 15 once, sends each later command
// with LISTEN + REOPEN 15 (PRINT#15), and never closes 15 between commands:
// that would close the direct-access channel too.
// ---------------------------------------------------------------------------

bool IECHost::openCommandChannel(uint8_t devnr)
{
    return cmdOpen(devnr, IEC_CHANNEL_CMD, "", 0);
}

bool IECHost::sendCommandReopen(uint8_t devnr, const char* cmd, bool jiffy)
{
    if (cmd == nullptr || cmd[0] == '\0') return false;
    // EOI on the last byte. Without it the drive acknowledged the bytes but
    // did not run the command at all (measured 2026-12-14: block 1 of a dump
    // came back as 1 byte with EOI while the status still said 00, OK), so
    // this drive executes the command at the EOI, not at UNLISTEN.
    return writeChannel(devnr, IEC_CHANNEL_CMD, (const uint8_t*) cmd,
                        (uint16_t) strlen(cmd), true, jiffy);
}


bool IECHost::sendCommandReopen(uint8_t devnr, const uint8_t* cmd, uint8_t len)
{
    if (cmd == nullptr || len == 0) return false;
    return writeChannel(devnr, IEC_CHANNEL_CMD, cmd, len, true);
}

uint8_t IECHost::currentLevels()
{
  return (uint8_t)((m_bus.readPinATN() ? 0 : 1) |
                   (m_bus.readPinCLK() ? 0 : 2) |
                   (m_bus.readPinDATA() ? 0 : 4));
}

uint8_t IECHost::memoryRead(uint8_t devnr, uint16_t addr, uint8_t len, uint8_t* buf)
{
    if (len == 0 || buf == nullptr) return 0;
    const uint8_t cmd[6] = { 'M', '-', 'R', (uint8_t)(addr & 0xFF), (uint8_t)(addr >> 8), len };
    if (!sendCommandReopen(devnr, cmd, sizeof(cmd))) return 0;
    bool eoi = false;
    return (uint8_t)readChannel(devnr, IEC_CHANNEL_CMD, buf, len, eoi, true);
}


IECDriveType IECHost::detectDrive(uint8_t devnr)
{
    uint8_t fea4[2] = {0}, a6e8[2] = {0}, e5c5[2] = {0};

    // A drive still busy (a 1581 resetting after a UI holds the bus ~2.5 s,
    // 2026-12-15) answers nothing: try the first probe again for ~5 s before
    // calling the drive unknown.
    bool answered = false;
    for (uint8_t i = 0; i < 10 && !answered; i++) {
        if (i > 0) vTaskDelay(pdMS_TO_TICKS(500));
        resetStatusChannel(devnr);
        answered = openCommandChannel(devnr) && memoryRead(devnr, 0xFEA4, 2, fea4) == 2;
    }
    if (!answered) return IEC_DRV_UNKNOWN;
    // A probe that fails falls through to the UI below, which resets the
    // drive; whatever is sent next then meets a drive that holds DATA while it
    // starts up (the side check before a 1571 copy failed that way,
    // 2026-12-16). So each read is tried 3 times first.
    bool got = false;
    for (uint8_t i = 0; i < 3 && !got; i++) got = memoryRead(devnr, 0xA6E8, 2, a6e8) == 2;
    if (!got) memset(a6e8, 0, 2);
    got = false;
    for (uint8_t i = 0; i < 3 && !got; i++) got = memoryRead(devnr, 0xE5C5, 2, e5c5) == 2;
    if (!got) memset(e5c5, 0, 2);

    IECDriveType t = iecClassifyDrive(fea4, a6e8, e5c5, nullptr);
    if (t == IEC_DRV_UNKNOWN) {
        // UI resets the drive; its status line names the DOS.
        char status[64] = { 0 };
        if (sendCommandReopen(devnr, "UI")) {
            vTaskDelay(pdMS_TO_TICKS(1000));
            // a 1581 is still resetting after a second (see identify())
            for (uint8_t i = 0; i < 5 && readStatus(devnr, status, sizeof(status)) == 0; i++)
                vTaskDelay(pdMS_TO_TICKS(250));
        }
        t = iecClassifyDrive(fea4, a6e8, e5c5, status);
    }
    resetStatusChannel(devnr);
    return t;
}


// ---------------------------------------------------------------------------
// readStatus — read status string from channel 15.
// Uses the device's negotiated protocol for the data phase.
// ---------------------------------------------------------------------------

// The C64 resets the command channel before it reads the status: OPEN 15,
// CLOSE 15, and only then the TALK. Measured 2026-12-14: with the CLOSE after
// the TALK the drive answers a single byte, with both before it the whole line.
void IECHost::resetStatusChannel(uint8_t devnr)
{
    if (!enterHostMode()) return;

    if (m_bus.beginATNSequenceHost())
    {
        bool okOpen = atnByte(IEC_CMD_LISTEN | (devnr & 0x1F), false, true, true);
        if (okOpen) atnByte(IEC_CMD_OPEN | IEC_CHANNEL_CMD);
        m_bus.endATNSequenceHost();
    }
    if (m_bus.beginATNSequenceHost())
    {
        atnByte(IEC_CMD_UNLISTEN);
        m_bus.endATNSequenceHost();
    }

    if (m_bus.beginATNSequenceHost())
    {
        bool okClose = atnByte(IEC_CMD_LISTEN | (devnr & 0x1F), false, true, true);
        if (okClose) atnByte(IEC_CMD_CLOSE | IEC_CHANNEL_CMD);
        m_bus.endATNSequenceHost();
    }
    if (m_bus.beginATNSequenceHost())
    {
        atnByte(IEC_CMD_UNLISTEN);
        m_bus.endATNSequenceHost();
    }

    m_bus.writePinCLK(true);
    m_bus.writePinDATA(true);
    // 20ms for the drive to put the status line in place (measured: 0-255ms all
    // leave the line readable, so this is not a tuning point).
    vTaskDelay(pdMS_TO_TICKS(20));

    exitHostMode();
}


uint8_t IECHost::readStatus(uint8_t devnr, char* buf, uint8_t bufSize, bool forceJiffy)
{
    m_statusEoi = false;
    if (bufSize == 0) return 0;
    if (buf) buf[0] = '\0';

    // The drive answers a Jiffy status read with one byte flagged "last" (its
    // own byte count says 1) while the standard read of the same channel
    // returns 13, and both send the identical 48 6F. The reset is what makes
    // the drive answer with the whole line.
    if (forceJiffy)
        resetStatusChannel(devnr);

    if (!enterHostMode()) return 0;

    // A drive can still be busy with the command it just got (U1/U2 read or
    // write a sector, about 20 ms) and holds CLK low until it is done. The ATN
    // handshake needs that line high, so wait for the drive to let go before
    // the first byte: without this, the status read after U1 failed with "no
    // talker turn-around", and the read of the block was lost.
    m_bus.waitPinCLK(true, 1000);

    if (!m_bus.beginATNSequenceHost()) { exitHostMode(); return 0; }

    // forceJiffy also asks for the JiffyDOS detection answer on the TALK byte,
    // and makes the UNTALK carry the marker like the rest of that session.
    m_atnJiffy = forceJiffy;
    bool ok = m_bus.transmitIECByteHost(IEC_CMD_TALK | (devnr & 0x1F), false, forceJiffy);
    if (!ok && !m_bus.hasLastError())
        m_bus.fail("the device refused TALK");

    if (ok) {
        // With forceJiffy the drive is in its Jiffy session, so the secondary
        // address needs the marker too; the standard status read does not.
        ok = m_bus.transmitIECByteHost(IEC_CMD_REOPEN | IEC_CHANNEL_CMD, false, forceJiffy);
        if (!ok && !m_bus.hasLastError())
            m_bus.fail("the device refused the talk secondary address");
    }

    if (!ok) {
        m_bus.endATNSequenceHost();
        m_bus.writePinCLK(true);
        m_bus.writePinDATA(true);
        exitHostMode();
        return 0;
    }

    // Turn-around: release ATN, hold DATA low (receiver ready) and give CLK
    // back, all in one step.
    // The first 1 ms of the wait for the talker's CLK-low turn-around runs
    // inside the ATN release with interrupts off: the pulse can be as short as
    // 80 us (see endATNSequenceReceiveHost()).
    bool turnedFast = m_bus.endATNSequenceReceiveHost(forceJiffy ? IEC_TURN_JIFFY_US : IEC_TURN_STD_US);

    // Wait for the device to pull CLK LOW (talker turn-around, ≤80 µs).
    // After an OPEN the drive searches the whole disk before it can talk and
    // holds the bus busy for that time, so poll in 5ms steps (1s in all) the
    // way receiveIECByteHost() does.
    //
    // The Jiffy path skips this wait. Measured 2026-12-13: with the wait in
    // place every `iec jiffy` read stopped here (state reported "300 us waiting
    // for CLK low") and delivered 1 byte; the 6-7 byte reads were taken with
    // the skip. receiveJiffyByteHost() waits for the talker's own "ready" (CLK
    // HIGH) anyway, so the turn-around is covered there.
    uint32_t t0 = micros();
    bool turned = forceJiffy || turnedFast;
    for (uint8_t i = 0; !turned && i < 200; i++)
        turned = m_bus.waitPinCLK(false, 5000);
    m_turnUs = micros() - t0;
    if (!turned) {
        m_bus.fail("no talker turn-around after TALK");
        m_bus.writePinDATA(true);
        exitHostMode();
        return 0;
    }

    // CLK low means the talker owns the bus. The receiver keeps DATA low until
    // the talker shows the first bit; receiveIECByteHost() releases it there.
    // Releasing it here instead read a garbled first byte (5 good scans in 40).


    // Determine which receive function to use
    uint8_t prot = IEC_HOST_PROT_NONE;
    {
        auto it = m_devices.find(devnr);
        if (it != m_devices.end())
            prot = it->second.protocol;
    }
    if (forceJiffy)
        prot = IEC_HOST_PROT_JIFFY;

    uint8_t count = 0;
    bool eoi = false;
    bool lineEnded = false;   // CR seen (or buffer full), keep reading to EOI

    // The status line ends with CR, but the drive's EOI comes on the LAST byte
    // of the stream. So read past the CR until EOI instead of stopping at it.
    // A drive that is still inside a byte when ATN goes low for UNTALK can miss
    // that command, stay a talker, and the next scan then waits for CLK.
    while (!eoi) {
        if (deadlineExpired()) break;
        uint8_t byte;
        bool recvOk;

        if (prot == IEC_HOST_PROT_JIFFY)
            recvOk = m_bus.receiveJiffyByteHost(byte, eoi);
        else
            recvOk = m_bus.receiveIECByteHost(byte, eoi);

        if (!recvOk) {
            // Say how far the line got: 0 = the first byte never came, which
            // means the talker never started rather than that it stopped.
            static char why[96];
            snprintf(why, sizeof(why), "%s after %u bytes (turnaround %lu us)",
                     m_bus.lastError(), (unsigned)count, (unsigned long)m_turnUs);
            m_bus.fail(why);
            break;
        }

        // The drive sends the first byte of a status line one bit low on some
        // paths. Captures on 2026-12-13 (/tmp/ml_cap_stat5.raw and
        // /tmp/ml_cap_stat7.raw, 2 MHz) show the 8 cells 0,0,0,0,0,1,1,0 where
        // the byte is 0,0,0,0,1,1,0,0: '0' (0x30) arrives as 0x60 and '6'
        // (0x36) as 0x6C, and the drive spends the same 8 cells, so nothing on
        // the bus tells the two apart. A status line always starts with two
        // decimal digits, and the lost bit 7 of a digit is 0, so the shift can
        // be undone here in one TALK: a first byte outside '0'..'9' whose half
        // is a digit is that shift.
        if (count == 0 && (byte < 0x30 || byte > 0x39)) {
            uint8_t half = (uint8_t)(byte >> 1);
            if (half >= 0x30 && half <= 0x39) byte = half;
        }

        if (lineEnded) continue;
        if (byte == 0x0D) { lineEnded = true; continue; }       // CR ends the line
        if (count < (uint8_t)(bufSize - 1)) buf[count++] = (char)byte;
        else lineEnded = true;
    }
    buf[count] = '\0';
    m_statusEoi = eoi;

    // Keep the byte-level reason: it says which handshake failed.
    if (count == 0 && !m_bus.hasLastError())
        m_bus.fail("the talker sent no data");

    // UNTALK
    if (m_bus.beginATNSequenceHost())
        atnByte(IEC_CMD_UNTALK);
    m_bus.endATNSequenceHost();

    m_bus.writePinCLK(true);
    m_bus.writePinDATA(true);

    exitHostMode();
    return count;
}

// ---------------------------------------------------------------------------
// readJiffyBlock — one JiffyDOS block from the channel the device has open.
// TALK with the Jiffy detection answer, the block secondary address, the turn
// around, then receiveJiffyBlockHost().
// ---------------------------------------------------------------------------

bool IECHost::readJiffyBlock(uint8_t devnr, uint8_t* buffer, uint16_t& numBytes)
{
    numBytes = 0;

    if (!enterHostMode()) return false;
    if (!m_bus.beginATNSequenceHost()) { exitHostMode(); return false; }

    // Follow the host-wide switch like every other read.
    m_atnJiffy = false;
    bool ok = atnByte(IEC_CMD_TALK | (devnr & 0x1F), false, true, true);
    // 0x61 is the secondary address the drive reads as channel 0 in block mode
    m_bus.m_jiffyBlockPending = false;
    if (ok) ok = atnByte(0x61);
    if (ok && !m_atnJiffy) { m_bus.fail("the device did not answer JiffyDOS"); ok = false; }
    if (!ok) {
        m_bus.endATNSequenceHost();
    } else {
        // no CLK-low turn-around here: a JiffyDOS talker keeps CLK released
        m_bus.endATNSequenceReceiveHost();
        bool eoi = false;
        ok = m_bus.receiveJiffyBlockHost(buffer, numBytes, 256, eoi);
    }

    if (m_bus.beginATNSequenceHost())
        atnByte(IEC_CMD_UNTALK);
    m_bus.endATNSequenceHost();
    m_bus.writePinCLK(true);
    m_bus.writePinDATA(true);

    exitHostMode();
    return ok;
}

// One byte under ATN. While the switch is on, every ATN byte carries the
// JiffyDOS detection marker, not only LISTEN/TALK: a Jiffy drive checks every
// ATN byte it receives, and a later byte without the marker leaves its
// receiver one bit out of step (measured 2026-12-14: OPEN and REOPEN bytes
// without it left the drive holding DATA low). The answer is remembered in
// m_atnJiffy for the data phase of the transaction.
bool IECHost::atnByte(uint8_t b, bool eoi, bool detect, bool address)
{
    // An address byte asks for the answer even when the session is not known
    // yet; every other byte carries the marker only when the drive has already
    // answered. A standard drive must not see the marker on its UNLISTEN or
    // status UNTALK: measured 2026-12-14, it kept DATA low after one and the
    // next command could not start.
    const bool d = wantJiffy(detect) && (address || m_atnJiffy);
    bool ok = m_bus.transmitIECByteHost(b, eoi, d);
    if (ok && d && m_bus.jiffyDetected())
        m_atnJiffy = true;
    return ok;
}

// Release CLK and DATA. After a Jiffy send, also wait for the drive to let go
// of the bus: it holds CLK or DATA while it writes the buffer it just got, and
// the ATN handshake that follows needs both lines high. 5ms steps, 1s in all.
// CLK stays LOW ("not ready") until the UNLISTEN, as the C64 keeps it. A
// JiffyDOS 1541 runs a command at its EOI and, when done, releases DATA to ask
// for the next byte: with CLK already released that is a Go, and the drive
// clocked in a phantom byte that ended up in its command buffer, so the next
// U1 answered 30 or 32,SYNTAX ERROR about once in 100 blocks (capture
// 2026-12-14). In the standard protocol a released CLK means "talker ready",
// the same signal section 3 of docs/iec-host.md removes before ATN.
void IECHost::waitListenerIdle(bool jiffy)
{
    m_bus.writePinCLK(false);
    m_bus.writePinDATA(true);
    for (uint16_t i = 0; jiffy && i < 1000; i++)
    {
        if (m_bus.readPinDATA()) break;
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

// ---------------------------------------------------------------------------
// cmdOpen — full OPEN sequence
//   [ATN] LISTEN|devnr, OPEN|ch  [/ATN]  [data] filename  [/data]  [ATN] UNLISTEN [/ATN]
// ---------------------------------------------------------------------------

bool IECHost::cmdOpen(uint8_t devnr, uint8_t channel,
                      const char* filename, uint8_t nameLen)
{
    if (!enterHostMode()) return false;

    if (!m_bus.beginATNSequenceHost()) { exitHostMode(); return false; }

    // Every ATN byte asks for the JiffyDOS answer when the switch is on. A
    // drive that answers reads the file name with the Jiffy byte protocol.
    m_atnJiffy = false;
    bool ok = atnByte(IEC_CMD_LISTEN | (devnr & 0x1F), false, true, true);
    if (ok) ok = atnByte(IEC_CMD_OPEN | (channel & 0x0F));
    bool jiffy = ok && m_atnJiffy;

    m_bus.endATNSequenceHost();

    for (uint8_t i = 0; i < nameLen && ok; i++)
    {
        bool isLast = (i == nameLen - 1);
        ok = jiffy ? m_bus.transmitJiffyByteHost((uint8_t)filename[i], isLast)
                   : m_bus.transmitIECByteHost((uint8_t)filename[i], isLast);
    }
    m_lastWriteJiffy = jiffy;
    waitListenerIdle(jiffy);

    if (m_bus.beginATNSequenceHost())
        atnByte(IEC_CMD_UNLISTEN);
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
    if (!enterHostMode()) return false;

    if (!m_bus.beginATNSequenceHost()) { exitHostMode(); return false; }

    bool ok = atnByte(IEC_CMD_LISTEN  | (devnr   & 0x1F), false, true, true);
    if (ok) ok = atnByte(IEC_CMD_CLOSE  | (channel & 0x0F));
    if (ok) ok = atnByte(IEC_CMD_UNLISTEN);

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
    return writeChannel(devnr, channel, data, len, true);
}

bool IECHost::writeChannel(uint8_t devnr, uint8_t channel,
                           const uint8_t* data, uint16_t len, bool eoi,
                           bool jiffy)
{
    if (len == 0) return true;

    m_lastWriteJiffy = false;
    if (!enterHostMode()) return false;

    if (!m_bus.beginATNSequenceHost()) { exitHostMode(); return false; }

    // Ask for the JiffyDOS answer on every ATN byte, the way a C64 with
    // JiffyDOS does. The answer is valid for this session only, so every
    // session asks again instead of trusting a stored result.
    m_atnJiffy = false;
    bool ok = atnByte(IEC_CMD_LISTEN | (devnr   & 0x1F), false, jiffy, jiffy);
    if (ok) ok = atnByte(IEC_CMD_REOPEN | (channel & 0x0F));
    jiffy = ok && m_atnJiffy;

    m_bus.endATNSequenceHost();

    for (uint16_t i = 0; i < len && ok; i++) {
        if (deadlineExpired()) { m_bus.fail("write deadline"); ok = false; break; }
        bool isLast = eoi && (i == len - 1);
        if (jiffy)
            ok = m_bus.transmitJiffyByteHost(data[i], isLast);
        else
            ok = m_bus.transmitIECByteHost(data[i], isLast);
    }
    m_lastWriteJiffy = jiffy;

    // A JiffyDOS send that never got its "ready" or its acknowledge sets no
    // reason of its own, so name it here rather than report an old error.
    if (!ok && !m_bus.hasLastError())
        m_bus.fail(jiffy ? "JiffyDOS send was not acknowledged"
                         : "the listener did not acknowledge the byte");

    waitListenerIdle(jiffy);

    if (m_bus.beginATNSequenceHost())
        atnByte(IEC_CMD_UNLISTEN);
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
    // true = ask for the JiffyDOS answer; readChannel() drops it when the
    // switch is off.
    return (uint8_t)readChannel(devnr, channel, buf, bufSize, eoi, true);
}

uint16_t IECHost::readChannel(uint8_t devnr, uint8_t channel, uint8_t* buf,
                              uint16_t want, bool& eoi, bool detectJiffy)
{
    eoi = false;
    m_lastReadJiffy = false;
    if (want == 0 || buf == nullptr) return 0;
    detectJiffy = wantJiffy(detectJiffy);

    if (!enterHostMode()) return 0;

    if (!m_bus.beginATNSequenceHost()) { exitHostMode(); return 0; }

    m_atnJiffy = false;
    bool ok = atnByte(IEC_CMD_TALK | (devnr & 0x1F), false, detectJiffy, true);
    if (ok) ok = atnByte(IEC_CMD_REOPEN | (channel & 0x0F), false, detectJiffy);
    if (ok && detectJiffy) m_lastReadJiffy = m_atnJiffy;

    if (!ok) {
        m_bus.endATNSequenceHost();
        m_bus.writePinCLK(true);
        m_bus.writePinDATA(true);
        exitHostMode();
        return 0;
    }

    // Role reversal: DATA low says the receiver is ready, CLK is given back,
    // and the drive answers by pulling CLK low. Both lines must be set while
    // ATN is still low: see the capture note in readFileToPsram().
    bool turnedFast = m_bus.endATNSequenceReceiveHost(m_lastReadJiffy ? IEC_TURN_JIFFY_US : IEC_TURN_STD_US);

    // 5ms steps: between two chunks of a file the drive may still be busy with
    // the sectors it just sent, and one missed turn-around loses the rest of
    // the file (measured 2026-12-12: a read stopped after 3000 bytes).
    // A JiffyDOS talker does not pull CLK low: it shows "ready" by releasing
    // CLK, and receiveJiffyByteHost() waits for that itself.
    bool turned = m_lastReadJiffy || turnedFast;
    for (uint8_t i = 0; !turned && i < 200; i++)
        turned = m_bus.waitPinCLK(false, 5000);

    if (!turned) {
        m_bus.fail("no talker turn-around after TALK");
        m_bus.writePinDATA(true);
        exitHostMode();
        return 0;
    }

    uint16_t count = 0;
    while (!eoi && count < want) {
        if (deadlineExpired()) { m_bus.fail("read deadline"); break; }
        uint8_t byte;
        bool recvOk;

        if (m_lastReadJiffy)
            recvOk = m_bus.receiveJiffyByteHost(byte, eoi);
        else
            recvOk = m_bus.receiveIECByteHost(byte, eoi);

        if (!recvOk) break;

        // EOI rides on the last byte, and that byte is data (see
        // readFileToPsram()), so it is kept.
        buf[count++] = byte;
    }

    // In Jiffy the receiver's DATA low means "busy", and the drive keeps the
    // talker role until it sees DATA high. A block read can stop on the byte
    // count instead of EOI, so release DATA and let the drive leave the talker
    // role before UNTALK. Without this the drive never returned to its wait
    // loop and the next U1 was not acknowledged (measured 2026-12-14: the dump
    // stopped after 16 or 32 blocks, then the next run stopped at block 0).
    m_bus.writePinDATA(true);
    delayMicroseconds(200);

    // UNTALK
    if (m_bus.beginATNSequenceHost())
        atnByte(IEC_CMD_UNTALK);
    m_bus.endATNSequenceHost();
    m_bus.writePinCLK(true);
    m_bus.writePinDATA(true);

    exitHostMode();
    return count;
}

// ---------------------------------------------------------------------------
// readFileToPsram — every byte of one file, in one talk session.
//
// Staging a file through readData() gave a byte count that changed from run to
// run (measured 2026-12-12: 11250 to 11256 bytes for the same file, read 200
// bytes at a time): each block starts with its own TALK, and a byte that the
// drive had already begun to send when the previous TALK ended is lost. One
// TALK for the whole file removes every such boundary.
// ---------------------------------------------------------------------------

#define IEC_READ_START_BYTES  (8u * 1024u)
#define IEC_READ_MAX_BYTES    (2u * 1024u * 1024u)

static uint8_t* iecAllocReadBuffer(uint32_t bytes)
{
    // A capability request is a hard filter: ask for PSRAM first, because the
    // internal heap is only a few KB after WiFi starts, then settle for any RAM
    // on a board without PSRAM.
    uint8_t *p = (uint8_t*)heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (p == nullptr)
        p = (uint8_t*)heap_caps_malloc(bytes, MALLOC_CAP_8BIT);
    return p;
}

static uint8_t* iecGrowReadBuffer(uint8_t *buffer, uint32_t bytes)
{
    uint8_t *p = (uint8_t*)heap_caps_realloc(buffer, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (p == nullptr)
        p = (uint8_t*)heap_caps_realloc(buffer, bytes, MALLOC_CAP_8BIT);
    return p;
}


uint8_t* IECHost::readFileToPsram(uint8_t devnr, uint8_t channel, uint32_t& length,
                                  bool detectJiffy)
{
    length = 0;
    m_lastReadJiffy = false;
    detectJiffy = wantJiffy(detectJiffy);

    uint32_t capacity = IEC_READ_START_BYTES;
    uint8_t *buffer = iecAllocReadBuffer(capacity);
    if (buffer == nullptr)
    {
        m_bus.fail("no memory for the read buffer");
        return nullptr;
    }

    if (!enterHostMode())
    {
        heap_caps_free(buffer);
        return nullptr;
    }

    if (!m_bus.beginATNSequenceHost())
    {
        heap_caps_free(buffer);
        exitHostMode();
        return nullptr;
    }

    // A JiffyDOS drive answers the detection marker on every ATN byte and then
    // sends the data with its own byte protocol. A drive without JiffyDOS
    // ignores the marker, so the standard protocol runs below.
    uint8_t prot = IEC_HOST_PROT_NONE;
    m_atnJiffy = false;
    bool ok = atnByte(IEC_CMD_TALK | (devnr & 0x1F), false, detectJiffy, true);
    if (ok) ok = atnByte(IEC_CMD_REOPEN | (channel & 0x0F), false, detectJiffy);
    if (ok && detectJiffy && m_atnJiffy)
    {
        prot = IEC_HOST_PROT_JIFFY;
        m_lastReadJiffy = true;
    }

    if (!ok)
    {
        m_bus.endATNSequenceHost();
        m_bus.writePinCLK(true);
        m_bus.writePinDATA(true);
        heap_caps_free(buffer);
        exitHostMode();
        return nullptr;
    }

    // The same hand-over readData() uses: DATA low, CLK given back, then the
    // drive answers by pulling CLK low.
    //
    // Both lines are set while ATN is still low, the way the C64 KERNAL does it
    // (DATA low, ATN high, CLK high). A capture of a failing load on
    // 2026-12-13 (/tmp/ml_bad.raw, 2 MHz) shows why the order matters: when the
    // host releases ATN first and only then sets DATA low and CLK high, the
    // drive has already released DATA and pulled CLK low by the time those
    // levels appear. The drive then holds CLK low, neither side releases
    // anything, and after its 1 s timeout the read stops at 0 bytes with
    // "talker never released CLK". An interrupt in that short window is enough
    // to trigger it, which is why it happened now and then. Setting the lines
    // first and releasing ATN last (inside the no-interrupt block) removes the
    // window: the drive always sees the receiver ready at once.
    bool turnedFast = m_bus.endATNSequenceReceiveHost(prot == IEC_HOST_PROT_JIFFY ? IEC_TURN_JIFFY_US : IEC_TURN_STD_US);

    // A JiffyDOS talker does not pull CLK low for the turn-around: it shows
    // "ready to send" by releasing CLK, and receiveJiffyByteHost() waits for
    // that itself (readStatus() skips the wait for the same reason).
    bool turned = (prot == IEC_HOST_PROT_JIFFY) || turnedFast;
    for (uint8_t i = 0; !turned && i < 200; i++)
        turned = m_bus.waitPinCLK(false, 5000);

    if (!turned)
    {
        m_bus.fail("no talker turn-around after TALK");
        m_bus.writePinDATA(true);
        heap_caps_free(buffer);
        exitHostMode();
        return nullptr;
    }

    bool eoi = false;
    while (!eoi)
    {
        if (deadlineExpired()) { m_bus.fail("read deadline"); break; }

        if (length == capacity)
        {
            uint32_t grown = capacity * 2;
            if (grown > IEC_READ_MAX_BYTES) grown = IEC_READ_MAX_BYTES;
            if (grown == capacity) { m_bus.fail("file is larger than 2 MB"); break; }

            uint8_t *bigger = iecGrowReadBuffer(buffer, grown);
            if (bigger == nullptr) { m_bus.fail("no memory to grow the read buffer"); break; }

            buffer = bigger;
            capacity = grown;
        }

        uint8_t byte;
        bool recvOk = (prot == IEC_HOST_PROT_JIFFY)
                    ? m_bus.receiveJiffyByteHost(byte, eoi)
                    : m_bus.receiveIECByteHost(byte, eoi);
        if (!recvOk) break;

        // Both protocols flag EOI on the last byte itself, and that byte is
        // data: the standard talker holds CLK high before it, the receiver
        // acknowledges, and "the character itself will still be coming"
        // (pagetable.com/201, End of Stream). Dropping it cut the last byte
        // off every file: T1 ended at the 'p' of "`ml.1.spr".
        buffer[length++] = byte;
    }

    if (m_bus.beginATNSequenceHost())
        atnByte(IEC_CMD_UNTALK);
    m_bus.endATNSequenceHost();
    m_bus.writePinCLK(true);
    m_bus.writePinDATA(true);

    exitHostMode();

    // A stream that did not end with EOI is a failed read, not a short file.
    if (!eoi)
    {
        heap_caps_free(buffer);
        return nullptr;
    }

    return buffer;
}


bool IECHost::closeChannel(uint8_t devnr, uint8_t channel)
{
    return cmdClose(devnr, channel);
}


// ---------------------------------------------------------------------------
// resetBus — pulse the RESET line, or free a held bus when the board cannot
// drive that line.
// Returns false when RESET is wired input only (lolin-d32-pro: GPIO34). The
// drives cannot be reset from here, so a bus that a device left held gets one
// ATN pulse instead: the 1541 restarts its serial code at $E85B on ATN.
// ---------------------------------------------------------------------------

bool IECHost::resetBus()
{
    if (!m_bus.writePinRESET(false))   // assert
    {
        m_bus.clearBusHold();
        return false;
    }

    delayMicroseconds(500);
    m_bus.writePinRESET(true);         // release

    for (int i = 0; i < 500; i++)
        delayMicroseconds(1000);  // 500 ms re-init wait

    return true;
}
