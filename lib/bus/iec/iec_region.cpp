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

#include "iec_region.h"

#include <esp_attr.h>
#include <esp_timer.h>
#include <initializer_list>
#include <stdio.h>
#include <stdlib.h>

extern "C" {
// From iec_overlay.ld. It does not exist in a build without it.
extern uint32_t _iec_region_start[] __attribute__((weak));

// From iec_region_store.cpp
extern const uint32_t iec_image_store[];
}

__attribute__((weak)) bool iecRegionUnlock()
{
  return true;
}

static uint32_t IRAM_ATTR imageEntry(IECImage image)
{
  return iec_image_store[(uint8_t) image - 1];
}

bool IECRegion::swaps()
{
  return _iec_region_start != nullptr;
}

void IECRegion::begin()
{
  if( m_begun ) return;
  m_begun = true;

  const bool ready = iecRegionUnlock();
  if( swaps() )
  {
    const char *problem = ready ? nullptr : "memory is locked";
    for(IECImage image : { IECImage::Standard, IECImage::JiffyDOS, IECImage::Host, IECImage::Fast,
                           IECImage::FastDevice })
      if( !iecImageStored(imageEntry(image)) )
        problem = "images are not in this build";

    if( problem )
    {
      printf("IEC region: %s\n", problem);
      abort();
    }
  }
  else
    printf("IEC region: not in this build, all protocols stay loaded\n");

  load(IECImage::Standard);
}

void IRAM_ATTR IECRegion::load(IECImage image)
{
  if( image == IECImage::None || image == m_current ) return;

  if( _iec_region_start )
  {
    int64_t start = esp_timer_get_time();
    m_current = IECImage::None;

    // IRAM takes only whole words
    volatile uint32_t *to = _iec_region_start;
    const uint32_t entry = imageEntry(image);
    const uint32_t *from = iec_image_store + iecImageStart(entry);
    for(uint32_t words = iecImageWords(entry); words > 0; words--) *to++ = *from++;
    __asm__ __volatile__("memw\nisync");

    m_stats.lastUs = (uint32_t) (esp_timer_get_time() - start);
    if( m_stats.lastUs > m_stats.worstUs ) m_stats.worstUs = m_stats.lastUs;
  }

  m_stats.loads++;
  m_current = image;
}

bool IECRegion::verify(IECImage image) const
{
  if( image != m_current ) return false;
  if( !swaps() ) return true;

  const volatile uint32_t *loaded = _iec_region_start;
  const uint32_t entry = imageEntry(image);
  const uint32_t *stored = iec_image_store + iecImageStart(entry);
  for(uint32_t i = 0; i < iecImageWords(entry); i++)
    if( loaded[i] != stored[i] ) return false;

  return true;
}
