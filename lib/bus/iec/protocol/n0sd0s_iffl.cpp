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
// N0SDOS IFFL ("N0SD0S V1.4"): a game with all of its files in one, that asks
// the drive for one of them by its number. Written from a disassembly of both
// halves of the loader, 1541 version. sd2iec forks have another, older version
// of the drive code, that is not compatible with this one.
//
// There are two uploads. The scanner (M-E $0581) follows the links of the last
// file opened, to turn the block number where each file starts into a track and
// sector. It is not recognized here: it does nothing and the computer goes on.
// Its tables are still in the drive RAM when the loader starts, so the work is
// done then:
//   $0400  block number, low      128 entries each
//   $0480  block number, high
//   $0780  offset in the block, without the two bytes of the link
//
// Then the loader (M-E $075A) waits for the computer:
//   - the computer pulls DATA, the drive answers with CLK, both are released
//   - the computer sends the number of a file, with bit 7 set to write it
//   - the drive sends the position in its block of the first byte of data, the
//     size (low, high, as a counter that goes up to 0) and the data
//   - to write, the drive sends only the first two bytes of data, and the
//     computer sends all the others
//
// A byte from the computer is fully handshaked: bit 7 first, CLK low is a 1 and
// DATA low is a 0, acknowledged on the other line. A byte to the computer is
// timed: the drive holds CLK until it is ready, the computer pulls DATA for 8
// us and reads two bits at a time, CLK first, 14, 22, 30 and 38 us after that
// edge. Bit 0 is the first, a released line is a 1.
//
// The times of the pairs were measured on a PAL C64 with test/hardware/
// iffltest, which runs the drive code and the receive routine of Sky Shark:
// with the pairs at 9, 17, 25 and 33 us from the edge, as seen by us, no byte
// was wrong from 3 us earlier to 3 us later, and none in more than 7 MB with
// the times as they are. The test moves them for one session: it writes "TIM"
// and a shift in us (-8 to 8) at $07FC of the drive RAM, after the tables.
//
// With M-E $0165 the drive first sends all the blocks of the file, links
// included, then goes on as above. It is used with a RAM expansion.
//
// "N0SD0S V1.5W" (Arachnophobia) has the same scanner, M-E $0583, tables and
// bytes. Its loader (M-E $0581, or $0146 to send all the blocks first) differs
// in what it sends: there is no size, but all of the blocks, up to the one where
// the next file starts. The computer knows from the data where to stop. It does
// not write. It looks at CLK only before the first byte of a block: the others
// come one after the other, every 70 us or so.
// -----------------------------------------------------------------------------

#include "../IECBusHandlerInternal.h"

#if defined(IEC_FP_N0SD0S) && defined(IEC_IMPL_SOFTLOAD)
#if !defined(MEATLOAF_VICE)
#include "../../../../include/debug.h"
#endif

#define N0S_FILES         128
#define N0S_BLOCKS        800      // more than a disk can hold
#define N0S_TABLE_SECTOR  0x0400   // block number, low
#define N0S_TABLE_TRACK   0x0480   // block number, high
#define N0S_TABLE_OFFSET  0x0780

#define N0S_SETTLE_TIME   2        // us, for a line that was just released

// us, a low that is not a disturbance. The computer keeps DATA low until it is
// answered, so there is no hurry. A 1541 looks at the line every 8 us and does
// not see most of them, we would: one taken for the start of a command makes the
// next number of a file wrong by a bit, and the wrong file is sent
#define N0S_START_FILTER  20
#define N0S_BIT_FILTER    1
#define N0S_PULSE_FILTER  3        // of the 8 us that start a byte
#define N0S_RISE_TIME     15       // us, at most, for a line to go up

// ms, from a command to the first byte. The computer turns its sprites, or its
// screen, off just before a file, but the VIC goes on with the sprites it has
// begun (up to 42 lines) and with the bad lines of the frame, and stops the CPU
// in the middle of a byte: its bits are read too late. A 1541 has to find the
// sector first, so it never answers that soon. We would. This is one frame
#define N0S_ANSWER_TIME   20

