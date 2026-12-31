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

#ifndef IEC_IMAGE_H
#define IEC_IMAGE_H

#include <stdint.h>

// The timed IEC code that is loaded into the shared IRAM region (iec_region.h).
enum class IECImage : uint8_t { None, Standard, JiffyDOS, Host, Fast };

// Which image a transfer with the computer needs. parallel: DolphinDOS or
// SpeedDOS, whose code is resident. None means: leave the region as it is.
constexpr IECImage iecTransferImage(bool jiffy, bool parallel)
{
  return jiffy ? IECImage::JiffyDOS : parallel ? IECImage::None : IECImage::Standard;
}

// Did the build put an image in this slot of the flash table? The marker is the
// one in iec_region_store.cpp. No image starts with 0: its first word is a literal
// or an entry instruction, and tools/iec_image_store.py checks that.
constexpr bool iecImageStored(const uint32_t *slot)
{
  return slot[0] != 0x1ECCA5E5 && slot[0] != 0;
}

// Keeps the bus task and host mode from using the region at the same time. Each side
// says that it wants in before it looks at the other one, and the order of the two is
// kept (sequentially consistent), so at least one of them sees the other. The bus task
// never waits: while the host waits or runs, it stays out.
//
// The compiler's atomics and not std::atomic: debug builds call the member functions
// of std::atomic, in flash, and timed code asks hostIsIn().
class IECRegionGate
{
 public:
  // Bus task: false means stay out for this pass
  inline __attribute__((always_inline)) bool enterBus()
  {
    __atomic_store_n(&m_bus, true, __ATOMIC_SEQ_CST);
    if( !__atomic_load_n(&m_host, __ATOMIC_SEQ_CST) ) return true;
    leaveBus();
    return false;
  }
  inline __attribute__((always_inline)) void leaveBus() { __atomic_store_n(&m_bus, false, __ATOMIC_SEQ_CST); }

  // Host: ask, then call enterHost() until it is true before using the region
  void requestHost() { __atomic_store_n(&m_host, true, __ATOMIC_SEQ_CST); }
  bool enterHost()
  {
    if( __atomic_load_n(&m_bus, __ATOMIC_SEQ_CST) ) return false;
    __atomic_store_n(&m_hostIn, true, __ATOMIC_SEQ_CST);
    return true;
  }
  void releaseHost()
  {
    __atomic_store_n(&m_hostIn, false, __ATOMIC_SEQ_CST);
    __atomic_store_n(&m_host, false, __ATOMIC_SEQ_CST);
  }

  // Host mode drives the lines, not only asked for them
  inline __attribute__((always_inline)) bool hostIsIn() const { return __atomic_load_n(&m_hostIn, __ATOMIC_SEQ_CST); }

 private:
  bool m_bus = true;     // until the first pass ends: before that nothing is set up
  bool m_host = false, m_hostIn = false;
};

#endif
