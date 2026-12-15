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

// Block access to a physical drive for "iec dump/write/copy". A mover moves
// one 256-byte block between the host and the drive; the transfer method (the
// standard command channel now, a fast loader later) is behind this interface.

#ifndef IEC_BLOCK_MOVER_H
#define IEC_BLOCK_MOVER_H

#include <stdint.h>

#include "IECHost.h"
#include "iec_disk_image.h"

enum IECBlockResult : uint8_t {
    IEC_BLK_OK,           // the block moved
    IEC_BLK_DRIVE_ERROR,  // the drive reported a disk error (20-29) in *dosCode
    IEC_BLK_FATAL         // the bus or the drive failed after the retries
};

class IECBlockMover
{
public:
    virtual ~IECBlockMover() = default;
    // partition 0 = none (the drive's current one)
    virtual bool begin(uint8_t devnr, IECImageFormat fmt, uint8_t partition) = 0;
    virtual IECBlockResult readBlock(uint16_t t, uint8_t s, uint8_t buf[256], uint8_t* dosCode) = 0;
    virtual IECBlockResult writeBlock(uint16_t t, uint8_t s, const uint8_t buf[256], uint8_t* dosCode) = 0;
    virtual void end() = 0;
    virtual const char* lastError() const = 0;
};

// OpenCBM's standard transfer: U1/U2 on channel 15 and the block buffer on
// channel 2 ("#"). Uses JiffyDOS bytes when the host switch is on and the
// drive answers.
class IECStandardMover : public IECBlockMover
{
public:
    explicit IECStandardMover(IECHost& host) : m_host(host) {}

    bool begin(uint8_t devnr, IECImageFormat fmt, uint8_t partition) override;
    IECBlockResult readBlock(uint16_t t, uint8_t s, uint8_t buf[256], uint8_t* dosCode) override;
    IECBlockResult writeBlock(uint16_t t, uint8_t s, const uint8_t buf[256], uint8_t* dosCode) override;
    void end() override;
    const char* lastError() const override { return m_error; }

    // Format the disk with cmd (e.g. "N0:D71,XX") and wait for the drive to
    // finish; the block channel is open again afterwards.
    bool formatDisk(const char* cmd);

    // I0: the drive reads the BAM again. After writing a disk, so the drive
    // sees what is on it now (a 1571 keeps "double-sided" until then).
    void reinitialize();

    // Whether the last block's data went over JiffyDOS (commands never do).
    bool dataUsedJiffy() const { return m_dataJiffy; }

private:
    bool command(const char* cmd);              // PRINT#15 with retries
    uint8_t status(char* buf, uint8_t size);    // read channel 15, returns the code
    bool openChannels();                        // reset 15, open 2 "#", open 15

    IECHost& m_host;
    uint8_t  m_devnr = 0;
    char     m_error[96] = { 0 };
    bool     m_dataJiffy = false;
};

#endif // IEC_BLOCK_MOVER_H
