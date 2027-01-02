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
// N0SD0S SNAPLOAD 1.0 (Aigina's Prophecy, Arctic Fox): a game with all of its
// files in one, that asks the drive for one of them by its number. Written from
// a disassembly of both halves of the loader, 1541 version.
//
// There are two uploads. The scanner (M-E $0583) copies the table of the files
// from the first block of the last file opened and follows the links, to turn
// block numbers into tracks and sectors. It is not recognized here: it does
// nothing and the computer goes on. When the loader starts (M-E $066E) the same
// work is done from the disk. The table is at $35 of the block:
//   number of files N
//   N offsets in the block, without the two bytes of the link
//   N block numbers, one byte each: they are the numbers from 0 of the first
//   blocks of the files, always going up. Small files can be in the same block
//
// Then the loader waits for the computer:
//   - the computer sends the number of a file, bit 0 first. CLK low is a 0 and
//     DATA low is a 1, acknowledged on the other line
//   - the drive pulls CLK: busy, and the computer pulls DATA
//   - the drive sends the position in its block of the first byte of data, then
//     the data up to the end of the block where the next file starts. The end of
//     the data is not told: the computer knows it from the data
//   - the drive releases both lines and waits for the computer to release DATA
//
// The bytes to the computer are those of the IFFL V1.4 (n0sd0s_iffl.cpp), pairs
// and times included, but the computer holds DATA low between the bytes and
// starts one when it releases it.
//
// There are two versions, with the same name. In the second (M-E $0656) the
// computer waits for CLK low after the M-E and after the number of the file,
// before it goes on: the first one goes on by itself.
// -----------------------------------------------------------------------------

#include "../IECBusHandlerInternal.h"

#if defined(IEC_FP_N0SD0S) && defined(IEC_IMPL_SOFTLOAD)
#if !defined(MEATLOAF_VICE)
#include "../../../../include/debug.h"
#endif

#define SNAP_TABLE         0x35
#define SNAP_FILES         ((256-SNAP_TABLE-1)/2)
#define SNAP_BLOCKS        800      // more than a disk can hold
#define SNAP_DATA_TIMEOUT  1000     // us
#define SNAP_BUSY_TIME     1000     // us, for the computer to see CLK low


// Read the table and turn the block numbers into tracks and sectors. Gives the
// number of files, 0 for an error
uint8_t IECBusHandler::snapScanFile(uint8_t *tracks, uint8_t *sectors, uint8_t *offsets)
{
  uint8_t track, sector;
  if( !m_currentDevice->lastFileStart(track, sector) ) return 0;
  if( !m_currentDevice->epyxReadSector(track, sector, m_buffer) ) return 0;

  uint8_t files = m_buffer[SNAP_TABLE];
  if( files==0 || files>SNAP_FILES ) return 0;

  uint8_t blocks[SNAP_FILES];
  memcpy(offsets, m_buffer+SNAP_TABLE+1, files);
  memcpy(blocks,  m_buffer+SNAP_TABLE+1+files, files);

  uint8_t file = 0;
  for(uint16_t block=0; block<256; block++)
    {
      while( file<files && blocks[file]==block )
        {
          tracks[file]  = track;
          sectors[file] = sector;
          file++;
        }

      if( file==files ) return files;

      track  = m_buffer[0];
      sector = m_buffer[1];
      if( track==0 || !isResetPinIdle() ||
          !m_currentDevice->epyxReadSector(track, sector, m_buffer) )
        return 0;
    }

  return 0;
}


// Between the bytes the computer holds DATA low. If it does not, it has all the
// data that it wants: 'stopped' is set and there is nothing more to send
bool IECBusHandler::snapSendByte(uint8_t value, bool &stopped)
{
  timer_init();
  timer_reset();
  timer_start();
  while( readPinDATA() )
    {
      if( !readPinATN() || !isResetPinIdle() ) return false;
      // read it again: an interrupt could have taken all of that time
      if( !timer_less_than(SNAP_DATA_TIMEOUT) && readPinDATA() )
        { stopped = true; return true; }
    }

  return transmitN0SIfflByte(value, HIGH);
}


// The next file is where this one ends. Track 0 for the last one, that goes on
// up to the end of the links
bool IECBusHandler::snapSendFile(uint8_t track, uint8_t sector, uint8_t offset, uint8_t endTrack, uint8_t endSector)
{
  if( !m_currentDevice->epyxReadSector(track, sector, m_buffer) ) return false;

  bool stopped = false;
  bool last = track==endTrack && sector==endSector;   // both in one block
  uint8_t pos = offset + 2;
  if( !snapSendByte(pos, stopped) ) return false;

  for(uint16_t blocks=0; blocks<SNAP_BLOCKS; blocks++)
    {
      for(uint16_t i=pos; i<256; i++)
        {
          if( !stopped && !snapSendByte(m_buffer[i], stopped) ) return false;
          if( stopped ) return true;
        }

      track  = m_buffer[0];
      sector = m_buffer[1];
      if( last || track==0 ) return true;

      last = track==endTrack && sector==endSector;
      if( !m_currentDevice->epyxReadSector(track, sector, m_buffer) ) return false;
      pos = 2;
    }

  return false;
}


bool IECBusHandler::runN0SD0SSnapLoader()
{
  uint8_t tracks[SNAP_FILES], sectors[SNAP_FILES], offsets[SNAP_FILES];

  bool atnInterruptWasEnabled = isATNInterruptEnabled();
  setATNInterruptEnabled(false);

  // the computer waits for both lines released before it sends a command
  writePinCLK(LOW);
  writePinDATA(HIGH);
  m_region.load(IECImage::N0SD0S);

  uint8_t files = snapScanFile(tracks, sectors, offsets);
  delayMicrosecondsISafe(SNAP_BUSY_TIME);
  Debug_printv("n0sd0s snapload: %d files", files);

  // until the computer pulls ATN to talk to the drive
  bool ok = files>0;
  while( ok )
    {
      // the end of a file: the computer waits for CLK, then releases DATA
      writePinCLK(HIGH);
      writePinDATA(HIGH);
      delayMicrosecondsISafe(2);
      if( !n0sWaitDATA(HIGH) ) break;

      // it can take minutes: leave the interrupts on. The computer keeps the
      // first bit until it is acknowledged
      while( ok && readPinCLK() && readPinDATA() )
        ok = readPinATN() && isResetPinIdle();
      if( !ok ) break;

      uint8_t file = 0;
      noInterrupts();
      ok = receiveN0SD0SByte(file, true);
      writePinCLK(LOW);      // busy
      interrupts();

      if( ok && file<files )
        {
          bool next = file+1<files;
          ok = snapSendFile(tracks[file], sectors[file], offsets[file],
                            next ? tracks[file+1] : 0, next ? sectors[file+1] : 0);
        }
      else
        ok = false;
    }

  writePinCLK(HIGH);
  writePinDATA(HIGH);
  setATNInterruptEnabled(atnInterruptWasEnabled);

  // check whether ATN was asserted while we held the bus
  if( !readPinATN() ) atnRequest();

  return true;
}

#endif
