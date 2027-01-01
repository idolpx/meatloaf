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
// The Covert Bitops Loadersystem V3 (https://github.com/cadaver/c64loader, MIT license)
// as a protocol file. The firmware does not know this loader. What the computer
// expects was read from its loader.s and loaderinit.s; no code was taken over.
//
// The computer sends the number of a file and a command, and gets whole sectors with
// the link in front, then an end mark: a sector that starts with two zeros. DATA low
// means "busy". It works until the computer talks to the drive in the normal way.
//
// Saving does not work: a protocol file cannot write sectors. The bytes are taken and
// dropped, as the original does when the file does not exist.

#include "protocol_code.h"

// us from CLK low. The computer reads after 14.2, 22.3, 30.5 and 38.6 (PAL) or 14.7,
// 22.5, 30.3 and 38.1 (NTSC), and starts the next byte after 80 or later
#define CB_PAIR2_TIME    18
#define CB_PAIR3_TIME    26
#define CB_PAIR4_TIME    34
#define CB_DONE_TIME     43

#define CB_SETTLE_TIME   4         // for a line that was just released
#define CB_START_TIME    2000
#define CB_READY_TIME    100000    // wait that long for the first byte of a sector
#define CB_BUSY_TIME     50000     // the computer starts within that after it saw DATA high
#define CB_RETRY_TIME    100000
#define CB_DIR_SECTORS   40

extern "C" IEC_PROTOCOL_INFO info =
{
  IEC_PROTOCOL_MAGIC, IEC_PROTOCOL_INTERFACE, 0, 0, 0, 0,      // the rest is from build.py
  IEC_PROTOCOL_HOLD_DATA, "covertbitops",
  { { 0x9d48, 0x047b, 0, 1 },      // the loader as published
    { 0x7e31, 0x047b, 0, 1 } }     // built without INCLUDESAVE
};


// The computer was reset, or the KERNAL talks to the drive
static bool computerGone(const IECProtocolApi &api)
{
  if( !api.resetIdle(api.bus) ) return true;
  if( api.atnIn.read() ) return false;
  ProtocolTimer low(api);
  while( low.lessThan(3) ) if( api.atnIn.read() ) return false;
  return true;
}


// The computer pulls CLK for a 0 or DATA for a 1, and the drive answers with the other
// line. Each side waits for the other, so nothing here is timed. Leaves DATA low.
static bool receiveByte(const IECProtocolApi &api, uint8_t &value)
{
  for(int i=0; i<8; i++)
    {
      api.clkOut.write(true);
      api.dataOut.write(true);
      ProtocolTimer released(api);
      released.waitUntil(CB_SETTLE_TIME);

      while( api.clkIn.read() && api.dataIn.read() )
        if( computerGone(api) ) return false;

      const bool one = !api.dataIn.read();
      value = (value >> 1) | (one ? 0x80 : 0);
      (one ? api.clkOut : api.dataOut).write(false);
      while( !(one ? api.dataIn : api.clkIn).read() )
        if( computerGone(api) ) return false;
    }

  api.dataOut.write(false);
  api.clkOut.write(true);
  return true;
}


// Wait for the computer to pull CLK, for 8 us only, so with interrupts off
static bool waitCLKLow(const IECProtocolApi &api, ProtocolTimer &sinceInterrupts, bool first)
{
  while( api.clkIn.read() )
    {
      if( computerGone(api) ) return false;

      if( first && !sinceInterrupts.lessThan(CB_READY_TIME) )
        {
          // The computer may be busy with other things for long. Say busy first, in
          // case it had just seen DATA high and is about to start
          api.dataOut.write(false);
          ProtocolTimer busy(api);
          while( api.clkIn.read() && busy.lessThan(CB_BUSY_TIME) );
          if( !api.clkIn.read() ) break;
          api.interrupts(true);
          api.interrupts(false);
          api.dataOut.write(true);
          sinceInterrupts.reset();
        }
      else if( !sinceInterrupts.lessThan(api.maxOffUs) )
        {
          // it has stopped within a sector, and cannot be told to wait
          api.interrupts(true);
          api.interrupts(false);
          sinceInterrupts.reset();
        }
    }
  return true;
}


