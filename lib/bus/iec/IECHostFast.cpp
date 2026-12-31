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

// -----------------------------------------------------------------------------
// IECHostFast.cpp: the host-mode transactions of Fast Serial.
//
// Bytes under ATN and the commands are standard bytes (image Host); everything
// over SRQ is in protocol/fastserial.cpp (image Fast). The image changes only
// where Meatloaf holds the bus or the drive waits for it.
// -----------------------------------------------------------------------------

#include "IECHost.h"
#include "IECBusHandlerInternal.h"
#include "iec_burst.h"
#include "protocol/fastserial.h"

#include <cstdio>

#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

// A drive may have to start its motor and look for the file or sector first
#define IEC_FAST_START_US 5000000

bool IECHost::hasSrq() const
{
#ifdef IEC_SPLIT_SRQ
    return m_bus.m_pinSRQ != 0xFF && m_bus.m_pinSRQout != 0xFF;
#else
    return m_bus.m_pinSRQ != 0xFF;
#endif
}

// Tell the drives that this host is fast: 8 clocks on SRQ. It holds until the
// next UNTALK or UNLISTEN. Leaves the image Host loaded.
void IECHost::fastRequest()
{
    m_bus.writePinSRQ(true);        // also sets the output up for the fast code
    m_bus.m_region.load(IECImage::Fast);
    m_bus.sendFastRequestHost();
    m_bus.m_region.load(IECImage::Host);
    delayMicroseconds(100);
}

// Sets the reason of a failed transfer. True if it did not fail.
bool IECHost::fastResult(const char* what, uint8_t result, uint32_t bytes)
{
    const char *why;
    switch ((fastserial::Result) result)
    {
        case fastserial::Result::Ok:        return true;
        case fastserial::Result::NoStart:   why = "nothing came"; break;
        case fastserial::Result::LostClock: why = "the clock stopped inside a byte"; break;
        default:                            why = "an interrupt held up a byte"; break;
    }
    static char text[80];
    snprintf(text, sizeof(text), "%s after %lu bytes: %s", what, (unsigned long) bytes, why);
    m_bus.fail(text);
    return false;
}

bool IECHost::fastProbe(uint8_t devnr, uint8_t &clocks)
{
    clocks = 0;
    if (!enterHostMode()) return false;
    fastRequest();
    if (!m_bus.beginATNSequenceHost()) { exitHostMode(); return false; }

    bool ok = atnByte(IEC_CMD_LISTEN | (devnr & 0x1F), false, false);
    if (ok) ok = atnByte(IEC_CMD_REOPEN | IEC_CHANNEL_CMD, false, false);
    m_bus.endATNSequenceHost();

    if (ok)
    {
        // The drive answers when CLK is released, before it releases DATA. ATN
        // follows at once: the drive would take a longer pause for an EOI.
        m_bus.m_region.load(IECImage::Fast);
        ok = m_bus.countFastAnswerHost(clocks);
        if (!ok) m_bus.fail("the drive did not get ready for a byte");
    }

    if (m_bus.beginATNSequenceHost())
    {
        m_bus.m_region.load(IECImage::Host);
        atnByte(IEC_CMD_UNLISTEN, false, false);
    }
    m_bus.endATNSequenceHost();
    exitHostMode();
    return ok;
}

uint8_t* IECHost::readFileFast(uint8_t devnr, uint8_t channel, uint32_t &length, IECFastReport &report)
{
    length = 0;
    report = IECFastReport();
    uint32_t capacity = IEC_READ_START_BYTES;
    uint8_t *buffer = iecAllocReadBuffer(capacity);
    if (buffer == nullptr) { m_bus.fail("no memory for the read buffer"); return nullptr; }
    if (!enterHostMode()) { heap_caps_free(buffer); return nullptr; }

    fastRequest();
    bool ok = m_bus.beginATNSequenceHost();
    if (ok)
    {
        ok = atnByte(IEC_CMD_TALK | (devnr & 0x1F), false, false);
        if (ok) ok = atnByte(IEC_CMD_REOPEN | (channel & 0x0F), false, false);
        if (!ok) m_bus.endATNSequenceHost();
    }
    if (ok)
    {
        // DATA stays low from here until the first byte, so the drive waits
        ok = m_bus.endATNSequenceReceiveHost(IEC_TURN_STD_US);
        for (uint8_t i = 0; !ok && i < 200; i++)
            ok = m_bus.waitPinCLK(false, 5000);
        if (!ok) m_bus.fail("no talker turn-around after TALK");
        delayMicroseconds(700);     // a 1571 that is not addressed pulls DATA low in this time
        m_bus.m_atnReleaseGuard = false;
        m_bus.m_region.load(IECImage::Fast);
    }

    bool eoi = false;
    while (ok && !eoi)
    {
        if (deadlineExpired()) { m_bus.fail("read deadline"); ok = false; break; }
        if (length == capacity)
        {
            uint8_t *bigger = capacity < IEC_READ_MAX_BYTES ? iecGrowReadBuffer(buffer, capacity * 2) : nullptr;
            if (bigger == nullptr) { m_bus.fail("no memory for the file, or it is over 2 MB"); ok = false; break; }
            buffer = bigger;
            capacity *= 2;
        }
        IECBusHandler::FastBlock block { buffer + length, 1024, IEC_FAST_START_US };
        ok = m_bus.receiveFastBytesHost(block, report.fastBytes, eoi);
        length += block.done;
        report.us += block.us;
        if (!ok) fastResult("fast read", block.result, length);
    }
    report.bytes = length;

    m_bus.m_region.load(IECImage::Host);
    if (m_bus.beginATNSequenceHost())
        atnByte(IEC_CMD_UNTALK, false, false);
    m_bus.endATNSequenceHost();
    exitHostMode();

    if (!ok)
    {
        heap_caps_free(buffer);
        return nullptr;
    }
    return buffer;
}

