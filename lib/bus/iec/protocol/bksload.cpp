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
// BKS loader: "Speedload" / "25x Turbo", signed "imported by BKS Odenwald". It
// replaces the LOAD of the KERNAL and is in the menu of the Blast disks. Not
// in sd2iec: written from a disassembly of both halves of the loader.
//
// A track server. After the M-E the computer uploads the rest of the drive code
// (1030 bytes, not needed here), then the drive sends all of track 18 without
// being asked. From there on the computer sends a track number and gets all of
// that track; a number with bit 7 set ends the session. The computer finds the
// file and follows its links by itself.
//
// Only ATN is driven by the computer while it waits, and the drive holds CLK
// and DATA low as long as it is busy. ATN low asks for the next byte or sector:
//   both lines released         ready to receive a byte. In place of a sector:
//                               it cannot be read, and the session is over
//   DATA released, CLK low      a sector follows
//
// The sectors of a track go out in a fixed order (0, 3, 6... 1, 4, 7... 2, 5,
// 8..., but the ones from 2 before the ones from 1 on the tracks with 19), each
// as the GCR code of a normal data block, from the first byte after the block
// id: two bits at a time, the first on DATA and the second on CLK, a released
// line is a 1. There is no handshake: the computer counts cycles. In
// each group of 40 bits it only looks if DATA was already released at the
// beginning, and waits one cycle more if it was not. That works with a PAL
// computer only, with a real drive too.
// -----------------------------------------------------------------------------

#include "../IECBusHandlerInternal.h"

#if defined(IEC_FP_BKSLOAD) && defined(IEC_IMPL_SOFTLOAD)

#ifndef DRAM_ATTR
#define DRAM_ATTR   // only ESP-IDF needs the tables kept out of flash
#endif

#define BKS_UPLOAD_SIZE  1030         // $0300-$0705
#define BKS_UPLOAD_END   0x30FC7860UL // the last four bytes of it
#define BKS_BLOCK_SIZE   260          // id, data, checksum and two bytes
#define BKS_GCR_SIZE     (BKS_BLOCK_SIZE/4*5)
#define BKS_GROUPS       (BKS_GCR_SIZE/5)

// In microseconds
#define BKS_GROUP_TIME   233
#define BKS_IDLE_TIME    220          // both lines low, from the start of the group
static const DRAM_ATTR uint8_t s_bksPairTime[20] =
  { 14, 22, 30, 44, 52, 67, 75, 83, 97, 105, 120, 128, 136, 150, 158, 173, 181, 189, 203, 211 };

static const DRAM_ATTR uint8_t s_bksSampleTime[4] = { 43, 73, 103, 128 };

static const uint8_t s_bksGCR[16] =
  { 10, 11, 18, 19, 14, 15, 22, 23, 9, 25, 26, 27, 13, 29, 30, 21 };


// Wait for ATN. False if the computer was reset
bool IEC_IMAGE_CODE(bksload, IECBusHandler::bksWaitATN)(bool state)
{
  timer_init();
  timer_reset();
  timer_start();

  while( readPinATN()!=state )
    {
      if( !isResetPinIdle() ) return false;
#ifdef ESP_PLATFORM
      if( !haveInterrupts && !timer_less_than(IWDT_FEED_TIME) )
        { interrupts(); noInterrupts(); timer_reset(); }
#endif
    }

  return true;
}


// Two bits at a time, the first on CLK, least significant first, a low line is
// a 1. The computer waits for both lines before it releases ATN, and counts
// from there. Leaves both lines low.
bool IEC_IMAGE_CODE(bksload, IECBusHandler::receiveBksByte)(uint8_t &data)
{
  if( !bksWaitATN(LOW) ) return false;

  noInterrupts();
  writePinCLK(HIGH);
  writePinDATA(HIGH);

  bool ok = bksWaitATN(HIGH);
  timer_reset();

  uint8_t v = 0;
  for(uint8_t i=0; i<4 && ok; i++)
    {
      timer_wait_until(s_bksSampleTime[i]);
      v >>= 2;
      if( !readPinCLK()  ) v |= 0x40;
      if( !readPinDATA() ) v |= 0x80;
    }

  writePinCLK(LOW);
  writePinDATA(LOW);
  interrupts();

  data = v;
  return ok;
}