// Starts and ends with DATA low
static bool sendSector(const IECProtocolApi &api)
{
  api.interrupts(false);
  ProtocolTimer sinceInterrupts(api);

  for(uint32_t i=0; i<256; i++)
    {
      const uint8_t value = api.buffer[i];
      api.clkOut.write(true);
      api.dataOut.write(true);
      ProtocolTimer timer(api);
      timer.waitUntil(CB_SETTLE_TIME);
      if( !waitCLKLow(api, sinceInterrupts, i==0) ) { api.interrupts(true); return false; }

      timer.reset();
      api.clkOut.write(value & 0x01);
      api.dataOut.write(value & 0x02);

      timer.waitUntil(CB_PAIR2_TIME);
      api.clkOut.write(value & 0x04);
      api.dataOut.write(value & 0x08);

      timer.waitUntil(CB_PAIR3_TIME);
      api.clkOut.write(value & 0x10);
      api.dataOut.write(value & 0x20);

      timer.waitUntil(CB_PAIR4_TIME);
      api.clkOut.write(value & 0x40);
      api.dataOut.write(value & 0x80);

      timer.waitUntil(CB_DONE_TIME);
    }

  api.dataOut.write(false);
  api.clkOut.write(true);
  api.interrupts(true);
  return true;
}


// The original tries for ever, and the computer counts on it
static bool readSector(const IECProtocolApi &api, uint8_t track, uint8_t sector)
{
  while( !api.readSector(api.bus, track, sector, api.buffer) )
    {
      ProtocolTimer pause(api);
      while( pause.lessThan(CB_RETRY_TIME) )
        if( computerGone(api) ) return false;
    }
  return true;
}


static uint8_t hexDigit(uint8_t c)
{
  c -= '0';
  return c < 16 ? c : c - 7;
}


// A file is a PRG whose name starts with its number in hex. Track 0: there is none.
// False: the computer has gone.
static bool findFile(const IECProtocolApi &api, uint8_t number, uint8_t &track, uint8_t &sector)
{
  track = 18; sector = 1;
  for(uint32_t n=0; track!=0 && n<CB_DIR_SECTORS; n++)
    {
      if( !readSector(api, track, sector) ) return false;
      for(uint32_t i=0; i<256; i+=32)
        {
          const uint8_t *entry = api.buffer + i;
          if( (entry[2] & 0x83)==0x82 && entry[5]<'G' &&
              (uint8_t) (hexDigit(entry[5])<<4 | hexDigit(entry[6]))==number )
            {
              track  = entry[3];
              sector = entry[4];
              return true;
            }
        }
      track  = api.buffer[0];
      sector = api.buffer[1];
    }
  track = 0;
  return true;
}


static bool sendFile(const IECProtocolApi &api, uint8_t number)
{
  uint8_t track, sector;
  if( !findFile(api, number, track, sector) ) return false;

  while( track!=0 )
    {
      if( !readSector(api, track, sector) ) return false;
      track  = api.buffer[0];
      sector = api.buffer[1];
      if( !sendSector(api) ) return false;
      if( track==0 && sector==0 ) return true;     // that was an end mark already
    }

  api.buffer[0] = 0;
  api.buffer[1] = 0;
  return sendSector(api);
}


static bool dropSavedBytes(const IECProtocolApi &api)
{
  uint8_t low, high, value;
  if( !receiveByte(api, low) || !receiveByte(api, high) ) return false;
  for(uint32_t n = low | high<<8; n>0; n--)
    if( !receiveByte(api, value) ) return false;
  return true;
}


extern "C" void run(const IECProtocolApi *api, uint16_t, const uint8_t *, uint8_t)
{
  // the computer must have seen DATA low, and ATN must be high again
  ProtocolTimer start(*api);
  start.waitUntil(CB_START_TIME);

  uint8_t number, command;
  while( receiveByte(*api, number) && receiveByte(*api, command) )
    if( !(command & 0x80 ? dropSavedBytes(*api) : sendFile(*api, number)) ) return;
}