// pulses of DATA, while we wait for a command, that are not disturbances: the
// computer is still reading bytes, so what it has of the last file is wrong
#define N0S_LOST_PULSES   50

// us from the edge of DATA. At 13, 21, 29 and 37 the computer read the next
// pair, at 5, 13, 21 and 29 the one before
#define N0S_PAIR1_TIME    9
#define N0S_PAIR2_TIME    17
#define N0S_PAIR3_TIME    25
#define N0S_PAIR4_TIME    33
#define N0S_DONE_TIME     42

// us, for a byte that starts when DATA is released: the line goes up slower than
// it goes down, so the edge is seen later
#define N0S_RELEASE_SHIFT (-1)

#define N0S_SHIFT_ADDR    0x07FC   // "TIM" and a shift, from test/hardware/iffltest
static int8_t s_n0sShift;

// disturbances found, for the log: where a command and where a byte starts
static uint16_t s_n0sBadStart, s_n0sBadPulse;
static bool s_n0sInBlock;          // the computer does not wait between the bytes


// Wait for DATA. False if the computer pulls ATN or was reset
bool IEC_IMAGE_CODE(n0sd0s, IECBusHandler::n0sWaitDATA)(bool state)
{
  timer_init();
  timer_reset();
  timer_start();

  while( readPinDATA()!=state )
    {
      if( !isATNIdleFiltered() || !isResetPinIdle() ) return false;
#ifdef ESP_PLATFORM
      if( !haveInterrupts && !timer_less_than(IWDT_FEED_TIME) )
        { interrupts(); noInterrupts(); timer_reset(); }
#endif
    }

  return true;
}


// Wait for the start of a command. False if the computer pulls ATN or was reset
bool IECBusHandler::n0sWaitStart()
{
  uint16_t pulses = 0;

  while( n0sWaitDATA(LOW) )
    {
      timer_reset();
      while( !readPinDATA() && timer_less_than(N0S_START_FILTER) );
      if( !readPinDATA() ) return true;
      s_n0sBadStart++;
      if( ++pulses==N0S_LOST_PULSES )
        Debug_printv("n0sd0s iffl: the computer still wants bytes after the end of the file");
    }

  return false;
}


// Leaves both lines released
bool IEC_IMAGE_CODE(n0sd0s, IECBusHandler::receiveN0SIfflByte)(uint8_t &data)
{
  uint8_t value = 0;

  timer_init();
  timer_reset();
  timer_start();

  for(uint8_t i=0; i<8; i++)
    {
      // the line that goes low carries the bit
      bool clk, dat;
      while( true )
        {
          clk = readPinCLK();
          dat = readPinDATA();
          if( clk!=dat )
            {
              // look again: the computer keeps the line until the acknowledge
              delayMicrosecondsISafe(N0S_BIT_FILTER);
              if( readPinCLK()==clk && readPinDATA()==dat ) break;
            }
          if( !isATNIdleFiltered() || !isResetPinIdle() ) return false;
#ifdef ESP_PLATFORM
          if( !timer_less_than(IWDT_FEED_TIME) )
            { interrupts(); noInterrupts(); timer_reset(); }
#endif
        }

      value <<= 1;
      if( !clk ) value |= 1;

      // acknowledge on the other line until the computer releases its own. The
      // next bit can come 23 us after that
      if( clk ) writePinCLK(LOW); else writePinDATA(LOW);
      while( clk ? !readPinDATA() : !readPinCLK() )
        if( !isATNIdleFiltered() || !isResetPinIdle() ) return false;

      writePinCLK(HIGH);
      writePinDATA(HIGH);
      delayMicrosecondsISafe(N0S_SETTLE_TIME);
    }

  data = value;
  return true;
}


