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
enum class IECImage : uint8_t { None, Standard, JiffyDOS, Host };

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

#endif
