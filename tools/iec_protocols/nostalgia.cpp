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
// The loader of Nostalgia as a protocol file. What the computer expects, and where
// the times come from, is in lib/bus/iec/protocol/nostalgia.cpp: this is the same
// loader, and it must do the same.

#include "protocol_code.h"

// us from the release of ATN
#define NOS_PAIR1_TIME    9
#define NOS_PAIR2_TIME    17
#define NOS_PAIR3_TIME    25
#define NOS_PAIR4_TIME    33
#define NOS_DONE_TIME     42

#define NOS_ATN_FILTER    3
#define NOS_ATN_TIMEOUT   300
#define NOS_BLOCKS        800

extern "C" IEC_PROTOCOL_INFO info =
{
  IEC_PROTOCOL_MAGIC, IEC_PROTOCOL_INTERFACE, 0, 0, 0, 0,      // the rest is from build.py
  IEC_PROTOCOL_HOLD_DATA, "nostalgia", { { 0xf32b, 0x0500, 0, 1 } }
};


// Wait for the computer to pull ATN, with the lines released. False if it was reset
static bool waitATNLow(const IECProtocolApi &api)
{
  ProtocolTimer sinceInterrupts(api);

  while( true )
    {
      if( !api.atnIn.read() )
        {
          ProtocolTimer low(api);
          while( !api.atnIn.read() && low.lessThan(NOS_ATN_FILTER) );
          if( !api.atnIn.read() ) return true;
        }

      if( !api.resetIdle(api.bus) ) return false;

      if( !sinceInterrupts.lessThan(api.maxOffUs) )
        {
          // an interrupt could hide ATN, that is low for 12 us only. Say busy
          // first, then look if the computer had already seen DATA released: if
          // so it waits, with ATN low, until DATA is released again
          api.dataOut.write(false);
          ProtocolTimer busy(api);
          while( api.atnIn.read() && busy.lessThan(50) );
          if( api.atnIn.read() ) { api.interrupts(true); api.interrupts(false); }
          api.dataOut.write(true);
          sinceInterrupts.reset();
        }
    }
}


// Leaves both lines low, that is busy
static bool transmitByte(const IECProtocolApi &api, uint8_t value)
{
  api.interrupts(false);
  api.clkOut.write(true);
  api.dataOut.write(true);

  if( !waitATNLow(api) ) { api.interrupts(true); return false; }

  ProtocolTimer timer(api);
  while( !api.atnIn.read() )
    if( !timer.lessThan(NOS_ATN_TIMEOUT) )
      {
        // it is the KERNAL that talks to the drive: the computer has finished
        api.interrupts(true);
        return false;
      }

  timer.reset();
  timer.waitUntil(NOS_PAIR1_TIME);
  api.clkOut.write(value & 0x01);
  api.dataOut.write(value & 0x02);

  timer.waitUntil(NOS_PAIR2_TIME);
  api.clkOut.write(value & 0x04);
  api.dataOut.write(value & 0x08);

  timer.waitUntil(NOS_PAIR3_TIME);
  api.clkOut.write(value & 0x10);
  api.dataOut.write(value & 0x20);

  timer.waitUntil(NOS_PAIR4_TIME);
  api.clkOut.write(value & 0x40);
  api.dataOut.write(value & 0x80);

  timer.waitUntil(NOS_DONE_TIME);
  api.clkOut.write(false);
  api.dataOut.write(false);
  api.interrupts(true);
  return true;
}


extern "C" void run(const IECProtocolApi *api, uint16_t, const uint8_t *, uint8_t)
{
  // busy. The computer may have pulled ATN already: it waits for DATA
  api->clkOut.write(false);
  api->dataOut.write(false);

  uint8_t track, sector;
  bool ok = api->lastFileStart(api->bus, &track, &sector);

  for(uint32_t blocks=0; ok && track!=0 && blocks<NOS_BLOCKS; blocks++)
    {
      ok = api->readSector(api->bus, track, sector, api->buffer);

      // in the last block the sector is the position of the last byte
      track  = api->buffer[0];
      sector = api->buffer[1];
      const uint32_t last = track==0 ? sector : 255;

      for(uint32_t i=2; ok && i<=last; i++)
        ok = transmitByte(*api, api->buffer[i]);
    }
}