// Leaves CLK low, that is busy. The computer starts the byte when it brings DATA
// to 'start': LOW for this loader, HIGH for SNAPLOAD (n0sd0s_snapload.cpp). With
// 'more' the interrupts stay off, for a computer that does not wait for CLK
// before the next byte
bool IEC_IMAGE_CODE(n0sd0s, IECBusHandler::transmitN0SIfflByte)(uint8_t value, bool start, bool more)
{
  int8_t shift = start==LOW ? s_n0sShift : N0S_RELEASE_SHIFT;

  timer_init();
  timer_reset();
  timer_start();

  noInterrupts();
  writePinDATA(HIGH);
  writePinCLK(HIGH);

  while( true )
    {
      if( readPinDATA()==start )
        {
          // time 0, if it is not a disturbance
          timer_reset();
          while( readPinDATA()==start && timer_less_than(N0S_PULSE_FILTER) );
          if( readPinDATA()==start ) break;
          s_n0sBadPulse++;
        }

      if( !isATNIdleFiltered() || !isResetPinIdle() ) { interrupts(); return false; }
#ifdef ESP_PLATFORM
      if( !timer_less_than(IWDT_FEED_TIME) )
        {
          // DATA changes for 8 us only: an interrupt could hide it. Say busy
          // first, then look if the computer had already seen CLK released: it
          // can wait for the end of a raster line before it moves DATA
          writePinCLK(LOW);
          if( s_n0sInBlock ) { interrupts(); return false; }   // it is lost

          timer_reset();
          bool idle = true;
          while( idle && timer_less_than(200) ) idle = readPinDATA()!=start;
          if( !idle ) { timer_reset(); break; }

          interrupts();
          noInterrupts();
          timer_reset();
          writePinCLK(HIGH);
        }
#endif
    }

  // each pair in the middle of the time the computer can read it
  timer_wait_until(N0S_PAIR1_TIME + shift);
  writePinCLK (value & 0x01);
  writePinDATA(value & 0x02);

  timer_wait_until(N0S_PAIR2_TIME + shift);
  writePinCLK (value & 0x04);
  writePinDATA(value & 0x08);

  timer_wait_until(N0S_PAIR3_TIME + shift);
  writePinCLK (value & 0x10);
  writePinDATA(value & 0x20);

  timer_wait_until(N0S_PAIR4_TIME + shift);
  writePinCLK (value & 0x40);
  writePinDATA(value & 0x80);

  timer_wait_until(N0S_DONE_TIME + shift);
  writePinCLK(LOW);
  writePinDATA(HIGH);

  // DATA takes some time to go up: the next byte must not start for that. Unless
  // the computer has already pulled it, for SNAPLOAD
  timer_wait_until(N0S_DONE_TIME + N0S_SETTLE_TIME + shift);
  if( start==LOW )
    while( !readPinDATA() && timer_less_than(N0S_DONE_TIME + N0S_RISE_TIME) );
  if( !more ) interrupts();

  return true;
}


// Turn the block numbers into tracks and sectors, in place
bool IECBusHandler::n0sScanFile(uint8_t *sectors, uint8_t *tracks)
{
  uint8_t track, sector;
  if( !m_currentDevice->lastFileStart(track, sector) ) return false;

  uint8_t file = 0;
  for(uint16_t block=0; track!=0 && file<N0S_FILES; block++)
    {
      // more than a file can start in a block. The unused entries are 0
      while( file<N0S_FILES && block>=(sectors[file] | (tracks[file]<<8)) )
        {
          sectors[file] = sector;
          tracks[file]  = track;
          file++;
        }

      // a loop in the links would never end
      if( block==0xFFFF || !isResetPinIdle() ) return false;
      if( file<N0S_FILES && !m_currentDevice->epyxReadSector(track, sector, m_buffer) ) return false;
      track  = m_buffer[0];
      sector = m_buffer[1];
    }

  // these do not exist
  while( file<N0S_FILES ) tracks[file++] = 0;

  return true;
}


