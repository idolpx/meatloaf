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
// -----------------------------------------------------------------------------
//
// N0SDOS F128 file read. The computer sends one request byte; the low seven
// bits select file NN.GA (two uppercase hex digits). The drive answers with
// 254-byte blocks:
//   - full block: header 0x00, then 254 bytes
//   - last partial block: header byte_count+2, then byte_count bytes
//   - end of file (empty file or exact multiple): header 0x01
//
// After a partial block the computer stops reading and returns to its loader;
// the drive must release the bus and wait for the next request, not send an
// unsolicited end marker.
//
// Receiving is fully handshaked, like the 1541 sender: the computer pulls one
// line low to present a bit (DATA low = 0, CLK low = 1), the drive
// acknowledges on the other line, the computer releases its line and the
// drive releases the acknowledge. Bits arrive most significant first.
//
// Sending follows the 1541 sender: four line states, 8 us apart, taken from
// the table below (bit 3 drives CLK low, bit 1 drives DATA low). The computer
// starts each byte by pulling DATA low after the drive raises CLK. When the
// computer has read enough it stops answering; the drive closes the file and
// waits for the next request.
// -----------------------------------------------------------------------------

#include "../IECBusHandlerInternal.h"

#if defined(IEC_FP_N0SDOS) && defined(IEC_IMPL_SOFTLOAD)

static const uint8_t s_n0sdosLineTable[16] =
{
  0x0F, 0x07, 0x0D, 0x05, 0x0B, 0x03, 0x09, 0x01,
  0x0E, 0x06, 0x0C, 0x04, 0x0A, 0x02, 0x08, 0x00
};

// Receive one byte, most significant bit first. Returns false when the
// computer asserts ATN or the board is reset, which ends the session.
bool RAMFUNC(IECBusHandler::receiveN0SDOSByte)(uint8_t &data)
{
  uint8_t value = 0;

  timer_init();
  timer_reset();
  timer_start();

  for(uint8_t i=0; i<8; i++)
    {
      bool bit;

      // wait for the computer to pull one line low: DATA low = 0, CLK low = 1
      while( true )
        {
          if( !readPinATN() || !isResetPinIdle() ) return false;
          bool clkLow  = !readPinCLK();
          bool dataLow = !readPinDATA();
          // Ignore a state where both lines are low at once (for example a
          // residual handshake edge) until exactly one line presents the bit.
          if( clkLow != dataLow ) { bit = clkLow; break; }
#ifdef ESP_PLATFORM
          if( !timer_less_than(IWDT_FEED_TIME) )
            { interrupts(); noInterrupts(); timer_reset(); }
#endif
        }

      value = (uint8_t)((value << 1) | (bit ? 1 : 0));

      // acknowledge on the line the computer did not use
      if( bit ) writePinDATA(LOW); else writePinCLK(LOW);
      delayMicrosecondsISafe(2);

      // wait for the computer to release its line
      if( bit )
        {
          while( true )
            {
              if( !readPinATN() || !isResetPinIdle() ) return false;
              if( readPinCLK() ) break;
#ifdef ESP_PLATFORM
              if( !timer_less_than(IWDT_FEED_TIME) )
                { interrupts(); noInterrupts(); timer_reset(); }
#endif
            }
        }
      else
        {
          while( true )
            {
              if( !readPinATN() || !isResetPinIdle() ) return false;
              if( readPinDATA() ) break;
#ifdef ESP_PLATFORM
              if( !timer_less_than(IWDT_FEED_TIME) )
                { interrupts(); noInterrupts(); timer_reset(); }
#endif
            }
        }

      // release the acknowledge
      writePinCLK(HIGH);
      writePinDATA(HIGH);
      delayMicrosecondsISafe(2);
    }

  data = value;
  return true;
}


