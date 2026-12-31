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

// Fast Serial, the host side: fastserial.h on the pins of the board. It is an image
// of its own in the shared region (iec_region.h), so it takes no IRAM of its own
// while it is smaller than the others. IECHostFast.cpp loads it and calls it.

#include "fastserial_pins.h"

using fastserial::Result;

bool IEC_IMAGE_CODE(fast, IECBusHandler::sendFastRequestHost)()
{
  IECFastPins pins { *this };
  fastserial::sendByte(pins, 0xFF);
  return true;
}


bool IEC_IMAGE_CODE(fast, IECBusHandler::countFastAnswerHost)(uint8_t &clocks)
{
  IECFastPins pins { *this };
  bool ready;
  noInterrupts();
  clocks = fastserial::countAnswer(pins, ready, 50000);
  interrupts();
  return ready;
}


bool IEC_IMAGE_CODE(fast, IECBusHandler::receiveFastBytesHost)(FastBlock &block, uint32_t &fastBytes, bool &eoi)
{
  IECFastPins pins { *this };
  Result result = Result::Ok;
  uint32_t start = pins.now();
  block.done = 0;
  eoi = false;

  noInterrupts();
  while( block.done < block.length && !eoi )
  {
    uint8_t value = 0;
    bool fast = false;
    result = fastserial::serialByte(pins, value, eoi, fast, block.waitUs);
    if( result != Result::Ok ) break;
    block.data[block.done++] = value;
    if( fast ) fastBytes++;
  }
  interrupts();

  block.result = (uint8_t) result;
  block.us = (pins.now() - start) / pins.ticksPerUs();
  return result == Result::Ok;
}


bool IEC_IMAGE_CODE(fast, IECBusHandler::receiveBurstHost)(FastBlock &block)
{
  IECFastPins pins { *this };
  Result result = Result::Ok;
  uint32_t start = pins.now(), waitUs = block.waitUs;
  block.done = 0;

  noInterrupts();
  while( block.done < block.length )
  {
    uint8_t value = 0;
    result = fastserial::burstByte(pins, block.clk, value, waitUs);
    if( block.done == 0 ) block.firstUs = (pins.now() - start) / pins.ticksPerUs();
    if( result != Result::Ok ) break;
    block.data[block.done++] = value;
    waitUs = 100000;
  }
  interrupts();

  block.result = (uint8_t) result;
  block.us = (pins.now() - start) / pins.ticksPerUs();
  return result == Result::Ok;
}


bool IEC_IMAGE_CODE(fast, IECBusHandler::sendBurstHost)(FastBlock &block, uint8_t &status)
{
  IECFastPins pins { *this };
  Result result = Result::Ok;
  uint32_t start = pins.now(), waitUs = block.waitUs;
  block.done = 0;

  while( block.done < block.length )
  {
    result = fastserial::burstSend(pins, block.clk, block.data[block.done], waitUs);
    if( block.done == 0 ) block.firstUs = (pins.now() - start) / pins.ticksPerUs();
    if( result != Result::Ok ) break;
    block.done++;
    waitUs = 100000;
  }

  if( result == Result::Ok )
  {
    noInterrupts();
    result = fastserial::burstStatus(pins, status, block.waitUs);
    interrupts();
  }

  block.result = (uint8_t) result;
  block.us = (pins.now() - start) / pins.ticksPerUs();
  return result == Result::Ok;
}
