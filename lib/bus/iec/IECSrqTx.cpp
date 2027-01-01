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
// IECSrqTx -- see IECSrqTx.h for the waveform
// -----------------------------------------------------------------------------

#include "IECSrqTx.h"
#include "IECBusHandler.h"

#if defined(ESP_PLATFORM)

#include <mutex>

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <esp_cpu.h>
#include <esp_rom_sys.h>

#if defined(MEATLOAF_VICE)
#include "IECBusHandlerInternal.h"
#define wait_cycles(from, cycles) \
  { const int32_t left = (int32_t) ((cycles) - (mlCycleCount() - (from))); \
    if( left > 0 ) spend_cycles(left); }
#else
#include "../../../include/debug.h"
#define wait_cycles(from, cycles) while( (int32_t) (esp_cpu_get_cycle_count() - (from)) < (int32_t) (cycles) )
#endif

#define SRQ_LATE_US      25    // an edge later than this is not sent; the receiver's IRQ latency needs the rest of half a unit
#define SRQ_TRIES        8


bool IECSrqTx::sendByte(IECBusHandler *bus, uint8_t data)
{
  const uint32_t perUs = esp_rom_get_cpu_ticks_per_us();

#if defined(MEATLOAF_VICE)
  mlPrecise(true);    // each edge reaches the computer at its own time
#endif
  // Falling edges are scheduled from a common start, not from the previous
  // edge, so a late edge does not push the rest of the byte back. Interrupts
  // are off only from shortly before each edge to the end of its pulse; while
  // they are on, higher-priority tasks can preempt this one (on core 0, Wi-Fi
  // and lwIP made edges up to ~240 us late). A late edge is not sent: the
  // byte is abandoned, and after the gap the receiver takes the next edge as
  // a new start and drops the partial byte.
  // portDISABLE_INTERRUPTS() and not noInterrupts(): that macro also clears
  // the haveInterrupts flag the bus task on core 1 reads.
  const uint32_t lead = 20 * perUs;
  const uint32_t late = SRQ_LATE_US * perUs;
  const esp_cpu_cycle_count_t start = esp_cpu_get_cycle_count() + lead;
  uint32_t edgeUs = 0;
  bool ok = true;
  for( int i=0; i<9 && ok; i++ )
    {
      if( i>0 )
        edgeUs += (data & (1u << (i-1))) ? 2 * IEC_SRQ_UNIT_US : IEC_SRQ_UNIT_US;

      const uint32_t fall = edgeUs * perUs;
      const uint32_t rise = (edgeUs + IEC_SRQ_PULSE_US) * perUs;
      wait_cycles(start, fall - lead);

      portDISABLE_INTERRUPTS();
      // writePinSRQ() runs from flash. Released again (no change on the line)
      // first, so a cache miss cannot make the edge late: ~15 us was measured,
      // which turned 0x55 into 0x50 at 60 us units.
      bus->writePinSRQ(true);
      if( (int32_t) (esp_cpu_get_cycle_count() - start) > (int32_t) (fall + late) )
        ok = false;
      else
        {
          wait_cycles(start, fall);
          bus->writePinSRQ(false);
          wait_cycles(start, rise);
          bus->writePinSRQ(true);
        }
      portENABLE_INTERRUPTS();
    }

#if defined(MEATLOAF_VICE)
  mlPrecise(false);
#endif
  // The gap only has a minimum, so it is timed with interrupts on.
  esp_rom_delay_us((IEC_SRQ_GAP_UNITS * IEC_SRQ_UNIT_US) - IEC_SRQ_PULSE_US);
  return ok;
}


bool IECSrqTx::send(IECBusHandler *bus, uint8_t data)
{
  // One sender at a time: two interleaved byte schedules would garble both.
  static std::mutex lock;
  std::lock_guard<std::mutex> guard(lock);

  for( int tries=0; tries<SRQ_TRIES; tries++ )
    if( sendByte(bus, data) ) return true;

  Debug_printv("SRQ: byte %02X dropped, every edge schedule was late", data);
  return false;
}

#else

bool IECSrqTx::send(IECBusHandler *, uint8_t) { return false; }

#endif