bool RAMFUNC(IECBusHandler::transmitN0SDOSByte)(uint8_t value, bool detectRequest)
{
  uint8_t pLow  = s_n0sdosLineTable[value & 0x0F];
  uint8_t qLow  = (uint8_t)((pLow << 1) & 0x0F);
  uint8_t pHigh = s_n0sdosLineTable[(value >> 4) & 0x0F];
  uint8_t qHigh = (uint8_t)((pHigh << 1) & 0x0F);

  // The computer waits for CLK high in L5694. Hold it low while we get ready,
  // then release it and wait for the computer's DATA low start pulse. For an
  // EOF header the caller has already released CLK; do not pull it low again.
  writePinDATA(HIGH);
  if( !detectRequest )
    {
      writePinCLK(LOW);
      delayMicrosecondsISafe(10);
    }
  writePinCLK(HIGH);

  timer_init();
  timer_reset();
  timer_start();

  while( readPinDATA() )
    {
      if( !readPinATN() || !isResetPinIdle() ) return false;
      if( detectRequest && !readPinCLK() ) return false;
#ifdef ESP_PLATFORM
      if( !timer_less_than(IWDT_FEED_TIME) )
        { interrupts(); noInterrupts(); timer_reset(); }
#endif
    }

  // The 1541 writes the first state about 9 us after DATA goes low, then one
  // state every 8 us. bit3 of a table value is CLK, bit1 is DATA; a set bit
  // drives the line low.
  timer_reset();
  timer_start();
  if( detectRequest )
    {
      // An EOF start pulse is about 8 us long; a new request holds DATA low.
      timer_wait_until(8);
      if( !readPinDATA() ) return false;
    }

  timer_wait_until(9);
  writePinCLK(!(pLow & 0x08));
  writePinDATA(!(pLow & 0x02));

  timer_wait_until(17);
  writePinCLK(!(qLow & 0x08));
  writePinDATA(!(qLow & 0x02));

  timer_wait_until(25);
  writePinCLK(!(pHigh & 0x08));
  writePinDATA(!(pHigh & 0x02));

  timer_wait_until(33);
  writePinCLK(!(qHigh & 0x08));
  writePinDATA(!(qHigh & 0x02));

  // Idle state after a byte: CLK low, DATA high.
  timer_wait_until(43);
  writePinCLK(LOW);
  writePinDATA(HIGH);

  return true;
}


// Send one block header and payload. Returns false when the computer stops
// answering (it has read enough for this request) or aborts via ATN/reset.
bool RAMFUNC(IECBusHandler::sendN0SDOSBlock)(uint8_t header,
                            const uint8_t *payload, uint8_t count, bool *aborted)
{
  *aborted = false;

  if( !transmitN0SDOSByte(header) )
    {
      if( !readPinATN() || !isResetPinIdle() ) *aborted = true;
      return false;
    }

  for(uint8_t i=0; i<count; i++)
    {
      if( !readPinATN() || !isResetPinIdle() )
        {
          *aborted = true;
          return false;
        }
      if( !transmitN0SDOSByte(payload[i]) )
        {
          if( !readPinATN() || !isResetPinIdle() ) *aborted = true;
          return false;
        }
    }

  return true;
}


