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

#include "iec_image.h"
#include "IECConfig.h"

// The images of the shared IRAM region (iec_region.h). It starts with a directory,
// see iec_image.h. tools/iec_image_store.py fills it after the link, and fails the
// build if the images need more room. The table has a file of its own so that the
// compiler cannot use the marker's value elsewhere.
#define NOT_STORED 0x1ECCA5E5

#ifdef IEC_IMPL_SOFTLOAD
#define STORE_WORDS 10240
#else
#define STORE_WORDS 4608
#endif

extern "C" {
extern const uint32_t iec_image_store[STORE_WORDS];
__attribute__((used, aligned(4))) const uint32_t iec_image_store[STORE_WORDS] = { NOT_STORED };
}
