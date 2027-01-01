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

#ifndef IEC_DOS_HOST_H
#define IEC_DOS_HOST_H

// What a DOS may ask of the drive it runs on. iecDrive implements every member
// as a one-line forward; the DOS never reaches into iecDrive directly. Anything
// new the DOS needs is added here -- never as a friend.

#include <cstdint>
#include <string>

class MFile;
class iecChannelHandler;
class driveMemory;

class DosHost {
public:
  virtual ~DosHost() = default;
  virtual void     dosSetStatus(uint8_t code, uint8_t trk = 0, uint8_t sec = 0) = 0;
  virtual void     dosSetStatusMessage(uint8_t code, const std::string& msg) = 0;
  virtual void     dosSetStatusData(const char* data, uint8_t len) = 0;   // SystemFileDevice::setStatus
  virtual uint8_t  dosStatusCode() = 0;
  virtual MFile*   dosCwd() = 0;
  virtual void     dosSetCwd(const std::string& path) = 0;
  virtual iecChannelHandler* dosChannel(uint32_t n) = 0;                 // nullptr if n>15 or closed
  virtual void     dosClearReadBuffer(uint8_t channel) = 0;
  virtual bool     dosPositionChannel(uint32_t ch, uint32_t pos, bool within_block) = 0;
  // U1/U2 (cbm=false) and B-R/B-W (cbm=true) on a direct-access channel:
  // between the disk block and the channel's 256-byte buffer.
  virtual bool     dosBlockTransfer(uint8_t ch, uint8_t t, uint8_t s, bool for_write, bool cbm) = 0;
  // The 256 bytes of the block buffer of a direct-access channel, nullptr if
  // the channel is not one
  virtual const uint8_t *dosBlockData(uint8_t ch) = 0;
  virtual void     dosChangePartition(int pnum) = 0;
  virtual void     dosTapeCommand(const std::string& command) = 0;
  virtual driveMemory& dosMemory() = 0;
  virtual bool     dosEnableFastLoader(uint8_t family, bool enable) = 0;
  // A loader resident in the drive's DOS rather than uploaded (IEC_FLV_* /
  // IEC_FLRX_*): the next M-E that detects nothing starts it. False when no
  // session could run (not compiled in, or the family is disabled).
  virtual bool     dosArmResidentFastLoader(uint8_t variant, uint8_t rxtx) = 0;
  virtual void     dosReset() = 0;
  virtual uint8_t  dosDeviceNumber() = 0;
  // Until RESET. False when another active device has the number.
  virtual bool     dosChangeDeviceNumber(uint8_t devnr) = 0;
  // U0>B0 / U0>B1: pause Fast Serial until RESET, or end the pause. False when
  // asked to turn it on while ES- holds.
  virtual bool     dosPauseFastSerial(bool pause) = 0;

  // Per-drive write protect (the sd2iec W-1 / W-0 command).
  virtual bool     dosWriteProtected() = 0;
  virtual void     dosSetWriteProtected(bool enable) = 0;

  // Sleep/wake a device by ID, or the current device if no ID given.
  virtual void     dosSleepDevice(uint8_t devnr) = 0;
  virtual void     dosWakeDevice(uint8_t devnr) = 0;

  // VDrive mode (Meatloaf.use_vdrive) and VDrive's image creation, which the
  // N: command uses when that mode is on.
  virtual bool     dosUseVDrive() = 0;
  virtual bool     dosCreateDiskImage(const std::string& url, const std::string& diskname) = 0;

  // Per-drive UTF-8 passthrough: when true, the IEC wire carries UTF-8
  // verbatim (no PETSCII or ACE translation).
  virtual bool     dosUtf8Mode() const = 0;
  virtual void     dosSetUtf8Mode(bool enable) = 0;
};

#endif
