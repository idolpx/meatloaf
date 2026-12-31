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
//
// Runs a loader that comes from a protocol file (iec_protocol.h)

#include "../IECBusHandlerInternal.h"

#ifdef IEC_PROTOCOL_FILES

#include "../iec_protocol_files.h"

static void RAMFUNC(protocolInterrupts)(bool on)
{
  if( on ) { interrupts(); } else { noInterrupts(); }
}

bool RAMFUNC(IECBusHandler::protocolResetIdle)(void *bus)
{
  return ((IECBusHandler *) bus)->isResetPinIdle();
}

bool IECBusHandler::protocolLastFile(void *bus, uint8_t *track, uint8_t *sector)
{
  return ((IECBusHandler *) bus)->m_currentDevice->lastFileStart(*track, *sector);
}

bool IECBusHandler::protocolReadSector(void *bus, uint8_t track, uint8_t sector, uint8_t *data)
{
  return ((IECBusHandler *) bus)->m_currentDevice->epyxReadSector(track, sector, data);
}


void IECBusHandler::holdLines(uint32_t hold)
{
  if( hold & IEC_PROTOCOL_HOLD_CLK )  writePinCLK(LOW);
  if( hold & IEC_PROTOCOL_HOLD_DATA ) writePinDATA(LOW);
}


void IECBusHandler::releaseLines()
{
  writePinCLK(HIGH);
  writePinDATA(HIGH);
}


// The lines in "hold" are low already. When the file cannot be used they stay so,
// and the answer is what is wrong with it.
const char *IECBusHandler::runProtocolFile(IECDevice *dev, int row, uint16_t param, const uint8_t *cmd, uint8_t cmdLen)
{
  const IECProtocolFiles::Entry *file = IECProtocolFiles::entryOfRow(row);
  if( !file ) return "removed";
  const char *problem = IECProtocolFiles::load(file, m_region);
  if( problem ) return problem;

  selectCurrentDevice(dev);
  const bool atnInterruptWasEnabled = isATNInterruptEnabled();
  setATNInterruptEnabled(false);
  writePinCTRL(HIGH);      // ATN must not pull DATA in hardware, if it can

  // For a read as well as for a write: the bit when the line is released
#if defined(IEC_USE_LINE_DRIVERS) && defined(IEC_USE_INVERTED_INPUTS)
  #define IEC_LINE_IN(reg, bit)  { (volatile uint32_t *) (reg), (bit), 0 }
#else
  #define IEC_LINE_IN(reg, bit)  { (volatile uint32_t *) (reg), (bit), (bit) }
#endif
#if defined(IEC_USE_LINE_DRIVERS) && !defined(IEC_USE_INVERTED_LINE_DRIVERS)
  #define IEC_LINE_OUT(line)     { (volatile uint32_t *) m_reg##line##write, m_bit##line##out, m_bit##line##out }
#elif defined(IEC_USE_LINE_DRIVERS)
  #define IEC_LINE_OUT(line)     { (volatile uint32_t *) m_reg##line##write, m_bit##line##out, 0 }
#else
  #define IEC_LINE_OUT(line)     { (volatile uint32_t *) m_reg##line##mode, m_bit##line, 0 }
#endif
  const IECProtocolApi api = {
    esp_rom_get_cpu_ticks_per_us(),
    IEC_LINE_IN(m_regATNread, m_bitATN),
    IEC_LINE_IN(m_regCLKread, m_bitCLK),
    IEC_LINE_IN(m_regDATAread, m_bitDATA),
    IEC_LINE_OUT(CLK), IEC_LINE_OUT(DATA),
    m_buffer, this, protocolResetIdle, protocolInterrupts, IWDT_FEED_TIME,
    protocolLastFile, protocolReadSector };

  IECProtocolFiles::running(file);
  ((IECProtocolRun) (uintptr_t) (IECRegion::address() + file->header.entry))(&api, param, cmd, cmdLen);
  interrupts();
  IECProtocolFiles::running(nullptr);

  m_region.load(IECImage::Standard);
  releaseLines();
  writePinCTRL(LOW);
  setATNInterruptEnabled(atnInterruptWasEnabled);

  // check whether ATN was asserted while the file held the bus
  if( !readPinATN() ) atnRequest();
  return nullptr;
}

#endif