// Host mode, then the command, with the host fast. The drive goes on with the
// burst handshake after it, so this leaves the bus free and the image Fast loaded.
// If it fails host mode has ended.
bool IECHost::burstBegin(uint8_t devnr, const uint8_t* cmd, uint8_t len)
{
    if (!enterHostMode()) return false;
    const uint32_t late = m_bus.jiffyStats().stdTxLate;
    fastRequest();
    bool ok = m_bus.beginATNSequenceHost();
    if (ok)
    {
        ok = atnByte(IEC_CMD_LISTEN | (devnr & 0x1F), false, false);
        if (ok) ok = atnByte(IEC_CMD_REOPEN | IEC_CHANNEL_CMD, false, false);
        m_bus.endATNSequenceHost();
        for (uint8_t i = 0; i < len && ok; i++)
            ok = m_bus.transmitIECByteHost(cmd[i], i == len - 1);
        waitListenerIdle(false);
        fastRequest();
        if (m_bus.beginATNSequenceHost())
            atnByte(IEC_CMD_UNLISTEN, false, false);
        else
            ok = false;
        m_bus.endATNSequenceHost();
        m_bus.writePinCLK(true);
        m_bus.writePinDATA(true);
    }
    // A late byte may have reached the drive as another one, so it may be
    // running a different command: end that before it gets any data.
    if (ok && m_bus.jiffyStats().stdTxLate != late)
    {
        m_bus.fail("an interrupt held up the command");
        ok = false;
    }
    if (!ok)
    {
        burstEnd(false);
        return false;
    }
    m_bus.m_region.load(IECImage::Fast);
    return true;
}

// After the data. A drive that is still inside its command stops at ATN.
void IECHost::burstEnd(bool ok)
{
    m_bus.m_region.load(IECImage::Host);
    m_bus.writePinSRQ(true);
    m_bus.writePinCLK(true);
    m_bus.writePinDATA(true);
    if (!ok)
    {
        // keep the reason and the levels of the failure itself
        const char *why = m_bus.m_lastError;
        const uint8_t levels = m_bus.m_lastLevels;
        if (m_bus.beginATNSequenceHost())
            atnByte(IEC_CMD_UNLISTEN, false, false);
        m_bus.endATNSequenceHost();
        m_bus.m_lastError = why;
        m_bus.m_lastLevels = levels;
    }
    exitHostMode();
}

bool IECHost::burstCommand(uint8_t devnr, const uint8_t* cmd, uint8_t len)
{
    if (!burstBegin(devnr, cmd, len)) return false;
    burstEnd(true);
    return true;
}

