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

// Fast Serial as a drive does it, for a C128: recognising the computer's announcement,
// and the bytes of a listener and a talker. Written against the same interface to the
// pins as fastserial.h, with one more function:
//
// bool attention() - ATN or RESET has been asserted, so the transfer is over.
//
// protocol/fastserial_device.cpp runs it on a board and
// test/native/test_iec_fastserial_device against a simulated C128. What it rests on is
// in docs/loaders/cbm-fast-serial.md.

#ifndef IEC_FASTSERIAL_DEVICE_H
#define IEC_FASTSERIAL_DEVICE_H

#include "fastserial.h"

namespace fastserial {

// A computer that can do Fast Serial clocks eight times on SRQ just before it asserts
// ATN. A counter counts the clocks; this decides from its value what they were.
class Announcement
{
public:
  // Clocks older than this at ATN are not an announcement. An estimate, to be checked
  // on a C128.
  static const uint32_t RECENT_US = 1000;
  // The counter starts again at 0 here. A multiple of 8, so that the sum below holds.
  static const int16_t COUNT_LIMIT = 32760;

  // the counter's present value; call it often, so that the age of the clocks is known
  void see(int16_t count, uint32_t nowUs)
  {
    if( count == m_last ) return;
    // clocks after a pause do not belong to those before it
    if( nowUs - m_changedUs >= RECENT_US ) m_base = m_last;
    m_last = count;
    m_changedUs = nowUs;
  }

  // forget everything up to this value
  void clear(int16_t count, uint32_t nowUs)
  {
    m_base = m_last = count;
    m_changedUs = nowUs;
  }

  // At ATN: did the computer announce itself? A fast byte just before ATN adds eight.
  bool fast(int16_t count, uint32_t nowUs)
  {
    see(count, nowUs);
    uint16_t clocks = (uint16_t) m_last - (uint16_t) m_base;
    return clocks != 0 && clocks % 8 == 0 && nowUs - m_changedUs < RECENT_US;
  }

private:
  int16_t m_last = 0, m_base = 0;
  uint32_t m_changedUs = 0;
};


template<class P> FS_INLINE bool waitClk(P &p, bool level, uint32_t us)
{
  uint32_t start = p.now();
  while( p.clk() != level )
    if( p.attention() || passed(p, start, us) ) return false;
  return true;
}

template<class P> FS_INLINE bool waitData(P &p, bool level, uint32_t us)
{
  uint32_t start = p.now();
  while( p.data() != level )
    if( p.attention() || passed(p, start, us) ) return false;
  return true;
}

// The computer may take as long as it likes
template<class P> FS_INLINE bool awaitData(P &p, bool level)
{
  uint32_t slice = p.now();
  while( p.data() != level )
  {
    if( p.attention() ) return false;
    if( passed(p, slice, SLICE_US) )
    {
      p.breathe();
      slice = p.now();
    }
  }
  return true;
}

// Eight clocks at a 1571's speed, with DATA as it is
template<class P> FS_INLINE void clockOut(P &p, uint8_t value, bool driveData)
{
  for(uint8_t mask = 0x80; mask != 0; mask >>= 1)
  {
    if( driveData ) p.setData((value & mask) != 0);
    p.setSrq(false);
    wait(p, 3);
    p.setSrq(true);
    wait(p, 4);
  }
}

// The listener's own announcement, once per session: a $00 on SRQ when the computer has
// released CLK for the first byte. DATA is held already and stays so.
template<class P> FS_INLINE void listenAnswer(P &p)
{
  clockOut(p, 0, false);
}

// One byte from the computer, which has released CLK. It comes on SRQ, or in standard
// form if CLK is released again before SRQ falls. The computer sends its last byte (EOI)
// in standard form. Returns with DATA released: the caller acknowledges by pulling it.
template<class P> FS_INLINE Result listenByte(P &p, uint8_t &value, bool &eoi)
{
  eoi = false;
  p.setData(true);

  uint32_t start = p.now(), seen = start;
  while( p.srq() && p.clk() )
  {
    seen = p.now();
    if( p.attention() ) return Result::NoStart;
    if( !eoi && passed(p, start, 200) )
    {
      p.setData(false);
      wait(p, 80);
      p.setData(true);
      eoi = true;
      start = p.now();
    }
    else if( eoi && passed(p, start, 1000) )
      return Result::NoStart;
  }

  start = p.now();
  while( p.srq() && !p.clk() )
  {
    seen = p.now();
    if( p.attention() || passed(p, start, 1000) ) return Result::NoStart;
  }

  // The C128 leaves DATA alone for 5 us after the rising edge
  if( !p.srq() ) return receiveBits(p, value, seen, 4);

  uint8_t bits = 0;
  for(uint8_t i = 0; i < 8; i++)
  {
    if( !waitClk(p, true, 1000) ) return Result::LostClock;
    bits = (bits >> 1) | (p.data() ? 0x80 : 0);
    if( !waitClk(p, false, 1000) ) return Result::LostClock;
  }
  value = bits;
  return Result::Ok;
}

// Before each byte to the computer: ready to send, and EOI if one byte is left. Leaves
// CLK pulled, which leaves time to fetch the byte. With nothing to send CLK stays
// released, and the computer takes that as an error.
template<class P> FS_INLINE Result talkReady(P &p, uint8_t numData)
{
  // see IECBusHandler::transmitIECByte()
  bool verifyError = p.data();

  p.setClk(true);
  if( !awaitData(p, true) ) return Result::NoStart;

  if( numData == 1 || verifyError )
  {
    if( verifyError ? !awaitData(p, false) : !waitData(p, false, 1000) ) return Result::NoStart;
    if( !waitData(p, true, 1000) ) return Result::NoStart;
  }

  if( numData == 0 ) return Result::NoStart;
  p.setClk(false);
  return Result::Ok;
}

// One byte on SRQ with CLK held, then the computer's acknowledge
template<class P> FS_INLINE Result talkByte(P &p, uint8_t value)
{
  clockOut(p, value, true);
  p.setData(true);
  return waitData(p, false, 1000) ? Result::Ok : Result::LostClock;
}

} // namespace fastserial

#endif
