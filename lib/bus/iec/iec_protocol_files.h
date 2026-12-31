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
// The protocol files (iec_protocol.h) that may run on this board.
//
// A protocol file is machine code, and it can lie where the network or the computer
// writes. So one runs only after it was added on the serial console, and only as
// long as its contents are the same: their SHA-256 is kept in NVS. A file that was
// running when the firmware crashed is blocked until it is added again.

#ifndef IEC_PROTOCOL_FILES_H
#define IEC_PROTOCOL_FILES_H

#include "iec_protocol.h"

// What is wrong with a header for a region at "address", nullptr if nothing
inline const char *iecProtocolProblem(const IECProtocolHeader &h, uint32_t address, uint32_t maxWords)
{
  if( h.magic != IEC_PROTOCOL_MAGIC )          return "not a protocol file";
  if( h.interface != IEC_PROTOCOL_INTERFACE )  return "for another version of the firmware";
  if( h.address != address )                   return "for another chip or firmware";
  if( h.words == 0 || h.words > maxWords )     return "wrong size";
  if( h.entry >= h.words * 4 )                 return "wrong start";
  if( h.hold & ~(uint32_t) (IEC_PROTOCOL_HOLD_CLK | IEC_PROTOCOL_HOLD_DATA) )
    return "for another version of the firmware";
  if( h.name[0] == 0 || h.name[sizeof(h.name)-1] != 0 ) return "no name";
  for(const char *c = h.name; *c; c++)
    if( *c <= ' ' || *c > '~' ) return "no name";
  bool any = false;
  for(const IECProtocolRow &row : h.rows) any = any || row.used == 1;
  return any ? nullptr : "nothing to recognize it by";
}

class IECRegion;

class IECProtocolFiles
{
public:
  static constexpr uint8_t MAX = 4;

  struct Entry
  {
    char path[96];                 // empty: not in use
    uint8_t sha[32];
    IECProtocolHeader header;
    uint32_t crashed;
  };

  // Once, from the bus start-up. NVS must be up.
  static void begin();

  // nullptr, or what went wrong. Adding a name again replaces it. For the console.
  static const char *add(const char *path);
  static const char *remove(const char *name);
  static const Entry *entry(uint8_t index);           // nullptr if not in use

  // For the bus task. "row" is from IECFastLoadDetect::fileRow().
  static const Entry *entryOfRow(int row) { return entry(row / IEC_PROTOCOL_ROWS); }
  // Read the file into the region. nullptr, or why it must not run.
  static const char *load(const Entry *entry, IECRegion &region);
  // Around the run, to find out after a crash which file it was
  static void running(const Entry *entry);            // nullptr: none
};

#endif
