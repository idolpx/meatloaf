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

// Fast Serial as the host sees it: bytes clocked on SRQ, and the handshake of the
// burst commands. The code is written against a small interface to the pins, so the
// same code runs on a board (protocol/fastserial.cpp) and against a simulated drive
// (test/native/test_iec_fastserial). How the protocol works, and which parts still
// have to be confirmed on a drive, is in docs/loaders/cbm-fast-serial.md.
//
// A Pins class has: bool clk(), data(), srq() - true is a released line;
// void setClk/setData/setSrq(bool released); uint32_t now(), ticksPerUs();
// void breathe() - let waiting interrupts run, called only where the drive waits for
// the host or where nothing else is possible.

#ifndef IEC_FASTSERIAL_H
#define IEC_FASTSERIAL_H

#include <stdint.h>

#define FS_INLINE inline __attribute__((always_inline))

namespace fastserial {

enum class Result : uint8_t
{
  Ok,
  NoStart,    // the byte did not begin in time
  LostClock,  // it began, but not all eight clocks were seen
  Late        // a bit may have been read after it had changed
};

// Longest time with interrupts off while waiting for a drive (the watchdog has 800 ms)
static const uint32_t SLICE_US = 400000;
// Longest gap between two clock edges of one byte. A drive's takes 3 to 5 us.
static const uint32_t EDGE_US = 500;

template<class P> FS_INLINE bool passed(P &p, uint32_t since, uint32_t us)
{
  return (uint32_t) (p.now() - since) >= us * p.ticksPerUs();
}

template<class P> FS_INLINE void wait(P &p, uint32_t us)
{
  uint32_t start = p.now();
  while( !passed(p, start, us) );
}

// Eight bits, highest first, at the C128's speed. The host makes the clock, so an
// interrupt in between only makes a bit longer. $FF is the request that tells every
// drive on the bus that the host is fast.
template<class P> FS_INLINE void sendByte(P &p, uint8_t value)
{
  for(uint8_t mask = 0x80; mask != 0; mask >>= 1)
  {
    p.setData((value & mask) != 0);
    p.setSrq(false);
    wait(p, 5);
    p.setSrq(true);
    wait(p, 5);
  }
  p.setData(true);
}

// `seen` becomes a time at which SRQ was not yet, or only just, low
template<class P> FS_INLINE bool waitSrqLow(P &p, uint32_t &seen)
{
  uint32_t start = p.now();
  seen = start;
  while( p.srq() )
  {
    seen = p.now();
    if( passed(p, start, EDGE_US) ) return false;
  }
  return true;
}

// The eight bits after the first falling edge was seen at `low`. The drive makes the clock.
// A bit is read right after the rising edge, and the drive may change DATA 4 us later.
// So SRQ has to be still high afterwards, and the time since it was last seen low has
// to be short: nothing follows the last bit that would show a stall on the line. A
// stall longer than a whole clock loses one, and then the last one never comes.
// `holdUs` is how long the sender is known to leave DATA alone after the rising edge.
template<class P> FS_INLINE Result receiveBits(P &p, uint8_t &value, uint32_t low, uint32_t holdUs = 3)
{
  Result result = Result::Ok;
  uint8_t bits = 0;
  for(uint8_t i = 0; i < 8; i++)
  {
    if( i > 0 && !waitSrqLow(p, low) ) return Result::LostClock;

    uint32_t start = low, t = low;
    while( !p.srq() )
    {
      low = t;
      t = p.now();
      if( passed(p, start, EDGE_US) ) return Result::LostClock;
    }
    bits = (bits << 1) | (p.data() ? 1 : 0);
    if( passed(p, low, holdUs) || !p.srq() ) result = Result::Late;
  }
  value = bits;
  return result;
}

template<class P> FS_INLINE Result receiveByte(P &p, uint8_t &value, uint32_t waitUs)
{
  uint32_t start = p.now(), slice = start, seen = start;
  while( p.srq() )
  {
    seen = p.now();
    if( passed(p, start, waitUs) ) return Result::NoStart;
    if( passed(p, slice, SLICE_US) )
    {
      p.breathe();
      slice = p.now();
    }
  }
  return receiveBits(p, value, seen);
}

// Burst read: the drive sends one byte for each change of CLK. `clk` is the level the
// host has on the line; it starts released, and stays the same between the calls.
template<class P> FS_INLINE Result burstByte(P &p, bool &clk, uint8_t &value, uint32_t waitUs)
{
  p.breathe();
  clk = !clk;
  p.setClk(clk);
  return receiveByte(p, value, waitUs);
}

// Burst write: the drive changes CLK when it wants a byte. `seen` is the level the
// host saw last; it starts released.
template<class P> FS_INLINE Result burstSend(P &p, bool &seen, uint8_t value, uint32_t waitUs)
{
  uint32_t start = p.now();
  while( p.clk() == seen )
    if( passed(p, start, waitUs) ) return Result::NoStart;
  seen = !seen;
  sendByte(p, value);
  return Result::Ok;
}

// The status after a written sector: pulling CLK says that the host now listens
template<class P> FS_INLINE Result burstStatus(P &p, uint8_t &status, uint32_t waitUs)
{
  p.setClk(false);
  Result result = receiveByte(p, status, waitUs);
  p.setClk(true);
  return result;
}

// One byte from an addressed talker, with DATA held by the host before and after it.
// The talker holds CLK during the whole byte if it sends it on SRQ; if CLK is released
// first, it is a standard byte, lowest bit first.
template<class P> FS_INLINE Result serialByte(P &p, uint8_t &value, bool &eoi, bool &fast, uint32_t waitUs)
{
  // the talker has to see the acknowledge of the byte before
  wait(p, 30);

  uint32_t start = p.now(), slice = start;
  while( !p.clk() )
  {
    if( passed(p, start, waitUs) ) return Result::NoStart;
    if( passed(p, slice, SLICE_US) )
    {
      p.breathe();
      slice = p.now();
    }
  }
  p.breathe();

  eoi = false;
  p.setData(true);
  start = p.now();
  while( p.clk() )
  {
    if( !eoi && passed(p, start, 300) )
    {
      p.setData(false);
      wait(p, 60);
      p.setData(true);
      eoi = true;
      start = p.now();
    }
    else if( eoi && passed(p, start, 10000) )
      return Result::NoStart;
  }

  start = p.now();
  uint32_t seen = start;
  while( p.srq() && !p.clk() )
  {
    seen = p.now();
    if( passed(p, start, 10000) ) return Result::LostClock;
  }

  Result result = Result::Ok;
  fast = !p.srq();
  if( fast )
  {
    result = receiveBits(p, value, seen);
    if( result == Result::LostClock ) return result;
  }
  else
  {
    uint8_t bits = 0;
    for(uint8_t i = 0; i < 8; i++)
    {
      start = p.now();
      while( !p.clk() )
        if( passed(p, start, 10000) ) return Result::LostClock;
      bits = (bits >> 1) | (p.data() ? 0x80 : 0);
      if( !p.clk() ) result = Result::Late;
      start = p.now();
      while( p.clk() )
        if( passed(p, start, 10000) ) return Result::LostClock;
    }
    value = bits;
  }

  p.setData(false);
  return result;
}

// A drive that was asked to be fast and is now a listener answers when the host
// releases CLK: eight clocks on SRQ before it releases DATA. Returns how many came;
// `ready` is false if DATA was never released. Leaves CLK pulled again.
template<class P> FS_INLINE uint8_t countAnswer(P &p, bool &ready, uint32_t waitUs)
{
  uint8_t clocks = 0;
  bool level = true;
  uint32_t start = p.now();
  p.setClk(true);
  while( !(ready = p.data()) && !passed(p, start, waitUs) )
  {
    bool srq = p.srq();
    if( level && !srq && clocks < 255 ) clocks++;
    level = srq;
  }
  p.setClk(false);
  return clocks;
}

} // namespace fastserial

#endif