// The buffer, from 'pos' to its end. In RAM: with a computer that does not wait
// between the bytes, there is no time to read this from the flash
bool IEC_IMAGE_CODE(n0sd0s, IECBusHandler::n0sSendBuffer)(uint8_t pos)
{
  uint16_t i;
  for(i=pos; i<256; i++)
    {
      s_n0sInBlock = i>pos;
      if( !transmitN0SIfflByte(m_buffer[i], LOW, i<255) ) break;
    }

  s_n0sInBlock = false;
  if( i==256 ) return true;

  Debug_printv("n0sd0s iffl: stopped at byte %d of a block that starts at %d", i, pos);
  return false;
}


// All the blocks of the file, with their links
bool IECBusHandler::n0sSendBlocks()
{
  uint8_t track, sector;
  if( !m_currentDevice->lastFileStart(track, sector) ) return false;

  while( track!=0 )
    {
      if( !m_currentDevice->epyxReadSector(track, sector, m_buffer) ) return false;
      if( !n0sSendBuffer(0) ) return false;
      track  = m_buffer[0];
      sector = m_buffer[1];
    }

  return true;
}


// Send one of the files in the file, V1.5W: up to the end of the block where the
// next one starts. Without it (track 0) up to the end of the links
bool IECBusHandler::n0sSendFileBlocks(uint8_t track, uint8_t sector, uint8_t offset,
                                      uint8_t endTrack, uint8_t endSector, uint8_t endOffset)
{
  if( track==0 || !m_currentDevice->epyxReadSector(track, sector, m_buffer) ) return false;

  uint8_t pos = offset + 2;
  if( !transmitN0SIfflByte(pos) ) return false;

  for(uint16_t blocks=0; blocks<N0S_BLOCKS; blocks++)
    {
      if( !n0sSendBuffer(pos) ) return false;

      if( track==endTrack && sector==endSector ) return true;

      track  = m_buffer[0];
      sector = m_buffer[1];
      if( track==0 ) return true;

      // nothing of this file in the next block
      if( track==endTrack && sector==endSector && endOffset==0 ) return true;

      if( !m_currentDevice->epyxReadSector(track, sector, m_buffer) ) return false;
      pos = 2;
    }

  return false;
}


// Send, or receive, one of the files in the file
bool IECBusHandler::n0sTransferFile(uint8_t track, uint8_t sector, uint8_t offset, bool write)
{
  if( track==0 || !m_currentDevice->epyxReadSector(track, sector, m_buffer) ) return false;

  // the data comes after the size, that can be split between two blocks
  uint16_t pos = offset + 4;
  if( pos>255 ) pos = pos - 256 + 2;
  if( !transmitN0SIfflByte((uint8_t) pos) ) return false;

  pos = offset + 2;
  uint16_t counter = 0;
  bool receiving = false, last = false;

  for(uint8_t n=0; !last; )
    {
      if( pos>255 )
        {
          if( receiving ) m_currentDevice->epyxWriteSector(track, sector, m_buffer);
          track  = m_buffer[0];
          sector = m_buffer[1];
          if( track==0 ) return true;
          if( !m_currentDevice->epyxReadSector(track, sector, m_buffer) ) return false;
          pos = 2;
        }

      if( receiving )
        {
          noInterrupts();
          bool ok = receiveN0SIfflByte(m_buffer[pos]);
          interrupts();
          if( !ok ) return false;
        }
      else if( !transmitN0SIfflByte(m_buffer[pos]) )
        return false;

      if( n==0 )      counter = m_buffer[pos];
      else if( n==1 ) counter |= m_buffer[pos]<<8;
      else            last = ++counter==0;
      if( n<4 ) n++;

      pos++;

      if( write && n==4 && !receiving && !last )
        {
          receiving = true;
          writePinCLK(HIGH);
          writePinDATA(HIGH);
          delayMicrosecondsISafe(N0S_SETTLE_TIME);
        }
    }

  // a read-only image just does not keep it
  if( receiving ) m_currentDevice->epyxWriteSector(track, sector, m_buffer);

  return true;
}


