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

#include "IECBlockMover.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#define IEC_MOVER_CHANNEL 2
#define IEC_MOVER_BLOCK   256

// The DOS code at the start of a status line, 99 when there is none.
static uint8_t statusCode(const char* s)
{
    if (s[0] < '0' || s[0] > '9' || s[1] < '0' || s[1] > '9') return 99;
    return (uint8_t)((s[0] - '0') * 10 + (s[1] - '0'));
}

// About a quarter of the blocks have one late JiffyDOS byte (see
// transmitJiffyByteHost()), so a block may need several tries.
#define IEC_MOVER_LATE_TRIES 10

bool IECStandardMover::cancelled()
{
    if (m_cancelled == nullptr || !m_cancelled()) return false;
    snprintf(m_error, sizeof(m_error), "cancelled");
    return true;
}

bool IECStandardMover::command(const char* cmd, bool repeatLate, bool* suspect)
{
    if (suspect) *suspect = false;
    uint8_t failures = 0;
    for (uint8_t tries = 0; tries < IEC_MOVER_LATE_TRIES; tries++)
    {
        // Always the standard protocol: a JiffyDOS byte the host sent a few us
        // late can arrive with wrong bits, and a U2 with a wrong track or
        // sector digit writes the block to another place on the disk.
        uint32_t late = m_host.jiffyStats().stdTxLate;
        bool ok = m_host.sendCommandReopen(m_devnr, cmd, false);
        bool wasLate = m_host.jiffyStats().stdTxLate != late;
        if (suspect && (!ok || wasLate)) *suspect = true;
        if (ok && (!wasLate || !repeatLate)) return true;
        if (ok)
        {
            // A byte that started late may have ended the command early (the
            // drive reads the gap as EOI). The command is complete only when
            // every byte was on time.
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }
        if (++failures >= 3 || cancelled()) break;
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
    return false;
}

bool IECStandardMover::takeStrayBlock(uint16_t* t, uint8_t* s)
{
    if (m_strayCount == 0) return false;
    m_strayCount--;
    *t = m_strayT[m_strayCount];
    *s = m_strayS[m_strayCount];
    return true;
}
uint8_t IECStandardMover::status(char* buf, uint8_t size)
{
    buf[0] = '\0';
    if (m_host.readStatus(m_devnr, buf, size) == 0) return 99;
    return statusCode(buf);
}

// Channel order matters: CLOSE 15 closes every open file on a 1541 (ROM
// $DAD4), so channel 15 is reset BEFORE the block channel is opened, and then
// opened once for the whole transfer. Every later command is PRINT#15.
bool IECStandardMover::openChannels()
{
    // A drive that was just reset (the UI of an `iec scan`) holds DATA low
    // for a while after it first lets go: a write started right after a scan
    // failed here with "listener did not release DATA" (2026-12-15). So try
    // a few times, 1 s apart.
    for (uint8_t i = 0; ; i++)
    {
        m_host.resetStatusChannel(m_devnr);
        if (m_host.openForRead(m_devnr, IEC_MOVER_CHANNEL, "#") &&
            m_host.openCommandChannel(m_devnr))
            break;
        snprintf(m_error, sizeof(m_error), "cannot open the block channel: %s",
                 m_host.lastError());
        if (i + 1 >= 3 || cancelled()) return false;
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
    // The drive can still be settling the new channel; a command that arrives
    // in that window is not answered (measured 2026-12-14: "no status").
    vTaskDelay(pdMS_TO_TICKS(500));
    return true;
}

bool IECStandardMover::begin(uint8_t devnr, IECImageFormat fmt, uint8_t partition, IECDriveType drive)
{
    m_devnr = devnr;
    m_error[0] = '\0';

    if (!openChannels()) return false;

    char st[64];
    // A drive of unknown type gets no U0>M1: its DOS may not know it, and a D71
    // from it was asked for by the file name (the dump says so).
    if (fmt == IEC_IMG_D71 && drive == IEC_DRV_1571)
    {
        // a 1571 in 1541 mode reads only side 1
        if (!command("U0>M1") || status(st, sizeof(st)) != 0)
        {
            snprintf(m_error, sizeof(m_error), "U0>M1 failed: %s", st[0] ? st : m_host.lastError());
            return false;
        }
        // A 1571 takes "double-sided" from the BAM of the disk when it
        // initializes it; without this a disk it last saw in 1541 mode stays
        // single-sided and track 36 answers 66 (2026-12-15). The status is not
        // checked: a disk error here shows up again, per block, in the transfer.
        if (command("I0")) status(st, sizeof(st));
        // The mode switch drops the "#" buffer: the U1 that followed answered
        // 70,NO CHANNEL on a 1571 (2026-12-15). Open both channels again.
        if (!openChannels()) return false;
    }
    if (partition != 0)
    {
        char cmd[8];
        snprintf(cmd, sizeof(cmd), "CP%u", (unsigned) partition);
        uint8_t code = command(cmd) ? status(st, sizeof(st)) : 99;
        if (code != 0 && code != 2)       // 02,PARTITION SELECTED
        {
            snprintf(m_error, sizeof(m_error), "%s failed: %s", cmd, st[0] ? st : m_host.lastError());
            return false;
        }
    }
    return true;
}

IECBlockResult IECStandardMover::readBlock(uint16_t t, uint8_t s, uint8_t buf[256], uint8_t* dosCode)
{
    *dosCode = 0;
    char cmd[32];
    snprintf(cmd, sizeof(cmd), "U1 %u 0 %u %u", (unsigned) IEC_MOVER_CHANNEL, (unsigned) t, (unsigned) s);

    // A short block (the drive still busy with the U1, or channel 2 left
    // without a talker) is retried with both channels reopened: up to 3 times,
    // because a drive busy with a sector ignores a reset for several seconds.
    for (uint8_t attempt = 0; attempt < 4; attempt++)
    {
        if (attempt > 0)
        {
            if (cancelled()) return IEC_BLK_FATAL;
            vTaskDelay(pdMS_TO_TICKS(1000));
            if (!openChannels()) continue;
        }

        if (!command(cmd, true))
        {
            snprintf(m_error, sizeof(m_error), "U1 %u/%u failed: %s",
                     (unsigned) t, (unsigned) s, m_host.lastError());
            continue;
        }

        char st[64];
        uint8_t code = status(st, sizeof(st));
        if (code >= 20 && code <= 29)
        {
            *dosCode = code;
            return IEC_BLK_DRIVE_ERROR;
        }
        if (code != 0)
        {
            snprintf(m_error, sizeof(m_error), "U1 %u/%u: %s",
                     (unsigned) t, (unsigned) s, st[0] ? st : "no status");
            // 30-34 is a garbled command (a bus fault) and "no status" a drive
            // still busy: both are retried. Any other code is the drive's answer.
            if (code != 99 && (code < 30 || code > 34)) { *dosCode = code; return IEC_BLK_FATAL; }
            continue;
        }

        // U1 does not move the buffer pointer (1541 ROM $CD5F): without B-P
        // the next read starts where the last one ended.
        if (!command("B-P 2 0", true))
        {
            snprintf(m_error, sizeof(m_error), "B-P %u/%u failed: %s",
                     (unsigned) t, (unsigned) s, m_host.lastError());
            continue;
        }

        // A JiffyDOS byte the host sampled late may be wrong (rxLate counts
        // it): the sector is still in the drive's buffer, so read it again.
        uint16_t n = 0;
        for (uint8_t again = 0; again < IEC_MOVER_LATE_TRIES; again++)
        {
            if (again > 0)
            {
                vTaskDelay(pdMS_TO_TICKS(10));   // off the phase of the stall
                if (!command("B-P 2 0", true)) { n = 0; break; }
            }
            uint32_t late = m_host.jiffyStats().rxLate;
            bool eoi = false;
            n = m_host.readChannel(m_devnr, IEC_MOVER_CHANNEL, buf, IEC_MOVER_BLOCK, eoi);
            m_dataJiffy = m_host.lastReadUsedJiffy();
            // The drive flags EOI on the last byte of the buffer. 256 bytes
            // without it means a byte was gained (a stray first byte, as the
            // 1581 gave before the turn-around wait) and the block is shifted.
            if (n == IEC_MOVER_BLOCK && !eoi)
            {
                n = 0;
                snprintf(m_error, sizeof(m_error), "block %u/%u: no EOI on byte 256", (unsigned) t, (unsigned) s);
                continue;
            }
            if (n != IEC_MOVER_BLOCK || m_host.jiffyStats().rxLate == late) break;
            n = 0;
            snprintf(m_error, sizeof(m_error), "block %u/%u read late %u times", (unsigned) t, (unsigned) s,
                     (unsigned) IEC_MOVER_LATE_TRIES);
        }
        if (n == IEC_MOVER_BLOCK) return IEC_BLK_OK;

        snprintf(m_error, sizeof(m_error), "block %u/%u short (%u bytes): %s",
                 (unsigned) t, (unsigned) s, (unsigned) n, m_host.lastError());
    }
    return IEC_BLK_FATAL;
}

IECBlockResult IECStandardMover::writeBlock(uint16_t t, uint8_t s, const uint8_t buf[256], uint8_t* dosCode)
{
    *dosCode = 0;

    // Nothing is on the disk until the U2, so a block that did not arrive
    // whole is sent again: a JiffyDOS byte sent late may carry wrong bits
    // (txLate; 5 bytes in a 683-block write, 2026-12-15), a standard byte that
    // started late may have been read as EOI (stdTxLate), and a byte the drive
    // did not acknowledge left the transfer behind (a 1571 write, block 46/17,
    // 2026-12-15).
    for (uint8_t attempt = 0; ; attempt++)
    {
        // The data goes in at buffer position 0: OPEN "#" leaves the pointer at 1.
        if (!command("B-P 2 0", true))
        {
            snprintf(m_error, sizeof(m_error), "B-P %u/%u failed: %s",
                     (unsigned) t, (unsigned) s, m_host.lastError());
            return IEC_BLK_FATAL;
        }
        // No EOI: PRINT#2 does not flag one either, and the block is complete
        // at 256 bytes.
        uint32_t late = m_host.jiffyStats().txLate + m_host.jiffyStats().stdTxLate;
        bool sent = m_host.writeChannel(m_devnr, IEC_MOVER_CHANNEL, buf, IEC_MOVER_BLOCK, false);
        if (sent) m_dataJiffy = m_host.lastWriteUsedJiffy();
        if (sent && m_host.jiffyStats().txLate + m_host.jiffyStats().stdTxLate == late) break;
        if (sent)
            snprintf(m_error, sizeof(m_error), "block %u/%u sent late %u times", (unsigned) t, (unsigned) s,
                     (unsigned) IEC_MOVER_LATE_TRIES);
        else
            snprintf(m_error, sizeof(m_error), "block write %u/%u failed: %s",
                     (unsigned) t, (unsigned) s, m_host.lastError());
        if (attempt + 1 >= IEC_MOVER_LATE_TRIES || cancelled()) return IEC_BLK_FATAL;
        if (sent)
            vTaskDelay(pdMS_TO_TICKS(10));       // off the phase of the stall
        else
        {
            // the channel is out of step with the drive: start it again
            vTaskDelay(pdMS_TO_TICKS(1000));
            if (!openChannels()) return IEC_BLK_FATAL;
        }
    }

    char cmd[32];
    snprintf(cmd, sizeof(cmd), "U2 %u 0 %u %u", (unsigned) IEC_MOVER_CHANNEL, (unsigned) t, (unsigned) s);
    bool suspect = false;
    bool sent = command(cmd, true, &suspect);
    // A try that failed or was late may have run as a shorter U2 that wrote
    // this block to another sector: the caller writes that one again.
    if (suspect)
    {
        uint8_t targets[2];
        uint8_t n = iecU2StrayTargets(s, targets);
        for (uint8_t i = 0; i < n; i++)
        {
            if (m_strayCount >= IEC_MOVER_STRAY_MAX)
            {
                snprintf(m_error, sizeof(m_error), "U2 %u/%u: too many blocks to repair", (unsigned) t, (unsigned) s);
                return IEC_BLK_FATAL;
            }
            m_strayT[m_strayCount] = t;
            m_strayS[m_strayCount++] = targets[i];
        }
    }
    if (!sent)
    {
        snprintf(m_error, sizeof(m_error), "U2 %u/%u failed: %s",
                 (unsigned) t, (unsigned) s, m_host.lastError());
        return IEC_BLK_FATAL;
    }

    // A sector write takes about 20 ms; a status read during it gets no
    // answer.
    vTaskDelay(pdMS_TO_TICKS(100));
    char st[64];
    uint8_t code = status(st, sizeof(st));
    if (code == 0) return IEC_BLK_OK;

    *dosCode = code;
    snprintf(m_error, sizeof(m_error), "U2 %u/%u: %s",
             (unsigned) t, (unsigned) s, st[0] ? st : "no status");
    return (code >= 20 && code <= 29) ? IEC_BLK_DRIVE_ERROR : IEC_BLK_FATAL;
}

bool IECStandardMover::formatDisk(const char* cmd)
{
    // N needs the drive's buffers: give back the one "#" holds
    m_host.closeChannel(m_devnr, IEC_MOVER_CHANNEL);
    if (!command(cmd))
    {
        snprintf(m_error, sizeof(m_error), "%s failed: %s", cmd, m_host.lastError());
        return false;
    }
    // The drive answers nothing until the format is done (a double-sided 1571
    // format takes over a minute): every status read in that time fails after
    // 1 s, so keep asking, for up to 4 minutes.
    vTaskDelay(pdMS_TO_TICKS(5000));
    char st[64];
    st[0] = '\0';
    uint8_t code = 99;
    for (uint16_t i = 0; i < 240 && code == 99; i++)
    {
        code = status(st, sizeof(st));
        if (code == 99) vTaskDelay(pdMS_TO_TICKS(1000));
    }
    if (code != 0)
    {
        snprintf(m_error, sizeof(m_error), "%s: %s", cmd, st[0] ? st : "no answer from the drive");
        return false;
    }
    return openChannels();
}

void IECStandardMover::reinitialize()
{
    char st[64];
    if (command("I0")) status(st, sizeof(st));
}

void IECStandardMover::end()
{
    m_host.closeChannel(m_devnr, IEC_MOVER_CHANNEL);
    m_host.closeChannel(m_devnr, IEC_CHANNEL_CMD);
}