bool IECBusHandler::runN0SDOSLoader()
{
  bool atnInterruptWasEnabled = isATNInterruptEnabled();
  setATNInterruptEnabled(false);

  // Let the M-E command finish releasing the bus before looking for the
  // computer's L5720 start.
  writePinCLK(HIGH);
  writePinDATA(HIGH);
  delayMicrosecondsISafe(200);

  while( readPinATN() )
    {
      // The computer pulls a line low when it enters L5720, then waits for
      // both lines low. Pull both low briefly and release so it can send.
      while( readPinCLK() && readPinDATA() )
        {
          if( !readPinATN() || !isResetPinIdle() ) goto leave;
        }

      writePinCLK(LOW);
      writePinDATA(LOW);
      delayMicrosecondsISafe(25);
      writePinCLK(HIGH);
      writePinDATA(HIGH);

      // The computer starts the first request bit shortly after both lines
      // are released. Wait only a short settle time while both lines are
      // high; if a bit is already presented, receive it immediately.
      uint8_t settle = 0;
      while( readPinCLK() && readPinDATA() && settle<3 )
        {
          if( !readPinATN() || !isResetPinIdle() ) goto leave;
          delayMicrosecondsISafe(5);
          settle++;
        }

      uint8_t req;
      bool ok;
      noInterrupts();
      ok = receiveN0SDOSByte(req);
      interrupts();
      if( !ok ) break;

      // C64 waits for CLK high before starting a byte. Hold CLK low while
      // the file is opened and the first block is read so it cannot start
      // reading early.
      writePinCLK(LOW);
      writePinDATA(HIGH);

      char name[9];
      snprintf(name, sizeof(name), "%02X.GA*", req & 0x7F);

      // open the file on channel 0
      m_currentDevice->listen(0xF0);
      ok = true;
      for(uint8_t i=0; name[i] && ok; i++)
        {
          int8_t w;
          while( (w = m_currentDevice->canWrite())<0 )
            if( !isResetPinIdle() ) { ok = false; break; }

          if( ok && w>0 )
            m_currentDevice->write(name[i], name[i+1]==0);
          else
            ok = false;
        }
      m_currentDevice->unlisten();

      m_currentDevice->talk(0);
      m_inTask = false;
      uint8_t got = ok ? m_currentDevice->read(m_buffer, 254) : 0;
      m_inTask = true;

      // A missing file and an empty file both end the transfer with 0x01.
      if( got==0 )
        {
          bool eofSent;
          noInterrupts();
          eofSent = transmitN0SDOSByte(0x01, true);
          interrupts();
          if( eofSent )
            {
              writePinCLK(HIGH);
              writePinDATA(HIGH);
            }
          m_currentDevice->listen(0xE0);
          m_currentDevice->unlisten();
          if( !readPinATN() ) break;
          continue;
        }

      bool done = false;
      bool closed = false;
      while( !done )
        {
          uint8_t header;
          uint8_t count;

          if( got==254 )
            {
              header = 0x00;
              count = 254;
            }
          else
            {
              header = (uint8_t)(got + 2);
              count = got;
            }

          bool aborted;
          noInterrupts();
          ok = sendN0SDOSBlock(header, m_buffer, count, &aborted);
          interrupts();
          if( !ok )
            {
              // The computer has finished this request and moved on, or
              // aborted the session.
              if( aborted ) break;
              done = true;
              break;
            }

          if( got<254 )
            {
              // Release the computer at once, close the file while it
              // decompresses, then offer the 0x01 end header if it asks for
              // another block or return if it starts the next request.
              writePinCLK(HIGH);
              writePinDATA(HIGH);
              m_currentDevice->listen(0xE0);
              m_currentDevice->unlisten();
              closed = true;

              bool eofSent;
              noInterrupts();
              eofSent = transmitN0SDOSByte(0x01, true);
              interrupts();
              if( eofSent )
                {
                  writePinCLK(HIGH);
                  writePinDATA(HIGH);
                }
              done = true;
              break;
            }

          // A full block is always followed by a read; an exact multiple of
          // 254 gives got==0, which sends the 0x01 end marker.
          m_currentDevice->talk(0);
          m_inTask = false;
          got = m_currentDevice->read(m_buffer, 254);
          m_inTask = true;

          if( got==0 )
            {
              writePinCLK(HIGH);
              writePinDATA(HIGH);
              m_currentDevice->listen(0xE0);
              m_currentDevice->unlisten();
              closed = true;
              bool eofSent;
              noInterrupts();
              eofSent = transmitN0SDOSByte(0x01, true);
              interrupts();
              if( eofSent )
                {
                  writePinCLK(HIGH);
                  writePinDATA(HIGH);
                }
              done = true;
            }
        }

      // close the file -- N0SDOS sends no CLOSE of its own
      if( !closed )
        {
          m_currentDevice->listen(0xE0);
          m_currentDevice->unlisten();
        }

      if( !readPinATN() ) break;
    }

leave:
  writePinCLK(HIGH);
  writePinDATA(HIGH);
  setATNInterruptEnabled(atnInterruptWasEnabled);

  if( !readPinATN() ) atnRequest();

  return true;
}

#endif
