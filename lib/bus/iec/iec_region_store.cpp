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

#include <stdint.h>

// The images of the shared IRAM region (iec_region.h), one slot each: standard,
// JiffyDOS, host, fast. tools/iec_image_store.py fills them after the link. This table
// has a file of its own so that the compiler cannot use the marker's value elsewhere.
#define NOT_STORED 0x1ECCA5E5

extern "C" {
extern const uint32_t iec_image_store[4][1024];
__attribute__((used, aligned(4))) const uint32_t iec_image_store[4][1024] = {
    { NOT_STORED }, { NOT_STORED }, { NOT_STORED }, { NOT_STORED }
};
}
