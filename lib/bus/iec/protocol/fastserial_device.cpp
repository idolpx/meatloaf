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

// Fast Serial, the drive side: fastserial_device.h on the pins of the board, and the
// counter that sees a C128 announce itself. The bytes are an image of their own in the
// shared region (iec_region.h); the rest runs from flash.

#include "fastserial_pins.h"
#include "fastserial_device.h"

#if defined(ESP_PLATFORM)
#include <soc/soc_caps.h>
#endif

#if defined(SOC_PCNT_SUPPORTED) && SOC_PCNT_SUPPORTED
#include <driver/pulse_cnt.h>

using fastserial::Announcement;

static pcnt_unit_handle_t s_clocks = NULL;
static Announcement s_announcement;


// Count the clocks on SRQ from now on. False if this board cannot.
bool IECBusHandler::startFastSerial()
{
  if( s_clocks!=NULL ) return true;

#ifdef IEC_SPLIT_SRQ
  if( m_pinSRQout==0xFF ) return false;
#endif
  if( m_pinSRQ==0xFF ) return false;
#ifdef IEC_SUPPORT_PARALLEL
  if( isParallelPin(m_pinSRQ) ) return false;
#endif

  pcnt_unit_handle_t unit = NULL;
  pcnt_channel_handle_t channel = NULL;
  pcnt_unit_config_t unitConfig = {};
  unitConfig.low_limit = -1;
  unitConfig.high_limit = Announcement::COUNT_LIMIT;
  if( pcnt_new_unit(&unitConfig, &unit)!=ESP_OK ) return false;

  pcnt_glitch_filter_config_t filter = { .max_glitch_ns = 250 };
  pcnt_chan_config_t channelConfig = {};
  channelConfig.edge_gpio_num = m_pinSRQ;
  channelConfig.level_gpio_num = -1;
  bool ok = pcnt_unit_set_glitch_filter(unit, &filter)==ESP_OK &&
            pcnt_new_channel(unit, &channelConfig, &channel)==ESP_OK &&
            pcnt_channel_set_edge_action(channel, PCNT_CHANNEL_EDGE_ACTION_HOLD, PCNT_CHANNEL_EDGE_ACTION_INCREASE)==ESP_OK;

  // Before the unit is enabled everything can still be given back
  if( !ok )
    {
      if( channel!=NULL ) pcnt_del_channel(channel);
      pcnt_del_unit(unit);
      return false;
    }

  // The bytes only switch the output, this sets it up
  writePinSRQ(true);

  ESP_ERROR_CHECK(pcnt_unit_enable(unit));
  ESP_ERROR_CHECK(pcnt_unit_clear_count(unit));
  ESP_ERROR_CHECK(pcnt_unit_start(unit));
  s_announcement.clear(0, micros());
  s_clocks = unit;
  return true;
}


static int16_t clocksSeen()
{
  int count = 0;
  pcnt_unit_get_count(s_clocks, &count);
  return (int16_t) count;
}


// On each pass of the bus task, so that the age of the clocks is known
void IECBusHandler::watchFastSerial()
{
  if( s_clocks==NULL ) return;

  if( m_srqSending || m_srqSent )
    {
      // our own pulses
      if( !m_srqSending ) m_srqSent = false;
      s_announcement.clear(clocksSeen(), micros());
    }
  else
    s_announcement.see(clocksSeen(), micros());

  if( m_srqWaiting && !m_hostFast )
    {
      m_srqWaiting = false;
      sendSRQ();
    }
}


// At ATN, before the first byte
void IECBusHandler::checkFastSerial()
{
  if( s_clocks==NULL ) return;

  // The counter stays when the last drive is switched off
  bool enabled = false;
  for(uint8_t i=0; i<m_numDevices; i++)
    enabled |= m_devices[i]->isFastLoaderEnabled(IEC_FP_FAST_SERIAL);

  int16_t count = clocksSeen();
  if( enabled && !m_srqSending && !m_srqSent && s_announcement.fast(count, micros()) ) m_hostFast = true;

  // The clocks of the transfer that ended count for nothing at the next ATN
  s_announcement.clear(count, micros());
}

#else

bool IECBusHandler::startFastSerial() { return false; }
void IECBusHandler::watchFastSerial() {}
void IECBusHandler::checkFastSerial() {}

#endif


// CLK has been released: one byte from the computer
bool IEC_IMAGE_CODE(fastdev, IECBusHandler::receiveFastByte)(bool canWriteOk)
{
  IECFastPins pins { *this };
  uint8_t data = 0;
  bool eoi = false;

  noInterrupts();

  if( m_fastAnswer )
    {
      m_fastAnswer = false;
      fastserial::listenAnswer(pins);
    }

  bool ok = fastserial::listenByte(pins, data, eoi)==fastserial::Result::Ok && canWriteOk;

  // acknowledge before an interrupt can make it late
  writePinDATA(!ok);
  interrupts();

  if( ok ) m_currentDevice->write(data, eoi);
  return ok;
}


// One byte to the computer, see transmitIECByte()
bool IEC_IMAGE_CODE(fastdev, IECBusHandler::transmitFastByte)(uint8_t numData)
{
  IECFastPins pins { *this };

  noInterrupts();
  bool ok = !(m_flags & P_ATN) && fastserial::talkReady(pins, numData)==fastserial::Result::Ok;
  interrupts();
  if( !ok ) return false;

  bool doPeek = false;
#ifdef IEC_FP_AR6
  doPeek |= m_currentDevice->isFastLoaderEnabled(IEC_FP_AR6);
#endif
#ifdef IEC_FP_HYPRALOAD
  doPeek |= m_currentDevice->isFastLoaderEnabled(IEC_FP_HYPRALOAD);
#endif
  uint8_t data = doPeek ? m_currentDevice->peek() : m_currentDevice->read();

  noInterrupts();
  // The computer looks at SRQ once it has seen CLK low. An estimate, to be checked on a C128.
  fastserial::wait(pins, 40);
  ok = fastserial::talkByte(pins, data)==fastserial::Result::Ok;
  interrupts();
  if( !ok ) return false;

  m_dbgBytes++;
  if( doPeek ) m_currentDevice->read();
  return true;
}