// "gcr" is a block with its id, that is skipped: it is 10 bits, so the pairs of
// bits start from the second pair of byte 1. Leaves both lines low.
bool IEC_IMAGE_CODE(bksload, IECBusHandler::transmitBksBlock)(const uint8_t *gcr)
{
  // the computer waits for DATA with no limit
  if( !bksWaitATN(LOW) ) return false;

  noInterrupts();
  writePinDATA(HIGH);
  timer_reset();        // after the edge: the computer must never be behind

  // the computer adjusts its timing to this edge
  timer_wait_until(12);
  writePinDATA(LOW);
  writePinCLK(HIGH);

  uint32_t start = 39;
  uint16_t pair  = 5;
  for(uint8_t group=0; group<BKS_GROUPS; group++)
    {
      timer_wait_until(start);
      writePinDATA(HIGH);
      writePinCLK(HIGH);

      for(uint8_t i=0; i<20; i++)
        {
          uint8_t bits = gcr[pair>>2] << ((pair & 3)*2);
          pair++;
          timer_wait_until(start+s_bksPairTime[i]);
          writePinDATA((bits & 0x80)!=0);
          writePinCLK((bits & 0x40)!=0);
        }

      timer_wait_until(start+BKS_IDLE_TIME);
      writePinDATA(LOW);
      writePinCLK(LOW);
      start += BKS_GROUP_TIME;
    }

  interrupts();
  return true;
}


// Send the sector in m_buffer
bool IECBusHandler::bksSendSector()
{
  uint8_t gcr[BKS_GCR_SIZE+2] = { 0 };   // transmitBksBlock() ends past the block
  uint8_t checksum = 0;
  uint32_t acc = 0;
  uint8_t bits = 0;
  uint16_t n = 0;

  for(uint16_t i=0; i<BKS_BLOCK_SIZE; i++)
    {
      uint8_t b = 0;
      if( i==0 )        b = 0x07;
      else if( i<=256 ) { b = m_buffer[i-1]; checksum ^= b; }
      else if( i==257 ) b = checksum;

      acc = (acc<<10) | (s_bksGCR[b>>4]<<5) | s_bksGCR[b & 15];
      bits += 10;
      while( bits>=8 ) { bits -= 8; gcr[n++] = (uint8_t) (acc>>bits); }
    }

  return transmitBksBlock(gcr);
}


// All the sectors of a track. False if the session is over
bool IECBusHandler::bksSendTrack(uint8_t track)
{
  uint8_t numSectors = m_currentDevice->sectorsPerTrack(track);
  bool ok = numSectors>0;

  for(uint8_t pass=0; pass<3 && ok; pass++)
    {
      // with 19 sectors the last two passes are swapped
      uint8_t first = (numSectors==19 && pass>0) ? pass^3 : pass;
      for(uint8_t sector=first; sector<numSectors && ok; sector+=3)
        {
          ok = m_currentDevice->epyxReadSector(track, sector, m_buffer);
          if( ok && !bksSendSector() ) return false;
        }
    }

  if( !ok )
    {
      // tell it to the computer, that will not ask anything more
      if( bksWaitATN(LOW) )
        {
          writePinCLK(HIGH);
          writePinDATA(HIGH);
          bksWaitATN(HIGH);
        }
    }

  return ok;
}


bool IECBusHandler::runBksLoader()
{
  bool atnInterruptWasEnabled = isATNInterruptEnabled();
  setATNInterruptEnabled(false);

  // busy. If the computer is already waiting, atnRequest() did the same with
  // DATA. From here on ATN must not pull DATA low by itself
  writePinDATA(LOW);
  writePinCLK(LOW);
  writePinCTRL(HIGH);
  m_region.load(IECImage::BKSLoad);

  // The rest of the drive code. Look for its end too: if the computer was
  // faster than us the first byte is lost
  bool ok = true;
  uint32_t last = 0;
  for(uint16_t i=0; i<BKS_UPLOAD_SIZE && ok && last!=BKS_UPLOAD_END; i++)
    {
      uint8_t data = 0;
      ok = receiveBksByte(data);
      last = (last<<8) | data;
    }

  // the directory first, then what the computer asks for
  uint8_t track = 18;
  while( ok && (track & 0x80)==0 )
    ok = bksSendTrack(track) && receiveBksByte(track);

  writePinCLK(HIGH);
  writePinDATA(HIGH);
  writePinCTRL(LOW);
  setATNInterruptEnabled(atnInterruptWasEnabled);

  // check whether ATN was asserted while we held the bus
  if( !readPinATN() ) atnRequest();

  return true;
}

#endif
