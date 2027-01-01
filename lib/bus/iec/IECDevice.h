// -----------------------------------------------------------------------------
// Copyright (C) 2024 David Hansel
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 3 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program; if not, write to the Free Software Foundation,
// Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301  USA
// -----------------------------------------------------------------------------

#ifndef IECDEVICE_H
#define IECDEVICE_H

#include "IECConfig.h"
#include <stdint.h>

class IECBusHandler;

class IECDevice
{
 friend class IECBusHandler;

 public:
  // pinATN should preferrably be a pin that can handle external interrupts
  // (e.g. 2 or 3 on the Arduino UNO), if not then make sure the task() function
  // gets called at least once evey millisecond, otherwise "device not present" 
  // errors may result
  IECDevice(uint8_t devnr = 0xFF);

  // call this to change the device number
  void setDeviceNumber(uint8_t devnr);
  uint8_t getDeviceNumber() const;

  // The number the device is set up with. getDeviceNumber() differs from it
  // between IECBusHandler::changeDeviceNumber() and the next RESET.
  uint8_t getConfiguredDeviceNumber() const;

  // call this to enable or disable support for the various fast-load protocols
  // for your device.
  bool enableFastLoader(uint8_t protocol, bool enable);
  bool isFastLoaderEnabled(uint8_t loader);
  
  // this can be overloaded by derived classes
  virtual bool isActive() { return m_isActive; }

  // if isActive() is not overloaded then use this to activate/deactivate a device
  void setActive(bool b) { m_isActive = b; }

 protected:
  // called when IECBusHandler::begin() is called
  virtual void begin() {}

  // called IECBusHandler::task() is called
  virtual void task()  {}

  // called on falling edge of RESET line
  virtual void reset() {}

  // called when bus master sends TALK command
  // talk() must return within 1 millisecond
  virtual void talk(uint8_t secondary)   {}

  // called when bus master sends LISTEN command
  // listen() must return within 1 millisecond
  virtual void listen(uint8_t secondary) {}

  // called when bus master sends UNTALK command
  // untalk() must return within 1 millisecond
  virtual void untalk() {}

  // called when bus master sends UNLISTEN command
  // unlisten() must return within 1 millisecond
  virtual void unlisten() {}

  // called before a write() call to determine whether the device
  // is ready to receive data.
  // canWrite() is allowed to take an indefinite amount of time
  // canWrite() should return:
  //  <0 if more time is needed before data can be accepted (call again later), blocks IEC bus
  //   0 if no data can be accepted (error)
  //  >0 if at least one byte of data can be accepted
  virtual int8_t canWrite() { return 0; }

  // called before a read() call to see how many bytes are available to read
  // canRead() is allowed to take an indefinite amount of time
  // canRead() should return:
  //  <0 if more time is needed before we can read (call again later), blocks IEC bus
  //   0 if no data is available to read (error)
  //   1 if one byte of data is available
  //  >1 if more than one byte of data is available
  virtual int8_t canRead() { return 0; }

  // called when the device received data
  // write() will only be called if the last call to canWrite() returned >0
  // write() must return within 1 millisecond
  // the "eoi" parameter will be "true" if sender signaled that this is the last 
  // data byte of a transmission
  virtual void write(uint8_t data, bool eoi) {}

  // called when the device is sending data
  // read() will only be called if the last call to canRead() returned >0
  // read() is allowed to take an indefinite amount of time
  virtual uint8_t read() { return 0; }

#if defined(IEC_FP_JIFFY) || defined(IEC_FP_DOLPHIN) || defined(IEC_FP_SPEEDDOS) || defined(IEC_FP_AR6) || defined(IEC_FP_HYPRALOAD)
  // called when the device is sending data using JiffyDOS byte-by-byte protocol
  // peek() will only be called if the last call to canRead() returned >0
  // peek() should return the next character that will be read with read()
  // peek() is allowed to take an indefinite amount of time
  virtual uint8_t peek() { return 0; }
#endif

#if defined(IEC_FP_DOLPHIN) || defined(IEC_FP_FC3) || defined(IEC_FP_AR6)
  // called when the device is sending data using the DolphinDos burst transfer (SAVE protocol)
  // should write all the data in the buffer and return the number of bytes written
  // returning less than bufferSize signals an error condition
  // the "eoi" parameter will be "true" if sender signaled that this is the final part of the transmission
  // write() is allowed to take an indefinite amount of time
  // the default implementation within IECDevice uses the canWrite() and write(data,eoi) functions,
  // which is not efficient.
  // it is highly recommended to override this function in devices supporting DolphinDos
  virtual uint8_t write(uint8_t *buffer, uint8_t bufferSize, bool eoi);
#endif

#ifdef IEC_SUPPORT_FASTLOAD
  // called when the device is sending data using the JiffyDOS block transfer
  // or DolphinDos burst transfer (LOAD protocols)
  // - should fill the buffer with as much data as possible (up to bufferSize)
  // - must return the number of bytes put into the buffer
  // read() is allowed to take an indefinite amount of time
  // the default implementation within IECDevice uses the canRead() and read() functions,
  // which is not efficient.
  // it is highly recommended to override this function in devices supporting JiffyDos or DolphinDos.
  virtual uint8_t read(uint8_t *buffer, uint8_t bufferSize);

