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

#ifndef TEST_N_HTTP_H
#define TEST_N_HTTP_H

// The real N: HTTP adapter (lib/network-protocol/HTTP.h) on the real ESP32 HTTP
// client (lib/http/fnHttpClient.h). What those two run on is faked: FreeRTOS's
// tasks by fake_tasks.h, and esp_http_client by test_n_http.cpp.

#include "fake_tasks.h"

#include "../test_n_file_protocols/n_device.h"
#include "../../../include/debug.h"

inline uint32_t esp_get_free_heap_size() { return 0; }
inline uint32_t esp_get_free_internal_heap_size() { return 0; }
#define __itoa(value, buf, base) sprintf(buf, "%d", value)

// HTTP.h takes fnHttpClient only on the ESP32. The headers above are the host's.
#define ESP_PLATFORM
#define DISABLE_WEBDAV_CLIENT // no expat here, and no directory is read
#include "../../../lib/network-protocol/HTTP.h"

#endif
