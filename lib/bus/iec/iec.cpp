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

//

#ifdef BUILD_IEC

#include "iec.h"
#include "../../device/iec/meatloaf.h"
#ifdef MEATLOAF_CARD_DETECT_HOTPLUG
#include "../../meatloaf/meat_media.h"
#endif

#include <cstring>
#include <memory>

#include "soc/io_mux_reg.h"
#include "driver/gpio.h"
#include "hal/gpio_hal.h"

#include "../../include/debug.h"
#include "../../include/pinmap.h"
#include "../../hardware/led.h"
#ifdef IEC_ROOT_BUTTON
#include "../../config-ml/mlConfig.h"
#endif

// 20 KB: ps HWM showed <1 KB used at idle; deep use (C64 LOAD through the
// MFile/stream chain) is the same class as console commands, which fit in
// 16 KB. The old 32 KB left internal RAM too scarce for the web server and
// console executor to coexist. Re-check `ps` HWM after heavy C64 sessions.
#define MAIN_STACKSIZE	 20480
#define MAIN_PRIORITY	 17
#define MAIN_CPUAFFINITY 1

systemBus IEC;

systemBus::systemBus() : 
  IECBusHandler(
#ifdef IEC_SPLIT_ATN
                PIN_IEC_ATN_IN,
#else
                PIN_IEC_ATN,
#endif
#ifdef IEC_USE_LINE_DRIVERS
                PIN_IEC_CLK_IN, PIN_IEC_CLK_OUT, PIN_IEC_DATA_IN, PIN_IEC_DATA_OUT,
#else
                PIN_IEC_CLK_OUT, PIN_IEC_DATA_OUT,
#endif
#ifdef IEC_SPLIT_RESET
                PIN_IEC_RESET_IN,
#elif defined(IEC_HAS_RESET)
                PIN_IEC_RESET==GPIO_NUM_NC ? 0xFF : PIN_IEC_RESET,
#else
                0xFF,
#endif
                0xFF,
#ifdef IEC_SPLIT_SRQ
                PIN_IEC_SRQ_IN==GPIO_NUM_NC  ? 0xFF : PIN_IEC_SRQ_IN,
                PIN_IEC_SRQ_OUT==GPIO_NUM_NC ? 0xFF : PIN_IEC_SRQ_OUT
#else
                PIN_IEC_SRQ==GPIO_NUM_NC   ? 0xFF : PIN_IEC_SRQ
#endif
#ifdef IEC_SPLIT_ATN
                , PIN_IEC_ATN_OUT
#endif
#ifdef IEC_SPLIT_RESET
                , PIN_IEC_RESET_OUT
#endif
                )
{
#ifdef IEC_SUPPORT_PARALLEL
#ifdef IEC_SUPPORT_PARALLEL_XRA1405
  setParallelPins(PIN_PARALLEL_FLAG2 == GPIO_NUM_NC ? 0xFF : PIN_PARALLEL_FLAG2,
                  PIN_PARALLEL_PC2   == GPIO_NUM_NC ? 0xFF : PIN_PARALLEL_PC2,
                  PIN_SD_HOST_SCK    == GPIO_NUM_NC ? 0xFF : PIN_SD_HOST_SCK,
                  PIN_SD_HOST_MOSI   == GPIO_NUM_NC ? 0xFF : PIN_SD_HOST_MOSI,
                  PIN_SD_HOST_MISO   == GPIO_NUM_NC ? 0xFF : PIN_SD_HOST_MISO,
                  PIN_XRA1405_CS     == GPIO_NUM_NC ? 0xFF : PIN_XRA1405_CS);
#else
//#error "Can only support DolphinDos/SpeedDos using XRA1405 port expander"
  setParallelPins(PIN_PARALLEL_FLAG2 == GPIO_NUM_NC ? 0xFF : PIN_PARALLEL_FLAG2,
                  PIN_PARALLEL_PC2   == GPIO_NUM_NC ? 0xFF : PIN_PARALLEL_PC2,
                  PIN_PARALLEL_DATA0,
                  PIN_PARALLEL_DATA1,
                  PIN_PARALLEL_DATA2,
                  PIN_PARALLEL_DATA3,
                  PIN_PARALLEL_DATA4,
                  PIN_PARALLEL_DATA5,
                  PIN_PARALLEL_DATA6,
                  PIN_PARALLEL_DATA7);
#endif
#endif
}

static void ml_iec_intr_task(void* arg)
{
    while ( true )
    {
      IEC.service();
      taskYIELD(); // Allow other tasks to run
    }
}

// void init_gpio(gpio_num_t _pin)
// {
//     PIN_FUNC_SELECT(GPIO_PIN_MUX_REG[_pin], PIN_FUNC_GPIO);
//     gpio_set_direction(_pin, GPIO_MODE_INPUT);
//     gpio_pullup_en(_pin);
//     gpio_set_pull_mode(_pin, GPIO_PULLUP_ONLY);
//     gpio_set_level(_pin, 0);
//     return;
// }

