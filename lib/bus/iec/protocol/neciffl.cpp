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
// -----------------------------------------------------------------------------
//
// NEC IFFL V1.1: a game with all of its files in one, that asks the drive for
// one of them by its number. Written from a disassembly of both halves of the
// loader, as found on "Kangarudy".
//
// Nothing is uploaded. The loader is on the disk: the BAM (18/0) carries the
// first stage at $C0 and the signature "NEC IFFL V1.1" at $F0. The computer
// sends "I", which reads the BAM into buffer 4 at $0700, then M-E $07C0 with
// the number of the file as the byte after the address. That code has the DOS
// read 18/12, 18/15 and 18/18 into $0300-$05FF and jumps to $03ED.
//
// The drive code looks the file up in three tables, one per sector:
//   18/3  track     18/6  sector     18/9  offset in the sector
// File n starts at entry n and ends where file n+1 starts (the byte at the end
// position is not sent, an end offset of 0 means the whole sector). From the
// first sector on it follows the links, and the data starts after them.
//
// A byte is timed. The drive holds CLK low while it is busy. When it releases
// both lines a byte is ready: the computer pulls DATA for 11 cycles and reads
// two bits at a time, 15, 23, 31 and 41 cycles after that edge. A line low is a
// 1. The bits are in an order of their own, see s_necLines. At the end of the
// file the drive goes busy, then pulls DATA and releases CLK.
//
// The computer reads a byte only after it saw CLK released, and it looks at
// DATA for the end of the file only when CLK goes from low to high.
// -----------------------------------------------------------------------------

#include "../IECBusHandlerInternal.h"

#if defined(IEC_FP_NECIFFL) && defined(IEC_IMPL_SOFTLOAD)

#define NEC_TRACK_TABLE   3       // sectors of track 18 with the file tables
#define NEC_SECTOR_TABLE  6
#define NEC_OFFSET_TABLE  9
#define NEC_DIR_TRACK     18

// When each pair of bits goes on the lines, from the edge of DATA. The computer
// reads them about 15, 23, 31 and 41 us after it (a bit earlier on NTSC), the
// lines stay as they are until the next pair.
#define NEC_PAIR1_TIME    6
#define NEC_PAIR2_TIME    19
#define NEC_PAIR3_TIME    27
#define NEC_PAIR4_TIME    36
#define NEC_DONE_TIME     45

#define NEC_SETTLE_TIME   2       // us, for a line that was just released
#define NEC_ATN_TIMEOUT   5000    // us
#define NEC_EOF_BUSY_TIME 50000   // us, about what the drive takes to read 18/0


// For each nibble the lines that the drive pulls, as it writes them to $1800:
// bit 3 is CLK and bit 1 is DATA for the first pair, bit 2 and bit 0 for the
// second. The low nibble goes first.
static const uint8_t s_necLines[16] =
  { 0x0F, 0x07, 0x0D, 0x05, 0x0B, 0x03, 0x09, 0x01,
    0x0E, 0x06, 0x0C, 0x04, 0x0A, 0x02, 0x08, 0x00 };


// Until the computer pulls ATN. False if it was reset
bool IEC_IMAGE_CODE(neciffl, IECBusHandler::necWaitATN)()
{
  timer_init();
  timer_reset();
  timer_start();

  while( readPinATN() )
    {
      if( !isResetPinIdle() ) return false;
#ifdef ESP_PLATFORM
      if( !haveInterrupts && !timer_less_than(IWDT_FEED_TIME) )
        { interrupts(); noInterrupts(); timer_reset(); }
#endif
    }

  return true;
}


