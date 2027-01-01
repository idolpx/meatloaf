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
//
// Protocol files: a fast loader that comes from a file on flash or SD instead of
// from the firmware. This header is all that such a file and the firmware share.
// How to write and build one: docs/loaders/protocol-files.md

#ifndef IEC_PROTOCOL_H
#define IEC_PROTOCOL_H

#include <stdint.h>

// Raise it when anything below changes its place or its meaning. The firmware
// refuses files that were built for another one.
#define IEC_PROTOCOL_INTERFACE 1

#define IEC_PROTOCOL_MAGIC 0x504C4D01      // 01 "MLP"
#define IEC_PROTOCOL_ROWS  4

// The loader is recognized by the CRC of what the computer has uploaded
// (iecCrc16Update() in fastload.h) and the address it then starts
struct IECProtocolRow
{
  uint16_t crc, address;
  uint16_t param;            // handed to the code
  uint16_t used;             // 1, or 0 for an empty row
};

// The computer looks at the bus right after it has started its loader: pull the
// line at once, before the file is read. One of them is needed, see the docs
#define IEC_PROTOCOL_HOLD_CLK  1
#define IEC_PROTOCOL_HOLD_DATA 2

struct IECProtocolHeader
{
  uint32_t magic, interface;
  uint32_t address, words;   // where the code runs, and its size
  uint32_t entry;            // where it starts, in bytes from "address"
  uint32_t crc;              // CRC-32 of the code
  uint32_t hold;             // IEC_PROTOCOL_HOLD_*
  char     name[16];         // ends with a 0
  IECProtocolRow rows[IEC_PROTOCOL_ROWS];
};
static_assert(sizeof(IECProtocolHeader) == 76, "part of the file format");

// A bus line in a GPIO register. "released" is the value of "bit" when the line is
// high, for reading as well as for writing.
struct IECProtocolLine
{
  volatile uint32_t *reg;
  uint32_t bit, released;

  inline __attribute__((always_inline)) bool read() const
  { return (*reg & bit) == released; }

  inline __attribute__((always_inline)) void write(bool high) const
  { *reg = (*reg & ~bit) | (high ? released : released ^ bit); }
};

// What the firmware gives to the code. The functions that a timed part may need are
// in IRAM: resetIdle and interrupts.
struct IECProtocolApi
{
  uint32_t cyclesPerUs;
  IECProtocolLine atnIn, clkIn, dataIn, clkOut, dataOut;
  uint8_t *buffer;                               // 256 bytes for a sector

  void *bus;                                     // first argument of the functions
  bool (*resetIdle)(void *bus);                  // false: the computer was reset
  void (*interrupts)(bool on);
  uint32_t maxOffUs;                             // switch them on this often
  bool (*lastFileStart)(void *bus, uint8_t *track, uint8_t *sector);
  bool (*readSector)(void *bus, uint8_t track, uint8_t sector, uint8_t *data);
};

// The whole session: the ATN interrupt is off, the lines in "hold" are low. When it
// returns, the firmware releases both lines and looks at ATN.
typedef void (*IECProtocolRun)(const IECProtocolApi *api, uint16_t param,
                               const uint8_t *cmd, uint8_t cmdLen);

#endif
