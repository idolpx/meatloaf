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

// The ESP32-S3 protects IRAM from being written. This opens the first part of it,
// where the shared IEC region is, and then locks the protection for good, as
// ESP-IDF does at start-up with CONFIG_ESP_SYSTEM_MEMPROT_FEATURE_LOCK. That
// option has to be off, or it is too late here, so this locks in a build without the
// region too.

#include <initializer_list>
#include <sdkconfig.h>

#if CONFIG_IDF_TARGET_ESP32S3

#include "iec_region.h"

#include <esp_memprot.h>
#include <esp_private/esp_memprot_internal.h>
#include <freertos/FreeRTOS.h>

// With a 16 KB instruction cache, the 16 KB of IRAM up to here have a permission of their own
static const uint32_t AREA_END = 0x40378000;
static_assert(CONFIG_ESP32S3_INSTRUCTION_CACHE_SIZE == 0x4000, "the IEC region needs a 16 KB instruction cache");

extern "C" {
extern char _iec_region_start[] __attribute__((weak));
extern char _iec_std_size[] __attribute__((weak));
extern char _iec_jiffy_size[] __attribute__((weak));
extern char _iec_host_size[] __attribute__((weak));
extern char _iec_fast_size[] __attribute__((weak));
}

static bool lockProtection()
{
  bool ok = true;
  for(esp_mprot_mem_t memory : { MEMPROT_TYPE_IRAM0_SRAM, MEMPROT_TYPE_DRAM0_SRAM })
  {
    ok = ok && esp_mprot_set_split_addr_lock(memory, DEFAULT_CPU_NUM) == ESP_OK;
    ok = ok && esp_mprot_set_pms_lock(memory, DEFAULT_CPU_NUM) == ESP_OK;
    for(int core = 0; core < portNUM_PROCESSORS; core++)
      ok = ok && esp_mprot_set_monitor_lock(memory, core) == ESP_OK;
  }

  for(int core = 0; core < portNUM_PROCESSORS; core++)
  {
    ok = ok && esp_mprot_set_pms_lock(MEMPROT_TYPE_IRAM0_RTCFAST, core) == ESP_OK;
    ok = ok && esp_mprot_set_monitor_lock(MEMPROT_TYPE_IRAM0_RTCFAST, core) == ESP_OK;
  }

  return ok;
}

static bool openRegion()
{
  for(const char *size : { _iec_std_size, _iec_jiffy_size, _iec_host_size, _iec_fast_size })
    if( (uint32_t) _iec_region_start + (uint32_t) size > AREA_END ) return false;

  const uint32_t wanted = MEMPROT_OP_READ | MEMPROT_OP_WRITE | MEMPROT_OP_EXEC;
  uint32_t set = 0;
  return esp_mprot_set_pms_area(MEMPROT_PMS_AREA_ICACHE_1, wanted, DEFAULT_CPU_NUM) == ESP_OK
      && esp_mprot_get_pms_area(MEMPROT_PMS_AREA_ICACHE_1, &set, DEFAULT_CPU_NUM) == ESP_OK
      && set == wanted;
}

bool iecRegionUnlock()
{
  const bool open = _iec_region_start == nullptr || openRegion();
  return lockProtection() && open;
}

#endif // CONFIG_IDF_TARGET_ESP32S3