  // True when the last open() failed, so a read returning 0 means "not
  // found" rather than an empty file.
  virtual bool openFailed() const { return false; }
#endif

#ifdef IEC_SUPPORT_SECTOROPS
  // raw track/sector access. Called by any loader that addresses the disk by
  // block rather than by file -- the Epyx cartridge (disk editor, disk copy,
  // file copy) and Nippon so far. The names are historical; the hooks are not
  // Epyx-specific.
  virtual bool epyxReadSector(uint8_t track, uint8_t sector, uint8_t *buffer)  { return false; }
  virtual bool epyxWriteSector(uint8_t track, uint8_t sector, uint8_t *buffer) { return false; }

  // Geometry of whatever is mounted. Every loader that walks the disk itself
  // rather than asking for a file needs these: where a track ends, and which
  // drive type it is talking to (some refuse anything but a 1541 image).
  // 0 sectors means "no image, or no such track"; IEC_IMG_NONE likewise.
  //
  // Gated on IEC_IMPL_SOFTLOAD rather than on IEC_SUPPORT_SECTOROPS: Epyx uses
  // the sector hooks above but never these, so on a board that only detects
  // they would be two vtable slots and a VDrive call nothing can reach.
#ifdef IEC_IMPL_SOFTLOAD
  virtual uint8_t sectorsPerTrack(uint8_t track) { return 0; }
  virtual uint8_t imageType() { return IEC_IMG_NONE; }

  // Counts how many times the medium behind this device has changed.
  //
  // Several loaders span more than one disk side and ask the user to swap:
  // they read an id off the new disk, and if it is not the one they wanted
  // they wait for the disk to change and look again. sd2iec answers that with
  // a "dir_changed" flag set wherever the mounted directory moves; a counter
  // is used here instead because it needs no clearing and cannot be lost
  // between two readers -- a loader samples it once and waits for a different
  // value.
  virtual uint32_t mediaGeneration() { return 0; }

  // First block of the last file opened for reading in a disk image, that a
  // 1541 keeps in $18/$19: a loader can open a file by its name and then have
  // the drive code follow the links by itself. False if there is none.
  virtual bool lastFileStart(uint8_t &track, uint8_t &sector) { return false; }

  // What the computer wrote with M-W, for a loader that uploads tables too.
  virtual bool readDriveRAM(uint16_t address, uint8_t *buffer, uint16_t len) { return false; }

#if defined(IEC_FP_KRILL)
  // Krill's drvchkme M-E program flips drive RAM $0300 and reads it back
  // with M-R; emulate that RAM change without running 6502 code.
  virtual bool krillDriveCheck() { return false; }
  // The installer's buggy-1541 probe runs an M-E program that leaves $0300
  // positive on real hardware (bit 7 clear).
  virtual bool krillDriveCheckProbe() { return false; }
#endif
#if defined(IEC_FP_TRANSWARP)
  // Transwarp's installer reads drive RAM $0159 (its copy of the directory
  // entry's type bytes) with M-R and continues only when it sees "TW".
  virtual void transwarpSetSignature(bool present) {}
#endif
#endif
#endif

#ifdef IEC_FP_DOLPHIN 
  // call this to enable or disable DolphinDOS burst transmission mode
  // On the 1541, this gets enabled/disabled by the "XF+"/"XF-" command
  // (the IECFileDevice class handles this automatically)
  void enableDolphinBurstMode(bool enable);
#endif

  bool fastLoadRequest(uint8_t loader, uint8_t request);

  // send pulse on SRQ line (if SRQ pin was set in IECBusHandler constructor)
  void sendSRQ();
  bool sendSRQByte(uint8_t data);   // see IECBusHandler::sendSRQByte()

 protected:
  bool       m_isActive;
  // Set by a fast loader (Krill) before queueing an OPEN whose name is a raw
  // directory name, not a CBM DOS OPEN spec. Cleared by IECFileDevice after
  // the OPEN is processed.
  bool       m_rawFilenameOpen;
  uint8_t    m_devnr;
  uint8_t    m_configuredDevnr;
  uint32_t   m_flEnabled;  // bit-mask for which fast-loaders are enabled (IEC_FP_* in IECConfig.h)
  uint32_t   m_flFlags;    // internal fast-loader flags
  uint8_t    m_flProtocol; // currently active fast-load protocol
  IECBusHandler *m_handler;
};

#endif

