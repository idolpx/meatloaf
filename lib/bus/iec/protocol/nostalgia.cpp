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
// The file loader of Nostalgia before N0SD0S (Heroes of the Lance, 1999): it
// sends the last file opened. Written from a disassembly of both halves of the
// loader.
//
// The computer opens a file and closes it, uploads 256 bytes to $0500 (the code
// is up to $058C, what comes after is only what is in its memory) and starts
// them with "U3". The drive sends the data of the file, load address included,
// without any size: the computer knows from the data where the end is.
//
// Every byte is asked for with ATN:
//   - the drive has both lines low while it is busy, then releases them
//   - the computer sees DATA released and pulls ATN. A 1541 pulls DATA with its
//     hardware until it answers: there is no need to do it, the computer goes on
//     as soon as it finds DATA released
//   - the computer releases ATN and reads two bits at a time, CLK first, 16, 24,
//     32 and 40 cycles after that. Bit 0 is the first, a released line is a 1
//   - the drive is busy again
//
// As DATA is looked at before every byte, there is no hurry between them. Only
// the start is critical: the computer looks at DATA about 160 us after the end
// of the "U3", and if the drive is not busy it reads a byte that is not there.
// So holdDATA() is called as soon as the loader is recognized.
// -----------------------------------------------------------------------------

#include "../IECBusHandlerInternal.h"

#if defined(IEC_FP_N0SD0S) && defined(IEC_IMPL_SOFTLOAD)

// us from the release of ATN, as seen by us: each pair in the middle of the time
// the computer can read it, on PAL and NTSC. They are those of the N0SD0S IFFL,
// that were measured: this computer reads 2 us later, but the edge goes up, so it
// is seen later, too
#define NOS_PAIR1_TIME    9
#define NOS_PAIR2_TIME    17
#define NOS_PAIR3_TIME    25
#define NOS_PAIR4_TIME    33
#define NOS_DONE_TIME     42

#define NOS_ATN_FILTER    3        // us, a low that is not a short glitch
#define NOS_ATN_TIMEOUT   300      // us. The computer needs 12, the KERNAL a lot more
#define NOS_BLOCKS        800      // more than a disk can hold


// Busy, before anything else is done
void IECBusHandler::holdDATA()
{
  writePinDATA(LOW);
}


// Wait for the computer to pull ATN, with the lines released. False if it was
// reset
bool IEC_IMAGE_CODE(nostalgia, IECBusHandler::nosWaitATNLow)()
{
  timer_reset();
  timer_start();

  while( true )
    {
      if( !readPinATN() )
        {
          timer_reset();
          while( !readPinATN() && timer_less_than(NOS_ATN_FILTER) );
          if( !readPinATN() ) return true;
        }

      if( !isResetPinIdle() ) return false;

#ifdef ESP_PLATFORM
      if( !timer_less_than(IWDT_FEED_TIME) )
        {
          // an interrupt could hide ATN, that is low for 12 us only. Say busy
          // first, then look if the computer had already seen DATA released: if
          // so it waits, with ATN low, until DATA is released again
          writePinDATA(LOW);
          timer_reset();
          while( readPinATN() && timer_less_than(50) );
          if( readPinATN() ) { interrupts(); noInterrupts(); }
          writePinDATA(HIGH);
          timer_reset();
        }
#endif
    }
}


// Leaves both lines low, that is busy
bool IEC_IMAGE_CODE(nostalgia, IECBusHandler::transmitNostalgiaByte)(uint8_t value)
{
  timer_init();

  noInterrupts();
  writePinCLK(HIGH);
  writePinDATA(HIGH);

  if( !nosWaitATNLow() ) { interrupts(); return false; }

  timer_reset();
  while( !readPinATN() )
    if( !timer_less_than(NOS_ATN_TIMEOUT) )
      {
        // it is the KERNAL that talks to the drive: the computer has finished
        interrupts();
        return false;
      }

  timer_reset();
  timer_wait_until(NOS_PAIR1_TIME);
  writePinCLK (value & 0x01);
  writePinDATA(value & 0x02);

  timer_wait_until(NOS_PAIR2_TIME);
  writePinCLK (value & 0x04);
  writePinDATA(value & 0x08);

  timer_wait_until(NOS_PAIR3_TIME);
  writePinCLK (value & 0x10);
  writePinDATA(value & 0x20);

  timer_wait_until(NOS_PAIR4_TIME);
  writePinCLK (value & 0x40);
  writePinDATA(value & 0x80);

  timer_wait_until(NOS_DONE_TIME);
  writePinCLK(LOW);
  writePinDATA(LOW);
  interrupts();

  return true;
}


bool IECBusHandler::runNostalgiaLoader()
{
  bool atnInterruptWasEnabled = isATNInterruptEnabled();
  setATNInterruptEnabled(false);
  writePinCTRL(HIGH);      // ATN must not pull DATA in hardware, if it can

  // busy. The computer may have pulled ATN already: it waits for DATA
  writePinCLK(LOW);
  writePinDATA(LOW);
  m_region.load(IECImage::Nostalgia);

  uint8_t track, sector;
  bool ok = m_currentDevice->lastFileStart(track, sector);

  for(uint16_t blocks=0; ok && track!=0 && blocks<NOS_BLOCKS; blocks++)
    {
      ok = m_currentDevice->epyxReadSector(track, sector, m_buffer);

      // in the last block the sector is the position of the last byte
      track  = m_buffer[0];
      sector = m_buffer[1];
      uint8_t last = track==0 ? sector : 255;

      for(uint16_t i=2; ok && i<=last; i++)
        ok = transmitNostalgiaByte(m_buffer[i]);
    }

  writePinCLK(HIGH);
  writePinDATA(HIGH);
  writePinCTRL(LOW);
  setATNInterruptEnabled(atnInterruptWasEnabled);

  // check whether ATN was asserted while we held the bus
  if( !readPinATN() ) atnRequest();

  return true;
}

#endif