// Leaves CLK low, that is busy
bool IEC_IMAGE_CODE(neciffl, IECBusHandler::transmitNecIfflByte)(uint8_t value)
{
  uint8_t lo = s_necLines[value & 0x0F];
  uint8_t hi = s_necLines[value >> 4];

  timer_init();
  timer_reset();
  timer_start();

  noInterrupts();
  writePinDATA(HIGH);
  writePinCLK(HIGH);

  while( readPinDATA() )
    {
      if( !readPinATN() || !isResetPinIdle() ) { interrupts(); return false; }
#ifdef ESP_PLATFORM
      if( !timer_less_than(IWDT_FEED_TIME) )
        {
          // DATA is low for 11 us only: an interrupt could hide it. Say busy
          // first, then look if the computer had already seen CLK released: it
          // waits for the end of a raster line before it pulls DATA
          writePinCLK(LOW);
          timer_reset();
          bool idle = true;
          while( idle && timer_less_than(200) ) idle = readPinDATA();
          if( !idle ) break;

          interrupts();
          noInterrupts();
          timer_reset();
          writePinCLK(HIGH);
        }
#endif
    }

  timer_reset();

  timer_wait_until(NEC_PAIR1_TIME);
  writePinCLK (!(lo & 0x08));
  writePinDATA(!(lo & 0x02));

  timer_wait_until(NEC_PAIR2_TIME);
  writePinCLK (!(lo & 0x04));
  writePinDATA(!(lo & 0x01));

  timer_wait_until(NEC_PAIR3_TIME);
  writePinCLK (!(hi & 0x08));
  writePinDATA(!(hi & 0x02));

  timer_wait_until(NEC_PAIR4_TIME);
  writePinCLK (!(hi & 0x04));
  writePinDATA(!(hi & 0x01));

  timer_wait_until(NEC_DONE_TIME);
  writePinCLK(LOW);
  writePinDATA(HIGH);
  interrupts();

  return true;
}


// Entry 'file' and the next one of a table sector
bool IECBusHandler::necReadTable(uint8_t sector, uint8_t file, uint8_t &first, uint8_t &next)
{
  if( !m_currentDevice->epyxReadSector(NEC_DIR_TRACK, sector, m_buffer) ) return false;
  first = m_buffer[file];
  next  = m_buffer[(uint8_t) (file+1)];
  return true;
}


bool IECBusHandler::necSendFile(uint8_t file)
{
  uint8_t track, endTrack, sector, endSector, offset, endOffset;

  if( !necReadTable(NEC_TRACK_TABLE,  file, track,  endTrack)  ||
      !necReadTable(NEC_SECTOR_TABLE, file, sector, endSector) ||
      !necReadTable(NEC_OFFSET_TABLE, file, offset, endOffset) )
    return false;

  // As the drive code does: the end is a position, not a size, and the file
  // goes on until it gets there. A chain that does not lead there would never
  // end, so the number of blocks is limited to what a disk can hold.
  for(uint16_t blocks=0; blocks<800; blocks++)
    {
      if( track==0 || !isResetPinIdle() ) return false;
      if( !m_currentDevice->epyxReadSector(track, sector, m_buffer) ) return false;

      bool last = track==endTrack && sector==endSector;
      uint8_t end = last ? endOffset : 0;

      // up to 'end', which wraps around: from the offset to itself is a whole
      // sector, as in the drive
      uint8_t i = offset;
      do
        {
          if( !transmitNecIfflByte(m_buffer[i]) ) return false;
          i++;
        }
      while( i!=end );

      if( last ) return true;

      track  = m_buffer[0];
      sector = m_buffer[1];
      offset = 2;
    }

  return false;
}


// Busy for a while, interrupts enabled. False if the computer was reset
bool IECBusHandler::necHoldBusy(uint32_t us)
{
  writePinCLK(LOW);
  for(uint32_t t=0; t<us; t+=1000)
    {
      if( !isResetPinIdle() ) return false;
      delayMicrosecondsISafe(1000);
    }

  return true;
}


bool IECBusHandler::runNecIfflLoader(uint8_t param)
{
  bool atnInterruptWasEnabled = isATNInterruptEnabled();
  setATNInterruptEnabled(false);

  // busy: the computer waits for CLK low before it asks for the first byte
  writePinDATA(HIGH);
  writePinCLK(LOW);
  m_region.load(IECImage::NecIffl);

  // the UNLISTEN that ended the M-E can still be on the bus
  timer_init();
  timer_reset();
  timer_start();
  while( !readPinATN() && timer_less_than(NEC_ATN_TIMEOUT) );

  if( necSendFile(param) )
    {
      // The end of the file: DATA low, then CLK released. The drive first
      // reads the BAM again, which takes a seek and part of a revolution, and
      // the computer can still be busy with the last bytes: if it found CLK
      // released before it looked, it would take DATA low for a byte. Then
      // the drive keeps the lines so until the computer talks to it again.
      if( necHoldBusy(NEC_EOF_BUSY_TIME) )
        {
          writePinDATA(LOW);
          delayMicrosecondsISafe(NEC_SETTLE_TIME);
          writePinCLK(HIGH);
          necWaitATN();
        }
    }

  writePinCLK(HIGH);
  writePinDATA(HIGH);
  setATNInterruptEnabled(atnInterruptWasEnabled);

  // check whether ATN was asserted while we held the bus
  if( !readPinATN() ) atnRequest();

  return true;
}

#endif
