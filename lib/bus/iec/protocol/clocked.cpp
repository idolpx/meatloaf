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
// The ATN-clocked byte writer, shared by Booze and Bitfire. Ported from
// sd2iec's clocked_write_byte() (Ingo Korb, GPL v2).
//
// Two bits leave per ATN transition -- CLK takes the low bit of the pair and
// DATA the next -- with the waits alternating: ATN high before the first and
// third pair, ATN low before the second and fourth. Least significant pair
// first, and a set bit RELEASES its line.
//
// The routine deliberately returns with the last pair still unacknowledged;
// its callers wait for the closing ATN edge themselves, because what they do
// next differs.
// -----------------------------------------------------------------------------

#include "../IECBusHandlerInternal.h"

#if (defined(IEC_FP_BOOZE) || defined(IEC_FP_BITFIRE) || defined(IEC_FP_SPINDLE) || defined(IEC_FP_SPARKLE) || defined(IEC_FP_KRILL)) && defined(IEC_IMPL_SOFTLOAD)

bool IEC_IMAGE_CODE(clocked, IECBusHandler::fastWaitATN)(bool state, uint32_t timeoutMs)
{
#ifdef ESP_PLATFORM
  // The receiver samples the bus about 10 us after each ATN edge, so the
  // poll loop must not call into flash: micros() (esp_timer_get_time()) can
  // stall on a flash access conflict with the other core. The cycle counter
  // is a single instruction, the same clock the other timing helpers use.
  uint32_t start = esp_cpu_get_cycle_count();
  uint32_t timeoutCycles = timeoutMs ? (uint32_t)timeoutMs * 2000UL * timer_cycles_per_us_div2 : 0;
  // Leave interrupts as the caller had them. Some callers wait here with
  // interrupts on; switching them off for good trips the interrupt watchdog
  // at the caller's next long wait.
  const bool feed = !haveInterrupts;
#else
  // micros() rather than millis(): it is the clock the bus handler's own
  // timing helpers use and the one available on every platform here.
  uint32_t start = micros();
  uint32_t timeoutUs = timeoutMs * 1000;
#endif

  while( readPinATN()!=state )
    {
      if( !isResetPinIdle() ) return false;
#ifdef ESP_PLATFORM
      if( timeoutCycles!=0 && (uint32_t)(esp_cpu_get_cycle_count()-start) > timeoutCycles ) return false;
      // Feed the interrupt watchdog only once this wait has been quiet for a
      // while. Inside a block the ATN edges are 18 us apart, and letting a
      // pending Wi-Fi/SD interrupt run there can overrun the edge and shift
      // every following pair by two, which ends in the block-end deadlock.
      // The feed timer is shared, so it can expire in the middle of a
      // transfer even though interrupts were only off since the block began.
      if( feed
          && (uint32_t)(esp_cpu_get_cycle_count()-start) > 2000UL*2UL*timer_cycles_per_us_div2
          && !timer_less_than(IWDT_FEED_TIME) )
        { interrupts(); noInterrupts(); timer_reset(); }
#else
      if( timeoutUs!=0 && (micros()-start) > timeoutUs ) return false;
#endif
    }

  return true;
}


bool IEC_IMAGE_CODE(clocked, IECBusHandler::clockedWriteByte)(uint8_t b, uint32_t timeoutMs)
{
  for(uint8_t i=0; i<8; i+=2)
    {
      uint8_t o = b;
      b >>= 2;

      if( i & 2 )
        { if( !fastWaitATN(LOW, timeoutMs) ) return false; }
      else
        { if( !fastWaitATN(HIGH, timeoutMs) ) return false; }

      writePinCLK (o & 1);
      writePinDATA(o & 2);
    }

  return true;
}

#endif


#ifdef IEC_IMPL_SOFTLOAD

// sd2iec answers "wrong disk" by spinning on its dir_changed flag until the
// user swaps the image. The equivalent here is the device's media generation
// counter, which every path that can change the medium bumps -- mount(),
// unmount() and set_cwd(). A counter rather than a flag means nothing has to
// clear it and two waiters cannot steal the event from each other.
//
// atnWaiting is the level the computer keeps ATN at while it waits. Most
// loaders hold it low; Bitfire leaves it high.
bool IECBusHandler::waitForDiskChange(bool atnWaiting)
{
  uint32_t gen = m_currentDevice->mediaGeneration();

  while( m_currentDevice->mediaGeneration()==gen )
    {
      // ATN at the other level means the computer has given up waiting
      if( readPinATN()!=atnWaiting || !isResetPinIdle() ) return false;

      // The swap comes from another task -- the console, the web UI, the SD
      // card being changed -- so this has to yield rather than spin, and it
      // must not hold interrupts off while it does.
      delay(10);
    }

  return true;
}

#endif