uint8_t* IECHost::burstLoad(uint8_t devnr, const char* name, uint32_t &length, IECFastReport &report)
{
    length = 0;
    report = IECFastReport();
    uint8_t cmd[42];
    const size_t len = iecBurstLoad(cmd, sizeof(cmd), name);
    if (len == 0) { m_bus.fail("the file name is empty or too long"); return nullptr; }

    uint32_t capacity = IEC_READ_START_BYTES;
    uint8_t *buffer = iecAllocReadBuffer(capacity);
    if (buffer == nullptr) { m_bus.fail("no memory for the read buffer"); return nullptr; }
    if (!burstBegin(devnr, cmd, len)) { heap_caps_free(buffer); return nullptr; }

    bool ok = true, last = false, clk = true;
    while (ok && !last)
    {
        // the count of the last block arrives with its status
        IECBusHandler::FastBlock head { &report.status, 1, IEC_FAST_START_US, clk };
        ok = m_bus.receiveBurstHost(head);
        clk = head.clk;
        if (length == 0) report.firstUs = head.firstUs;
        report.us += head.us;
        if (!ok) { fastResult("burst load", head.result, length); break; }

        uint32_t want = IEC_BURST_LOAD_BYTES, least = want;
        last = report.status == IEC_BURST_LOAD_LAST;
        if (last)
        {
            uint8_t count;
            IECBusHandler::FastBlock size { &count, 1, 100000, clk };
            ok = m_bus.receiveBurstHost(size);
            clk = size.clk;
            if (!ok) { fastResult("burst load", size.result, length); break; }
            want = least = count;
            // The drive counts two bytes too few when the file has only one
            // block (1571-02 to 1571-05): 0 for 2 bytes, 255 for 1. Ask for
            // the two, and go by the count when they do not come.
            if (length == 0)
            {
                if (count != 254) want = (uint8_t)(count + 2);
                least = count < want ? count : want;
            }
        }
        else if (iecBurstFailed(report.status))
        {
            m_bus.fail(report.status == 2 ? "file not found" : iecBurstErrorText(report.status));
            ok = false;
            break;
        }

        if (length + IEC_BURST_LOAD_BYTES + 2 > capacity)
        {
            uint8_t *bigger = capacity < IEC_READ_MAX_BYTES ? iecGrowReadBuffer(buffer, capacity * 2) : nullptr;
            if (bigger == nullptr) { m_bus.fail("no memory for the file, or it is over 2 MB"); ok = false; break; }
            buffer = bigger;
            capacity *= 2;
        }
        IECBusHandler::FastBlock block { buffer + length, want, 100000, clk };
        ok = m_bus.receiveBurstHost(block);
        clk = block.clk;
        length += block.done;
        report.us += block.us;
        if (!ok && last && block.done == least &&
            block.result == (uint8_t) fastserial::Result::NoStart)
            ok = true;
        if (!ok) fastResult("burst load", block.result, length);
    }
    report.bytes = length;
    burstEnd(ok);

    if (!ok)
    {
        heap_caps_free(buffer);
        return nullptr;
    }
    return buffer;
}

bool IECHost::burstRead(uint8_t devnr, const uint8_t* cmd, uint8_t len, uint8_t* data,
                        uint8_t count, IECFastReport &report)
{
    report = IECFastReport();
    if (!burstBegin(devnr, cmd, len)) return false;

    bool ok = true, clk = true;
    for (uint8_t i = 0; i < count && ok; i++)
    {
        IECBusHandler::FastBlock head { &report.status, 1, IEC_FAST_START_US, clk };
        ok = m_bus.receiveBurstHost(head);
        if (i == 0) report.firstUs = head.firstUs;
        report.us += head.us;
        if (!ok) { fastResult("burst read", head.result, report.bytes); break; }
        if (iecBurstFailed(report.status))
        {
            m_bus.fail(iecBurstErrorText(report.status));
            ok = false;
            break;
        }

        IECBusHandler::FastBlock block { data + report.bytes, 256, 100000, head.clk };
        ok = m_bus.receiveBurstHost(block);
        clk = block.clk;
        report.bytes += block.done;
        report.us += block.us;
        if (!ok) fastResult("burst read", block.result, report.bytes);
    }
    burstEnd(ok);
    return ok;
}

bool IECHost::burstWrite(uint8_t devnr, const uint8_t* cmd, uint8_t len, const uint8_t* data,
                         uint8_t count, IECFastReport &report)
{
    report = IECFastReport();
    if (!burstBegin(devnr, cmd, len)) return false;

    bool ok = true, clk = true;
    for (uint8_t i = 0; i < count && ok; i++)
    {
        IECBusHandler::FastBlock block { const_cast<uint8_t*>(data) + report.bytes, 256, IEC_FAST_START_US, clk };
        ok = m_bus.sendBurstHost(block, report.status);
        clk = block.clk;
        if (i == 0) report.firstUs = block.firstUs;
        report.bytes += block.done;
        report.us += block.us;
        if (!ok)
            fastResult(block.done == 256 ? "status of the burst write" : "burst write", block.result, report.bytes);
        else if (iecBurstFailed(report.status))
        {
            m_bus.fail(iecBurstErrorText(report.status));
            ok = false;
        }
    }
    burstEnd(ok);
    return ok;
}

bool IECHost::burstWriteAbandon(uint8_t devnr, const uint8_t* cmd, uint8_t len)
{
    if (!burstBegin(devnr, cmd, len)) return false;
    vTaskDelay(pdMS_TO_TICKS(100));     // until the drive waits for the first byte
    burstEnd(false);
    return true;
}
