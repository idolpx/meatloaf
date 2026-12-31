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
// Included by the source of a protocol file. See docs/loaders/protocol-files.md.

#ifndef PROTOCOL_CODE_H
#define PROTOCOL_CODE_H

#include "../../lib/bus/iec/iec_protocol.h"

// The name, the lines to hold and how the loader is recognized. build.py reads it.
#define IEC_PROTOCOL_INFO __attribute__((section(".iec_protocol_info"), used)) const IECProtocolHeader

#ifdef TEST_NATIVE
uint32_t protocolCycles();
#else
static inline __attribute__((always_inline)) uint32_t protocolCycles()
{
  uint32_t cycles;
  __asm__ __volatile__("rsr.ccount %0" : "=a"(cycles));
  return cycles;
}
#endif

// Microseconds since it was made or restarted
struct ProtocolTimer
{
  uint32_t cyclesPerUs, start = protocolCycles();

  explicit ProtocolTimer(const IECProtocolApi &api) : cyclesPerUs(api.cyclesPerUs) {}
  inline __attribute__((always_inline)) void reset() { start = protocolCycles(); }
  inline __attribute__((always_inline)) bool lessThan(uint32_t us) const
  { return protocolCycles() - start < us * cyclesPerUs; }
  inline __attribute__((always_inline)) void waitUntil(uint32_t us) const { while( lessThan(us) ); }
};

#endif
