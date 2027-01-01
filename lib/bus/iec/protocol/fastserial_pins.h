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

// The pins of the board for fastserial.h and fastserial_device.h

#ifndef IEC_FASTSERIAL_PINS_H
#define IEC_FASTSERIAL_PINS_H

#include "../IECBusHandlerInternal.h"
#include "fastserial.h"

struct IECFastPins
{
  IECBusHandler &bus;

  FS_INLINE bool clk()  { return bus.readPinCLK(); }
  FS_INLINE bool data() { return bus.readPinDATA(); }
  FS_INLINE bool srq()  { return bus.readPinSRQ(); }
  FS_INLINE void setClk(bool v)  { bus.writePinCLK(v); }
  FS_INLINE void setData(bool v) { bus.writePinDATA(v); }

  // writePinSRQ() takes far longer than a bit
  FS_INLINE void setSrq(bool v)
  {
#if !defined(IEC_USE_SRQ_LINE_DRIVER)
    // open collector; writePinSRQ(true) has set the output to low before
    pinModeFastExt(bus.m_pinSRQ, bus.m_regSRQmode, bus.m_bitSRQout, v ? INPUT : OUTPUT);
#elif defined(IEC_USE_INVERTED_LINE_DRIVERS)
    digitalWriteFastExt(bus.m_pinSRQout, bus.m_regSRQwrite, bus.m_bitSRQout, !v);
#else
    digitalWriteFastExt(bus.m_pinSRQout, bus.m_regSRQwrite, bus.m_bitSRQout, v);
#endif
  }

#ifdef ESP_PLATFORM
  FS_INLINE uint32_t now() { return esp_cpu_get_cycle_count(); }
  FS_INLINE uint32_t ticksPerUs() { return timer_cycles_per_us_div2 * 2; }
#else
  FS_INLINE uint32_t now() { return micros(); }
  FS_INLINE uint32_t ticksPerUs() { return 1; }
#endif

  FS_INLINE bool attention()
  {
    return !bus.readPinATN() || (bus.m_flags & P_ATN) || !bus.isResetPinIdle();
  }

  FS_INLINE void breathe() { interrupts(); noInterrupts(); }
};

#endif
