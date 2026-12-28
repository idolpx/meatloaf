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

// Host stub for ESP-IDF's monotonic microsecond clock.
//
// modem.cpp's now_ms() is the only consumer here, and it is used for the +++
// guard-time windows. A steady_clock reading keeps those comparisons
// meaningful on the host without pulling in anything ESP-specific.
#ifndef ML_STUB_ESP_TIMER_H
#define ML_STUB_ESP_TIMER_H

#include <stdint.h>

#ifdef __cplusplus
#include <chrono>

static inline int64_t esp_timer_get_time(void)
{
    using namespace std::chrono;
    return duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
}
#endif

#endif