void systemBus::setup()
{
  Debug_printf("IEC systemBus::setup()\r\n");
  begin();
#ifdef IEC_FP_JIFFY
  Debug_printf("JiffyDOS protocol supported\r\n");
#endif
#ifdef IEC_FP_EPYX
  Debug_printf("Epyx FastLoad protocol supported\r\n");
#endif
#ifdef IEC_FP_DOLPHIN
  Debug_printf("DolphinDOS protocol supported\r\n");
#endif
#ifdef IEC_FP_FC3
  Debug_printf("Final Cartridge 3 protocol supported\r\n");
#endif
#ifdef IEC_FP_AR6
  Debug_printf("Action Replay 6 protocol supported\r\n");
#endif
#ifdef IEC_FP_SPEEDDOS
  Debug_printf("SpeedDOS protocol supported\r\n");
#endif

//     // initial pin modes in GPIO
//     init_gpio(PIN_IEC_ATN);
//     init_gpio(PIN_IEC_CLK_IN);
//     init_gpio(PIN_IEC_CLK_OUT);
//     init_gpio(PIN_IEC_DATA_IN);
//     init_gpio(PIN_IEC_DATA_OUT);
//     init_gpio(PIN_IEC_SRQ);
// #ifdef IEC_HAS_RESET
//     init_gpio(PIN_IEC_RESET);
// #endif

#ifdef IEC_INVERTED_LINES
#warning intr_type likely needs to be fixed!
#endif

    // Start task
    // Create a new high-priority task to handle the main service loop
    // This is assigned to CPU1; the WiFi task ends up on CPU0
    xTaskCreatePinnedToCore(ml_iec_intr_task, "bus_iec", MAIN_STACKSIZE, NULL, MAIN_PRIORITY, NULL, MAIN_CPUAFFINITY);
}


#ifdef MEATLOAF_CARD_DETECT_HOTPLUG
void systemBus::releaseSdMediaContexts()
{
  sdMediaCleanupPending.store(true, std::memory_order_release);
  // Only the card-detect task calls this, one removal at a time. Keep
  // FATFS mounted until the IEC task has released its open streams.
  while( sdMediaCleanupPending.load(std::memory_order_acquire) )
    vTaskDelay(1);
}
#endif

#ifdef IEC_ROOT_BUTTON
void systemBus::currentDeviceSelected(IECDevice *device)
{
  for( int i = 0; i < MAX_DISK_DEVICES; ++i )
    {
      auto *drive = &Meatloaf.get_disks(i)->disk_dev;
      if( static_cast<IECDevice *>(drive)==device )
        {
          m_lastUsedLocalDrive = drive;
          return;
        }
    }
}
#endif

void systemBus::service()
{
#ifdef MEATLOAF_CARD_DETECT_HOTPLUG
  if( !inTransaction() && sdMediaCleanupPending.load(std::memory_order_acquire) )
    {
      for( int i = 0; i < MAX_DISK_DEVICES; i++ )
        Meatloaf.get_disks(i)->disk_dev.handleSdMediaChange();
      Meatloaf.handleSdMediaChange();
      ImageBroker::disposeUnderPath("/sd");
      sdMediaCleanupPending.store(false, std::memory_order_release);
    }
#endif
#ifdef IEC_ROOT_BUTTON
  // Run DOS commands on the IEC task, outside an active bus transaction.
  if( !inTransaction() && driveRootPending.exchange(false) )
    {
      iecDrive *drive = m_lastUsedLocalDrive;
      if( drive!=nullptr && drive->isActive() )
        {
          bool failed = false;
          drive->consoleExecDos("CD:^", &failed);
          if( !failed )
            mlConfig.save();
        }
    }
#endif
  task();
  
  bool error = false, memExeError = false, active = false;
  for(int i = 0; i < MAX_DISK_DEVICES; i++)
    {
      iecDrive *d = &(Meatloaf.get_disks(i)->disk_dev);
      error  |= d->hasError();
      memExeError |= d->hasMemExeError();
      active |= d->getNumOpenChannels()>0;
    }

  if( error )
    {
      static bool     flashState = false;
      static uint32_t prevFlash  = 0;
      if( (fnSystem.millis()-prevFlash) > (memExeError ? 100 : 250) )
        {
          flashState = !flashState;
          fnLedManager.set(eLed::LED_BUS, flashState);
          prevFlash = fnSystem.millis();
        }
    }
  else
    fnLedManager.set(eLed::LED_BUS, active);
}


void systemBus::shutdown()
{
  printf("IEC systemBus::shutdown()\r\n");
}


#endif /* BUILD_IEC */