bool IECBusHandler::runN0SD0SIfflLoader(uint8_t param)
{
  uint8_t sectors[N0S_FILES], tracks[N0S_FILES], offsets[N0S_FILES];

  bool atnInterruptWasEnabled = isATNInterruptEnabled();
  setATNInterruptEnabled(false);

  // V1.5W: whole blocks, and it can send all of the file first, too
  bool wholeBlocks = param>=2;
  bool allFirst    = param==1 || param==3;

  // The computer can already be waiting. For the first command it pulls DATA
  // and CLK low is the answer, so it must not be low before we are ready. For
  // the blocks of the file instead CLK released means that a byte is ready
  writePinCLK(allFirst ? LOW : HIGH);
  writePinDATA(HIGH);
  m_region.load(IECImage::N0SD0S);

  bool ok = m_currentDevice->readDriveRAM(N0S_TABLE_SECTOR, sectors, N0S_FILES) &&
            m_currentDevice->readDriveRAM(N0S_TABLE_TRACK,  tracks,  N0S_FILES) &&
            m_currentDevice->readDriveRAM(N0S_TABLE_OFFSET, offsets, N0S_FILES);

  // the block numbers go up: at the first that does not, there are no more files
  uint8_t files = 1;
  while( ok && files<N0S_FILES &&
         (sectors[files] | (tracks[files]<<8)) >= (sectors[files-1] | (tracks[files-1]<<8)) )
    files++;

  ok = ok && n0sScanFile(sectors, tracks);

  // times moved by test/hardware/iffltest, for this session only
  uint8_t tim[4];
  s_n0sShift = 0;
  s_n0sBadStart = s_n0sBadPulse = 0;
  if( ok && m_currentDevice->readDriveRAM(N0S_SHIFT_ADDR, tim, 4) &&
      tim[0]=='T' && tim[1]=='I' && tim[2]=='M' &&
      (int8_t) tim[3]>=-8 && (int8_t) tim[3]<=8 )
    {
      s_n0sShift = (int8_t) tim[3];
      Debug_printv("n0sd0s iffl: test, times moved by %d us", s_n0sShift);
    }

  if( ok && allFirst )
    {
      delay(N0S_ANSWER_TIME);
      ok = n0sSendBlocks();
    }

  // until the computer pulls ATN to talk to the drive
  while( ok )
    {
      writePinCLK(HIGH);
      writePinDATA(HIGH);
      delayMicrosecondsISafe(N0S_SETTLE_TIME);
      if( !n0sWaitStart() ) break;

      uint8_t cmd = 0;
      noInterrupts();
      writePinCLK(LOW);
      ok = n0sWaitDATA(HIGH);
      writePinCLK(HIGH);
      delayMicrosecondsISafe(N0S_SETTLE_TIME);
      ok = ok && receiveN0SIfflByte(cmd);
      writePinCLK(LOW);      // busy
      interrupts();

      uint8_t file = cmd & 0x7F;
      Debug_printv("n0sd0s iffl: command %02X, ok %d", cmd, ok);
      if( ok ) delay(N0S_ANSWER_TIME);
      if( ok && wholeBlocks )
        {
          bool next = file+1<files;
          ok = file<files &&
               n0sSendFileBlocks(tracks[file], sectors[file], offsets[file],
                                 next ? tracks[file+1] : 0, next ? sectors[file+1] : 0,
                                 next ? offsets[file+1] : 0);
        }
      else
        ok = ok && n0sTransferFile(tracks[file], sectors[file], offsets[file], (cmd & 0x80)!=0);
      Debug_printv("n0sd0s iffl: file %02X %s, disturbances: %d commands, %d bytes",
                   file, ok ? "sent" : "NOT sent", s_n0sBadStart, s_n0sBadPulse);
    }

  writePinCLK(HIGH);
  writePinDATA(HIGH);
  setATNInterruptEnabled(atnInterruptWasEnabled);
  Debug_printv("n0sd0s iffl: end of the session, ATN %d", readPinATN());

  // check whether ATN was asserted while we held the bus
  if( !readPinATN() ) atnRequest();

  return true;
}

#endif
