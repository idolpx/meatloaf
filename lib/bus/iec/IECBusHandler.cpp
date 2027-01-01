// -----------------------------------------------------------------------------
// Copyright (C) 2023 David Hansel
//
// This implementation is based on the code used in the VICE emulator.
// The corresponding code in VICE (src/serial/serial-iec-device.c) was 
// contributed to VICE by me in 2003.
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 3 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program; if not, write to the Free Software Foundation,
// Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301  USA
// -----------------------------------------------------------------------------

#define IEC_BUSHANDLER_DEFINE_GLOBALS
#include "IECBusHandlerInternal.h"
#include "IECSrqTx.h"
#include "iec_protocol_files.h"

#if defined(ARDUINO)
#include <Arduino.h>
#elif defined(ESP_PLATFORM)
#include "../../../include/esp-idf-arduino.h"
#endif

#ifndef ESP_IDF_VERSION_VAL
#define ESP_IDF_VERSION_VAL(x,y,z) 0
#endif

#ifndef NOT_AN_INTERRUPT
#define NOT_AN_INTERRUPT -1
#endif

#ifndef INTERRUPT_FCN_ARG
#define INTERRUPT_FCN_ARG
#endif

#if IEC_MAX_DEVICES>30
#error "Maximum allowed number of devices is 30"
#endif


// delayMicroseconds on some platforms does not work if called when interrupts are disabled
// => this version does work on all supported platforms
void RAMFUNC(delayMicrosecondsISafe)(uint16_t t)
{
#if defined(ARDUINO_ARCH_RP2040)
  // For unknown reasons, using the code in the #else branch on RP2040 can sometimes cause
  // delays to be much longer than intended. This is observed when called from parallelBusHandshakeTransmit()
  // while saving files, causing corruption of the saved data (due to missed bytes).
  // Using "busy_wait_at_least_cycles" avoids those cases.
  busy_wait_at_least_cycles((clock_get_hz(clk_sys)/1000000) * t);
#else
  timer_init();
  timer_reset();
  timer_start();
  while( t>125 ) { timer_wait_until(125); timer_reset(); t -= 125; }
  timer_wait_until(t);
  timer_stop();
#endif
}


// -----------------------------------------------------------------------------------------



IECBusHandler *IECBusHandler::s_bushandler = NULL;


void RAMFUNC(IECBusHandler::writePinCTRL)(bool v)
{
  if( m_pinCTRL!=0xFF )
    digitalWrite(m_pinCTRL, v);
}



// RAMFUNC, with waitPinDATA/waitPinCLK: the byte routines call these inside
// their timed windows with interrupts off. From flash, a cache stall held the
// host 263us after a listener's "ready", past the 200us EOI timeout, and the
// TALK byte went out as 0x40 with EOI (2 MHz capture 2026-12-15).
#if defined(ESP_PLATFORM) && !defined(IEC_SPLIT_LINES)
// Out-of-line RAMFUNC so the pin reads and the debounce exist in one IRAM copy
// instead of at every fast-loader call site. On ESP32 the unbuffered RESET
// and ATN pins pick up short low glitches from CLK/DATA switching, so require
// RESET to stay low for IEC_RESET_FILTER_US and ATN for IEC_ATN_FILTER_US
// before calling them asserted. Split-line boards have buffered inputs and
// use the inline raw reads in IECBusHandlerInternal.h instead.
//
// The debounce timestamps come from the CPU cycle counter, not micros().
// fastWaitATN() calls these functions from its poll loop with interrupts off,
// and on ESP32 micros() (esp_timer_get_time()) calls into flash and can take
// far longer than the 18-cycle bit-pair window. One glitch-triggered micros()
// call made the drive miss an ATN edge and fall out of step with the block
// transfer; at the end of the block its closing wait then had no edge left
// to acknowledge, so the computer's poll loop saw busy forever.
bool RAMFUNC(IECBusHandler::isResetPinIdle)()
{
  if( readPinRESET() )
    {
      m_resetLowActive = false;
      return true;
    }
  if( !m_resetLowActive )
    {
      m_resetLowActive = true;
      m_resetLowStart = esp_cpu_get_cycle_count();
      return true;
    }
  return (uint32_t)(esp_cpu_get_cycle_count() - m_resetLowStart)
         < (uint32_t)IEC_RESET_FILTER_US * 2UL * timer_cycles_per_us_div2;
}


// Non-blocking, because callers poll CLK for a start pulse that can be only
// ~9 us long: waiting here for the debounce would miss it and shift every
// following byte by one. A real ATN assertion stays low for the rest of the
// transaction, so a low shorter than IEC_ATN_FILTER_US is treated as idle.
bool RAMFUNC(IECBusHandler::isATNIdleFiltered)()
{
  if( readPinATN() )
    {
      m_atnLowActive = false;
      return true;
    }
  if( !m_atnLowActive )
    {
      m_atnLowActive = true;
      m_atnLowStart = esp_cpu_get_cycle_count();
      return true;
    }
  return (uint32_t)(esp_cpu_get_cycle_count() - m_atnLowStart)
         < (uint32_t)IEC_ATN_FILTER_US * 2UL * timer_cycles_per_us_div2;
}
#endif


bool RAMFUNC(IECBusHandler::waitTimeout)(uint16_t timeout, uint8_t cond)
{
  // This function may be called in code where interrupts are disabled.
  // Calling micros() when interrupts are disabled does not work on all
  // platforms, some return incorrect values, others may re-enable interrupts
  // So we use our high-precision timer. However, on some platforms that timer
  // can only count up to 127 microseconds so we have to go in small increments.

  // the loop below counts timeout down; keep what was asked for "iec state"
  const uint16_t wanted = timeout;

  timer_init();
  timer_reset();
  timer_start();
  while( true )
    {
      switch( cond )
        {
        case TC_DATA_LOW:
          if( readPinDATA() == LOW  ) return true;
          break;

        case TC_DATA_HIGH:
          if( readPinDATA() == HIGH ) return true;
          break;

        case TC_CLK_LOW:
          if( readPinCLK()  == LOW  ) return true;
          break;

        case TC_CLK_HIGH:
          if( readPinCLK()  == HIGH ) return true;
          break;

        case TC_SRQ_LOW:
          if( readPinSRQ()  == LOW  ) return true;
          break;

        case TC_SRQ_HIGH:
          if( readPinSRQ()  == HIGH ) return true;
          break;

        case TC_RESET_LOW:
          if( readPinRESET()== LOW  ) return true;
          break;

        case TC_RESET_HIGH:
          if( readPinRESET()== HIGH ) return true;
          break;
        }

      if( ((m_flags & P_ATN)!=0) == readPinATN() )
        {
          // ATN changed state => abort with FALSE
          return false;
        }
      else if( timeout<100 )
        {
          if( !timer_less_than(timeout) )
            {
              // timeout has expired => if there was no condition to wait for
              // then return TRUE, otherwise return FALSE (because the condition was not met)
              // for "iec state": a wait that expired on a condition
              if( cond!=TC_NONE )
                {
                  m_dbgTimeouts++;
                  m_dbgLastWaitCond = cond;
                  m_dbgLastWaitWanted = wanted;
                }
              return cond==TC_NONE;
            }
        }
      else if( !timer_less_than(100) )
        {
          // subtracting from the timout value like below is not 100% precise (we may wait
          // a few microseconds too long because the timer may already have counter further)
          // but this function is not meant for SUPER timing-critical code so that's ok.
          timer_reset();
          timeout -= 100;
        }
    }
}


// timeoutMs 0 waits without a timeout (the historic behavior).
bool IECBusHandler::waitPinATN(bool state, uint32_t timeoutMs)
{
  uint32_t start = timeoutMs ? micros() : 0;
  uint32_t timeoutUs = timeoutMs * 1000;
#ifdef ESP_PLATFORM
  // waiting indefinitely with interrupts disabled on ESP32 is bad because
  // the interrupt WDT will reboot the system if we wait too long
  // => if interrupts are disabled then briefly enable them before the timeout to "feed" the WDT
  uint64_t t = esp_timer_get_time();
  while( readPinATN()!=state )
    {
      if( timeoutUs!=0 && (uint32_t)(micros()-start) > timeoutUs ) return false;
      if( !haveInterrupts && (esp_timer_get_time()-t)>IWDT_FEED_TIME )
        {
          interrupts(); noInterrupts();
          t = esp_timer_get_time();
        }
    }
#else
  while( readPinATN()!=state )
    {
      if( timeoutUs!=0 && (uint32_t)(micros()-start) > timeoutUs ) return false;
    }
#endif
  return true;
}


bool RAMFUNC(IECBusHandler::waitPinDATA)(bool state, uint16_t timeout)
{
  // (if timeout is not given it defaults to 1000us)
  // if ATN changes (i.e. our internal ATN state no longer matches the ATN signal line)
  // or the timeout is met then exit with error condition
  if( timeout==0 )
    {
#ifdef ESP_PLATFORM
      // waiting indefinitely with interrupts disabled on ESP32 is bad because
      // the interrupt WDT will reboot the system if we wait too long
      // => if interrupts are disabled then briefly enable them before the timeout to "feed" the WDT
      uint64_t t = esp_timer_get_time();
      while( readPinDATA()!=state )
        {
          if( ((m_flags & P_ATN)!=0) == readPinATN() )
            return false;
          else if( !haveInterrupts && (esp_timer_get_time()-t)>IWDT_FEED_TIME )
            {
              interrupts(); noInterrupts();
              t = esp_timer_get_time();
            }
        }
#else
      // timeout is 0 (no timeout)
      while( readPinDATA()!=state )
        if( ((m_flags & P_ATN)!=0) == readPinATN() )
          return false;
#endif
    }
  else
    {
      // if waitTimeout for the given condition fails then exit
      if( !waitTimeout(timeout, state ? TC_DATA_HIGH : TC_DATA_LOW) ) return false;
    }

  // In host mode we drive ATN ourselves, so DATA LOW is an answer from a
  // device, not a level left by another device. The wait above already saw
  // the level, so there is nothing more to check.
  if( m_gate.hostIsIn() ) return true;

  // DATA LOW can only be properly detected if ATN went HIGH->LOW
  // (m_flags&ATN)==0 and readPinATN()==0)
  // since other devices may have pulled DATA LOW
  return state || (m_flags & P_ATN) || readPinATN();
}


bool RAMFUNC(IECBusHandler::waitPinCLK)(bool state, uint16_t timeout)
{
  // (if timeout is not given it defaults to 1000us)
  // if ATN changes (i.e. our internal ATN state no longer matches the ATN signal line)
  // or the timeout is met then exit with error condition
  if( timeout==0 )
    {
#ifdef ESP_PLATFORM
      // waiting indefinitely with interrupts disabled on ESP32 is bad because
      // the interrupt WDT will reboot the system if we wait too long
      // => if interrupts are disabled then briefly enable them before the timeout to "feed" the WDT
      uint64_t t = esp_timer_get_time();
      while( readPinCLK()!=state )
        {
          if( ((m_flags & P_ATN)!=0) == readPinATN() )
            return false;
          else if( !haveInterrupts && (esp_timer_get_time()-t)>IWDT_FEED_TIME )
            {
              interrupts(); noInterrupts();
              t = esp_timer_get_time();
            }
        }
#else
      // timeout is 0 (no timeout)
      while( readPinCLK()!=state )
        if( ((m_flags & P_ATN)!=0) == readPinATN() )
          return false;
#endif
    }
  else
    {
      // if waitTimeout for the given condition fails then exit
      if( !waitTimeout(timeout, state ? TC_CLK_HIGH : TC_CLK_LOW) ) return false;
    }
  
  return true;
}


// -----------------------------------------------------------------------------
// line control for ATN, SRQ and RESET
//
// ATN is an input while we are a device: only the bus master drives it, so
// writePinATN() is used by the host mode code below and by nothing else.
// SRQ and RESET are optional on many boards (pin 0xFF).
// -----------------------------------------------------------------------------

// Not RAMFUNC: only host mode calls this, and its fast register path is well
// inside the host's ~32 us turn-around window even with a flash cache miss.
// Keeping it in flash saves 134 bytes of IRAM on the original ESP32.
void IECBusHandler::writePinATN(bool v)
{
#ifdef IEC_SPLIT_ATN
  if( m_pinATNout==0xFF ) return;
#if defined(IEC_USE_INVERTED_LINE_DRIVERS)
  digitalWrite(m_pinATNout, v ? LOW : HIGH);
#else
  digitalWrite(m_pinATNout, v ? HIGH : LOW);
#endif
#else
  if( m_pinATN==0xFF ) return;
  // open collector: released = INPUT, asserted = OUTPUT driving LOW.
  // pinMode()/digitalWrite() here measured 130 us per call on lolin-d32-pro
  // (gpio_config()). A 1541 pulls CLK low ~32 us after the host releases ATN
  // on a TALK turn-around and lets go again ~80 us later, so the host missed
  // the whole pulse, waited out its 1 s turn-around timeout and left the drive
  // holding CLK (capture 2026-12-14, docs/iec-host.md section 8).
#ifdef IOREG_TYPE
  if( v )
    pinModeFastExt(m_pinATN, m_regATNmode, m_bitATN, INPUT)
  else
    {
      digitalWriteFastExt(m_pinATN, m_regATNwrite, m_bitATN, LOW);
      pinModeFastExt(m_pinATN, m_regATNmode, m_bitATN, OUTPUT);
    }
#else
  digitalWrite(m_pinATN, v ? HIGH : LOW);
  if( v ) { pinMode(m_pinATN, INPUT); } else { pinMode(m_pinATN, OUTPUT); }
#endif
#endif
  // m_flags records whether ATN is ours. waitPin* compare it with the line to
  // tell a change on the bus from our own assertion.
  if( v ) m_flags &= ~P_ATN; else m_flags |= P_ATN;
}


void IECBusHandler::writePinSRQ(bool v)
{
#ifdef IEC_SPLIT_SRQ
  const uint8_t pin = m_pinSRQout;
#else
  const uint8_t pin = m_pinSRQ;
#endif
  if( pin==0xFF ) return;
#if !defined(IEC_USE_SRQ_LINE_DRIVER)
  // open collector: drive LOW, or let the line float
  digitalWrite(pin, LOW);
  if( v ) { pinMode(pin, INPUT); } else { pinMode(pin, OUTPUT); }
#elif defined(IEC_USE_INVERTED_LINE_DRIVERS)
  digitalWrite(pin, v ? LOW : HIGH);
#else
  digitalWrite(pin, v ? HIGH : LOW);
#endif
}


// Some boards wire RESET to an input-only pin (lolin-d32-pro: GPIO34), so the
// line can be read but never driven. Writing such a pin does nothing at all,
// and pinMode() on it changes nothing either. The write is skipped and false
// goes back, so a caller does not believe it pulled RESET.
bool IECBusHandler::writePinRESET(bool v)
{
#ifdef IEC_SPLIT_RESET
  if( m_pinRESETout==0xFF ) return false;
#ifdef GPIO_IS_VALID_OUTPUT_GPIO
  if( !GPIO_IS_VALID_OUTPUT_GPIO((gpio_num_t)m_pinRESETout) ) return false;
#endif
#if defined(IEC_USE_INVERTED_LINE_DRIVERS)
  digitalWrite(m_pinRESETout, v ? LOW : HIGH);
#else
  digitalWrite(m_pinRESETout, v ? HIGH : LOW);
#endif
#else
  if( m_pinRESET==0xFF ) return false;
#ifdef GPIO_IS_VALID_OUTPUT_GPIO
  if( !GPIO_IS_VALID_OUTPUT_GPIO((gpio_num_t)m_pinRESET) ) return false;
#endif
  digitalWrite(m_pinRESET, v ? HIGH : LOW);
  if( v ) { pinMode(m_pinRESET, INPUT); } else { pinMode(m_pinRESET, OUTPUT); }
#endif
  return true;
}


bool IECBusHandler::waitPinSRQ(bool state, uint16_t timeout)
{
  if( m_pinSRQ==0xFF ) return state;   // nothing on the line to wait for
  return waitTimeout(timeout, state ? TC_SRQ_HIGH : TC_SRQ_LOW);
}


bool IECBusHandler::waitPinRESET(bool state, uint16_t timeout)
{
  if( m_pinRESET==0xFF ) return state;
  return waitTimeout(timeout, state ? TC_RESET_HIGH : TC_RESET_LOW);
}


// -----------------------------------------------------------------------------
// host mode: this board is the bus master
//
// beginATNSequenceHost/endATNSequenceHost take and release ATN, and
// transmitIECByteHost/receiveIECByteHost move one byte. They are the mirror of
// receiveIECByteATN/transmitIECByte: there the device reads the lines the
// computer drives, here we drive the lines a device reads.
// -----------------------------------------------------------------------------

void IECBusHandler::fail(const char *why)
{
  m_lastError  = why;
  m_lastLevels = (readPinATN()  ? 0 : 1)
               | (readPinCLK()  ? 0 : 2)
               | (readPinDATA() ? 0 : 4);
}


bool IECBusHandler::beginATNSequenceHost()
{
#ifdef IEC_SPLIT_ATN
  if( m_pinATNout==0xFF )
    {
      fail("this board cannot drive ATN");
      return false;
    }
#endif

  m_jiffyDetected = false;

  // Release DATA, but leave CLK as it is: after a byte we sent, CLK is LOW and
  // must stay LOW until ATN, as the C64 KERNAL keeps it. Releasing it first
  // tells a listener "talker ready": a 1541 then releases DATA and starts its
  // EOI timer, ATN arrives in the middle of that, and the drive never answered
  // the UNLISTEN after OPEN 2,"#" (capture 2026-12-14).
  writePinDATA(true);
  delayMicrosecondsISafe(50);

  // ATN LOW means another master is using the bus. CLK LOW alone does not: a
  // C64 holds CLK low from reset and a talker we addressed holds it low between
  // its bytes. IECHost checks CLK once, when the bus must be idle.
  if( !readPinATN() )
    {
      fail("another bus master holds ATN low");
      return false;
    }

  uint32_t t0 = micros();
  writePinATN(false);

  // Tbb (>=20us) between ATN falling and the first CLK transition. VICE's
  // device model ignores the first 100us after ATN falls (serial-iec-device.c
  // P_PRE0), and that window is met without a wait here: the first CLK RISING
  // edge comes after the acknowledge and the 80us between-bytes wait, well past
  // 100us. Measured 2026-12-13 on the same 28-transfer series: 100us here gave
  // 1 failure in 84 transfers, 10us 0 in 56. That failure was not this wait:
  // it came from the receive hand-over, which used to set DATA low and CLK high
  // only after ATN was released (see IECHost::readFileToPsram()). With that
  // rewritten, 100us gave 0 failures in 28 transfers and so did 10us, so the
  // extra 90us per ATN sequence is not spent.
  delayMicrosecondsISafe(10);

  // the controller is the sender now, so it pulls CLK ("data not valid")
  writePinCLK(false);

  if( !waitPinDATA(LOW, 1000) )
    {
      fail("no device pulled DATA low after ATN");
      endATNSequenceHost();
      writePinCLK(true);
      return false;
    }
  m_atnAckUs = (uint32_t)(micros()-t0);

  // Hold CLK low for 1ms after ATN before the first byte, as the C64 KERNAL
  // does (W1MS in LIST1). A listener that just acknowledged a byte still holds
  // DATA, so the wait above returns at once; releasing CLK then (measured: 8us
  // after pulling it) is shorter than the 1541's ATN interrupt latency, its ATN
  // handler misses the CLK-low pulse and waits for one forever while holding
  // DATA. Seen 2026-12-14 as the UNLISTEN after OPEN 2,"#" hanging for 1s.
  uint32_t held = (uint32_t)(micros()-t0);
  if( held<1000 ) delayMicrosecondsISafe(1000-held);
  return true;
}


// A device that was left in the middle of a hand-over holds CLK after the
// master gives up, and every later scan then refuses with "bus is not idle".
// The 1541 re-enters its serial code at $E85B whenever it sees ATN go low: it
// clears its flags, initialises the stack and pulls CLK low. So one ATN pulse
// puts such a device back in its wait loop. ATN is checked first, so a C64
// that owns the bus is never disturbed.
void IECBusHandler::clearBusHold()
{
  if( !readPinATN() ) return;

  writePinCLK(true);
  writePinDATA(true);
  writePinATN(false);
  delayMicrosecondsISafe(150);
  writePinATN(true);
  delayMicrosecondsISafe(250);
}


void IECBusHandler::endATNSequenceHost()
{
  writePinATN(true);
  // Tbb: >=20us before the first CLK transition. It stays short on purpose: a
  // talker that was addressed waits for the receiver's DATA low only briefly
  // after ATN rises. Measured 2026-12-13: at 100us here every `iec load` and
  // `iec dir` stopped at 0 bytes with "talker never released CLK".
  delayMicrosecondsISafe(20);
}


// Release ATN and hand the bus to the new talker in one step: DATA LOW says the
// receiver is ready and CLK HIGH gives the line back to the talker, which then
// answers by pulling CLK low.
// Things that a logic analyzer capture on 2026-12-12 settles:
//  - DATA must stay LOW here. With DATA released the measured 1541 never
//    answers with CLK low (40 of 40 scans failed), with DATA low it does.
//  - the drive must see this hand-over on time: at ~100us the drive held CLK
//    low, waited for DATA to be released and the scan stopped for a second.
//    delayMicrosecondsISafe() was that late here once.
// The 1541 DOS 2.6 ROM (serial bus code at $E8D7) tells the order:
//  - as talker it drives DATA low and releases CLK at once ($E8F1, $E8F4),
//    then pulls CLK low again ($E91F),
//  - it then waits for the receiver: DATA low at $E923, DATA released at
//    $E941, CLK held by the receiver until $E94B, DATA pulled low again at
//    $E94E before the first bit.
//  So DATA LOW must be on the bus before the drive samples it, and the only
//  thing that has to follow ATN by a fixed time (Tbb, 20us) is the CLK
//  transition. DATA is therefore set while ATN is still low, where the drive
//  ignores it ($E87B reads ATN and CLK only).
// A capture on 2026-12-12 shows that a hand-over later than ~100us leaves the
// drive waiting with CLK low for a second, so the delay is measured: see
// handLastUs() and `iec state`.
// The 1541 DOS 2.6 ROM (serial bus code at $E8D7) tells the order:
//  - as talker it drives DATA low and releases CLK at once ($E8F1, $E8F4),
//    then pulls CLK low again ($E91F),
//  - it then waits for the receiver: DATA low at $E923, DATA released at
//    $E941, CLK held by the receiver until $E94B, DATA pulled low again at
//    $E94E before the first bit.
// Two things go wrong when the receiver is late:
//  - DATA not low at $E923 makes the drive wait for the wrong level,
//  - CLK released after $E91F is invisible: both sides pull CLK low, so the
//    receiver never sees the low that says "the drive is the talker". A
//    capture on 2026-12-12 shows exactly that: delayMicrosecondsISafe(20) here
//    measured 120-160us when Wi-Fi interrupts hit, the CLK low was hidden, and
//    every later scan failed with "bus is not idle (CLK held low)".
// So both lines are set while ATN is still low, where the drive ignores them
// ($E87B reads ATN and CLK only), and only ATN moves inside the timed part.
// The first standard byte after a turn-around waits until this long after the
// ATN release (see receiveIECByteHost()).
#define IEC_HOST_FIRST_BYTE_US 700

bool IEC_IMAGE_CODE(host, IECBusHandler::endATNSequenceReceiveHost)(uint16_t waitTalkerUs)
{
  writePinDATA(false);          // receiver ready
  writePinCLK(true);            // give CLK back, before ATN goes high

  // the probe reads the CPU cycle counter, not micros(): a micros() call in
  // this spot measured 120-130us by itself and hid what it was measuring
  noInterrupts();
#ifdef ESP_PLATFORM
  esp_cpu_cycle_count_t c0 = esp_cpu_get_cycle_count();
  // writePinATN() is in flash to save IRAM; this RAMFUNC turn-around must not
  // call flash code, so release ATN with the same register path inline.
#ifdef IEC_SPLIT_ATN
  if( m_pinATNout!=0xFF )
#if defined(IEC_USE_INVERTED_LINE_DRIVERS)
    digitalWrite(m_pinATNout, LOW);
#else
    digitalWrite(m_pinATNout, HIGH);
#endif
#else
  if( m_pinATN!=0xFF )
#ifdef IOREG_TYPE
    pinModeFastExt(m_pinATN, m_regATNmode, m_bitATN, INPUT);
#else
    digitalWrite(m_pinATN, HIGH);
#endif
#endif
  esp_cpu_cycle_count_t c1 = esp_cpu_get_cycle_count();
#else
  uint32_t c0 = micros();
  writePinATN(true);
  uint32_t c1 = micros();
#endif
  // A standard talker answers by pulling CLK low ~39 us after ATN goes high,
  // and when it has data ready it lets go again 80 us later. Waiting for that
  // with interrupts on missed the pulse whenever a task switch or Wi-Fi
  // interrupt landed in it: the host then waited out its 1 s timeout and the
  // status read after a U2 was lost (capture 2026-12-15, block 591 of an
  // `iec write`). So the first 1 ms of the wait stays in this critical section.
  bool turned = waitTalkerUs != 0 && waitPinCLK(LOW, waitTalkerUs);
  interrupts();
  m_atnReleaseStamp = (uint32_t)c1;
  m_atnReleaseGuard = true;

#ifdef ESP_PLATFORM
  uint32_t ticks = esp_rom_get_cpu_ticks_per_us();
  uint32_t us = ticks ? (uint32_t)((c1 - c0) / ticks) : 0;
#else
  uint32_t us = c1 - c0;
#endif
  m_handDelayUs = us;           // just the ATN write now
  m_handLastUs  = us;
  if( m_handLastUs > m_handMaxUs ) m_handMaxUs = m_handLastUs;
  m_handCount++;
  if( m_handLastUs > 60 ) m_handSlow++;
  return turned;
}


// send one byte as the bus master. This is the sender side of
// receiveIECByteATN(), which a real C64 drives successfully:
//   1. release CLK = "ready to send"; wait for every listener to release DATA
//      = "ready for data"
//   2. hold CLK released past 200us to signal EOI; the listener answers with a
//      DATA LOW pulse of 80us
//   3. for a normal byte wait the "between bytes time" (>=100us, <200us)
//   4. pull CLK = "data not valid", then 8 bits LSB first: the bit is placed
//      while CLK is LOW and released CLK makes it valid
//   5. release DATA; the listeners pull DATA LOW to say the byte was taken
// A standard byte whose CLK goes low later than this after the listener
// released DATA may have been read as EOI (see transmitIECByteHost()).
#define IEC_HOST_STD_LATE_US 150

bool IEC_IMAGE_CODE(host, IECBusHandler::transmitIECByteHost)(uint8_t data, bool eoi, bool detectJiffy)
{
  // step 1: a receiver may hold DATA up to 1ms after the previous byte, and a
  // 1541 that has just been told to TALK takes longer than that to release it.
  // After an OPEN the drive searches the whole disk first and holds DATA low
  // for that time, so poll in 5ms steps the way the KERNAL does with no
  // timeout at all: 200 steps is 1s, which only a dead device ever reaches.
  //
  // The poll runs with interrupts OFF, in 1ms slices, so that seeing DATA high
  // and pulling CLK low (step 3/4) happen in one critical section. The
  // listener starts its EOI timer the moment it releases DATA: a task switch
  // between the poll and noInterrupts() delayed CLK by 421us in a dump capture
  // (2026-12-14), the drive took "U1 2 0 " as a complete command ending in EOI
  // and the block read that followed returned 1 byte.
  //
  // The slices are 500ms, not 1ms. After a U1/U2 the drive holds DATA for
  // 425-436ms (measured 2026-12-15) and with 1ms slices the moment it let go
  // could land in one of the ~430 interrupt-enabled gaps: one gap in a few
  // hundred thousand was stretched to ~800us (by a cross-core call or a cache
  // stall), the host pulled CLK 790us after DATA rose, the drive had timed out
  // to EOI, and the TALK of the status read after a U2 went out garbled. The
  // C64 waits here with SEI for the same reason. A slice is the interrupt
  // watchdog feed time (500ms with the usual 800ms watchdog); interrupts run
  // between slices, 1s in all.
#ifdef IWDT_FEED_TIME
  const uint16_t sliceMs = (uint16_t)(IWDT_FEED_TIME / 1000);
#else
  const uint16_t sliceMs = 500;
#endif
  //
  // Even with interrupts off the host can stall: a 244us gap between the
  // listener releasing DATA and CLK going low was captured on 2026-12-15
  // (`iec write` to a 1571, block 46/17), and the drive took the byte as EOI.
  // noInterrupts() does not mask the level 4/5 interrupts behind that. The
  // poll remembers the last time it saw DATA low, so a byte that starts too
  // late is counted (stdTxLate) and the caller can send it again.
#ifdef ESP_PLATFORM
  const uint32_t tpu = esp_rom_get_cpu_ticks_per_us();
#define IEC_HOST_NOW() ((uint32_t)esp_cpu_get_cycle_count())
#else
  const uint32_t tpu = 1;
#define IEC_HOST_NOW() ((uint32_t)micros())
#endif
  const uint32_t sliceTicks = (uint32_t)sliceMs * 1000UL * tpu;
  writePinCLK(true);
  bool ready = false;
  uint32_t lastLow = IEC_HOST_NOW();
  for( uint16_t done=0; done<1000 && !ready; done+=sliceMs )
    {
      noInterrupts();
      uint32_t start = IEC_HOST_NOW();
      for(;;)
        {
          uint32_t now = IEC_HOST_NOW();
          if( readPinDATA() ) { ready = true; break; }
          lastLow = now;
          if( (now - start) >= sliceTicks ) break;
        }
      if( !ready ) interrupts();
    }

  if( !ready )
    {
      fail("listener did not release DATA before the byte");
      return false;
    }

  // From here on the byte is pure timing, with interrupts still off: an
  // interrupt longer than the 60us bit window would be read as the previous
  // bit. The device side runs its bit loops with interrupts off too.

  if( eoi )
    {
      // step 2: DATA must go high, then low (the listener's 80us EOI
      // acknowledge), then high again. This is ISR02/ISR03 in the KERNAL.
      if( !waitPinDATA(LOW, 1000) ) { interrupts(); fail("listener did not acknowledge EOI"); return false; }
      if( !waitPinDATA(HIGH, 1000) ) { interrupts(); fail("listener held DATA low after the EOI acknowledge"); return false; }
    }

  else
    {
      // step 3: between bytes time. VICE's sender waits 80us here
      // (serial-iec-device.c, P_PRE1) before it releases CLK for the next byte,
      // so 80us is what a listener expects. With the 100us end-of-byte wait the
      // next byte starts 180us after the acknowledge, still under the 200us a
      // listener allows before it reads the byte as EOI.
      if( !waitTimeout(80) ) { interrupts(); fail("ATN changed before the byte"); return false; }
    }

  // step 4
  uint32_t startGap = (IEC_HOST_NOW() - lastLow) / (tpu ? tpu : 1);
  writePinCLK(false);
#undef IEC_HOST_NOW
  // 80us is the normal gap; a listener reads 200us as EOI. Bytes under ATN
  // are not counted: a listener never takes those as EOI.
  if( !eoi && startGap > IEC_HOST_STD_LATE_US && readPinATN() ) m_jiffyStats.stdTxLate++;
  if( !waitTimeout(60) ) { interrupts(); fail("ATN changed before the first bit"); return false; }

  for(uint8_t i=0; i<8; i++)
    {
      bool bitValue = (data & 1)!=0;
      writePinDATA(bitValue);        // bit placed while CLK is LOW
      data >>= 1;

      // JiffyDOS detection: the host holds CLK past the bit, releases DATA,
      // and a Jiffy device answers by pulling DATA LOW. It stays before the
      // LAST bit (index 7): moving it one bit earlier was measured on
      // 2026-12-14 and the Jiffy read then returned 63 garbage bytes and 0
      // after that.
      //
      // Reference from a C64 Ultimate running the same status read as a BASIC
      // program (/tmp/ml_c64u_status2.raw, TALK span 5662us, data phase in
      // 10-11us Jiffy cells): DATA driven low 2441, released 2537, the drive
      // pulls it low 2630 and releases it 93us later, CLK high 2652, and a
      // 1186us CLK-low hold before the last bit at 3869. Ours (/tmp/ml_d2.raw,
      // TALK span 4004us) releases at the same +96 but sees LOW again after
      // 1us, then no long hold. The 1us is our own edge, so the answer wait
      // skips the first 60us and then waits for a real edge.
      if( detectJiffy && (i==7) )
        {
          writePinDATA(true);          // release DATA so only the device can pull it low
          m_jiffyDetected = waitTimeout(60) && waitPinDATA(LOW, 1000);
          m_jiffyAnswered = m_jiffyDetected;   // keep it: ATN clearing loses it
          if( m_jiffyDetected && !waitPinDATA(HIGH, 1000) )
            {
              interrupts();
              fail("device held DATA low after answering Jiffy");
              return false;
            }

          // Hold CLK LOW about 115us after the answer, before bit 7. The
          // C64 Ultimate capture /tmp/ml_c64u_status2.raw shows the drive's
          // answer ending at 2537us and the last bit starting at 2652us. The
          // older 1186us figure was the gap to the NEXT byte, not this one.
          // Do it only when the drive answered; a standard drive has no
          // answer to follow.
          if( m_jiffyDetected && !waitTimeout(115) )
            {
              interrupts();
              fail("ATN changed after the JiffyDOS answer");
              return false;
            }

          // bit 7 still goes out as a normal bit, after the detection
          writePinDATA(bitValue);
        }

      // (no std::string here: a heap allocation per bit with interrupts off)
      if( !waitTimeout(60) ) { interrupts(); fail("ATN changed during the byte"); return false; }
      writePinCLK(true);             // CLK released = data valid
      if( !waitTimeout(60) ) { interrupts(); fail("ATN changed during the byte"); return false; }
      writePinCLK(false);            // CLK LOW = data not valid
    }

  // step 5
  // interrupts stay off through the acknowledge and the between-bytes wait: an
  // interrupt here delays the ATN release by up to a millisecond, and a drive
  // that is still waiting for the next command byte then misses the turn-around
  writePinDATA(true);
  bool acked = waitPinDATA(LOW, 1000);

  // between bytes time: the next byte (or the ATN release) starts at least
  // 100us after the listeners said they are busy
  bool gapOk = acked && waitTimeout(100);
  interrupts();

  if( !acked )
    {
      fail("listener did not acknowledge the byte");
      return false;
    }

  if( !gapOk ) { fail("ATN changed between bytes"); return false; }

  return true;
}


// receive one byte as the bus master. This is the receiver side of
// transmitIECByte():
//   1. wait for the talker to release CLK = "ready to send"
//   2. release DATA = "ready for data"
//   3. the talker pulls CLK within 256us, otherwise this is the last byte (EOI)
//      and we pull DATA for 60us to acknowledge it
//   4. 8 bits LSB first: a bit is valid while CLK is released
//   5. pull DATA = "busy, data accepted"
bool IEC_IMAGE_CODE(host, IECBusHandler::receiveIECByteHost)(uint8_t &data, bool &eoi)
{
  eoi = false;

  // step 1: the talker releases CLK when it has the byte ready. A 1541 needs
  // tens of milliseconds to fetch a sector, so poll in 5ms steps instead of
  // giving up after one: the KERNAL waits here with no timeout at all (ACPTR,
  // ACP00A). 200 steps is 1s, which only a dead device ever reaches.
  bool clkHigh = false;
  for( uint8_t i=0; i<200 && !clkHigh; i++ )
    clkHigh = waitPinCLK(HIGH, 5000);
  if( !clkHigh )
    {
      fail("talker never released CLK");
      return false;
    }

  // A stock 1571 that is NOT addressed pulls DATA low for ~59 us at a fixed
  // ~495 us after ATN is released (capture 2026-12-15, every TALK). If the
  // talker is already sending then, it forces a 0 into whatever bit is on the
  // bus: the 1581's status "73" read as "53", and "26"/"66" would read as
  // "24"/"46". The talker waits for DATA with no timeout, so the first byte
  // after a turn-around is not accepted before the pulse is over.
  if( m_atnReleaseGuard )
    {
      m_atnReleaseGuard = false;
#ifdef ESP_PLATFORM
      uint32_t ticks = esp_rom_get_cpu_ticks_per_us();
      while( ticks && (uint32_t)(esp_cpu_get_cycle_count() - m_atnReleaseStamp) / ticks < IEC_HOST_FIRST_BYTE_US ) {}
#else
      while( micros() - m_atnReleaseStamp < IEC_HOST_FIRST_BYTE_US ) {}
#endif
    }

  // from here on the byte is pure timing: the talker holds a bit for 60us only
  noInterrupts();

  // step 2
  writePinDATA(true);

  // step 3: the KERNAL waits 256us here (ACPTR, Timer 2) before it accepts
  // EOI. This drive needs more than that: at 256us a normal byte was read as
  // EOI in about half of the scans, which desynchronised the transfer. 300us
  // is still inside the 256-512us band the reference calls "last byte", and
  // under the 512us that means an empty stream.
  //
  if( !waitPinCLK(LOW, 300) )
    {
      eoi = true;

      writePinDATA(false);          // acknowledge EOI
      if( !waitTimeout(60) ) { interrupts(); return false; }
      writePinDATA(true);

      if( !waitPinCLK(LOW, 5000) )
        {
          interrupts();
          fail("talker did not pull CLK after the EOI acknowledge");
          return false;
        }
    }

  // step 4
  // A capture of the first byte of a status line (2026-12-13, 2 MHz,
  // /tmp/ml_cap_stat5.raw) shows the drive spending exactly 8 cells for it,
  // but sometimes with the bits one cell low: '0' (0x30) arrives as
  // 0,0,0,0,0,1,1,0. That is the drive's own bit, not an extra cell here, so
  // this loop stays at 8 cells and readStatus() undoes the shift.
  data = 0;
  for(uint8_t i=0; i<8; i++)
    {
      if( !waitPinCLK(HIGH, 5000) )
        {
          interrupts();
          fail("talker did not release CLK for a bit");
          return false;
        }

      data >>= 1;
      if( readPinDATA() ) data |= 0x80;

      if( !waitPinCLK(LOW, 5000) )
        {
          interrupts();
          fail("talker did not pull CLK after a bit");
          return false;
        }
    }

  // step 5
  writePinDATA(false);
  interrupts();
  return true;
}


bool IECBusHandler::sendSRQByte(uint8_t data)
{
#ifdef IEC_SPLIT_SRQ
  if( m_pinSRQout==0xFF ) return false;
#else
  if( m_pinSRQ==0xFF ) return false;
#endif
  if( m_hostFast ) return false;   // SRQ is the clock of the bytes now

  m_srqSent = m_srqSending = true;
  bool ok = IECSrqTx::send(this, data);
  m_srqSending = false;
  return ok;
}


void IECBusHandler::sendSRQ()
{
#ifdef IEC_SPLIT_SRQ
  const uint8_t pinSRQ = m_pinSRQout;
#else
  const uint8_t pinSRQ = m_pinSRQ;
#endif

  if( pinSRQ!=0xFF )
    {
      if( m_hostFast ) { m_srqWaiting = true; return; }
      m_srqSent = true;
#if !defined(IEC_USE_SRQ_LINE_DRIVER)
      digitalWrite(pinSRQ, LOW);
      pinMode(pinSRQ, OUTPUT);
      delayMicrosecondsISafe(1);
      pinMode(pinSRQ, INPUT);
#elif defined(IEC_USE_INVERTED_LINE_DRIVERS)
      digitalWrite(pinSRQ, HIGH);
      delayMicrosecondsISafe(1);
      digitalWrite(pinSRQ, LOW);
#else
      digitalWrite(pinSRQ, LOW);
      delayMicrosecondsISafe(1);
      digitalWrite(pinSRQ, HIGH);
#endif
    }
}


#ifdef IEC_USE_LINE_DRIVERS
IECBusHandler::IECBusHandler(uint8_t pinATN, uint8_t pinCLK, uint8_t pinCLKout, uint8_t pinDATA, uint8_t pinDATAout, uint8_t pinRESET, uint8_t pinCTRL, uint8_t pinSRQ
#else
IECBusHandler::IECBusHandler(uint8_t pinATN, uint8_t pinCLK, uint8_t pinDATA, uint8_t pinRESET, uint8_t pinCTRL, uint8_t pinSRQ
#endif
#ifdef IEC_SPLIT_SRQ
                             , uint8_t pinSRQout
#endif
#ifdef IEC_SPLIT_ATN
                             , uint8_t pinATNout
#endif
#ifdef IEC_SPLIT_RESET
                             , uint8_t pinRESETout
#endif
                             )
#if defined(IEC_SUPPORT_PARALLEL)
#if defined(IEC_SUPPORT_PARALLEL_XRA1405)
#if defined(ESP_PLATFORM)
  // ESP32
: m_pinParallelSCK(18),
  m_pinParallelCOPI(23),
  m_pinParallelCIPO(19),
  m_pinParallelCS(22),
  m_pinParallelHandshakeTransmit(4),
  m_pinParallelHandshakeReceive(36)
#elif defined(ARDUINO_ARCH_RP2040)
  // Raspberry Pi Pico
: m_pinParallelCS(20),
  m_pinParallelCIPO(16),
  m_pinParallelCOPI(19),
  m_pinParallelSCK(18),
  m_pinParallelHandshakeTransmit(6),
  m_pinParallelHandshakeReceive(15)
#elif defined(__AVR_ATmega328P__) || defined(ARDUINO_UNOR4)
  // Arduino UNO, Pro Mini, Micro, Nano
: m_pinParallelCS(9),
  m_pinParallelCIPO(12),
  m_pinParallelCOPI(11),
  m_pinParallelSCK(13),
  m_pinParallelHandshakeTransmit(7),
  m_pinParallelHandshakeReceive(2)
#else
#error "Parallel cable using XRA1405 not supported on this platform"
#endif
#else // !IEC_SUPPORT_PARALLEL_XRA1405
#if defined(ESP_PLATFORM)
  // ESP32
: m_pinParallel{13,14,15,16,17,25,26,27},
  m_pinParallelHandshakeTransmit(4),
  m_pinParallelHandshakeReceive(36)
#elif defined(ARDUINO_ARCH_RP2040)
  // Raspberry Pi Pico
: m_pinParallel{7,8,9,10,11,12,13,14},
  m_pinParallelHandshakeTransmit(6),
  m_pinParallelHandshakeReceive(15)
#elif defined(__SAM3X8E__)
  // Arduino Due
: m_pinParallel{51,50,49,48,47,46,45,44},
  m_pinParallelHandshakeTransmit(52),
  m_pinParallelHandshakeReceive(53)
#elif defined(__AVR_ATmega328P__) || defined(ARDUINO_UNOR4)
  // Arduino UNO, Pro Mini, Nano
: m_pinParallel{A0,A1,A2,A3,A4,A5,8,9},
  m_pinParallelHandshakeTransmit(7),
  m_pinParallelHandshakeReceive(2)
#elif defined(__AVR_ATmega2560__)
  // Arduino Mega 2560
: m_pinParallel{22,23,24,25,26,27,28,29},
  m_pinParallelHandshakeTransmit(30),
  m_pinParallelHandshakeReceive(2)
#else
#error "Parallel cable not supported on this platform"
#endif
#endif // IEC_SUPPORT_PARALLEL_XRA1405
#endif // IEC_SUPPORT_PARALLEL
{
  m_numDevices = 0;
  m_exclusiveDevice = NULL;
  m_inTask     = false;
  m_atnStuck   = false;
  m_atnHighSince = 0;
  m_atnInterruptEnabled = false;
  m_lastError  = 0;
  m_lastLevels = 0;
  m_atnAckUs   = 0;
  m_jiffyDetected = false;
  m_jiffyAnswered = false;
  m_jiffyStats = {};
  m_jiffyBlockPending = false;
  clearHandProbe();
  m_flags      = 0xFF; // 0xFF means: begin() has not yet been called
  m_currentDevice = NULL;
  m_enabled    = false; // task() won't process ATN/transfers until begin() runs (see task())

  m_pinATN       = pinATN;
  m_pinCLK       = pinCLK;
  m_pinDATA      = pinDATA;
  m_pinRESET     = pinRESET;
  m_pinCTRL      = pinCTRL;
  m_pinSRQ       = pinSRQ;
#ifdef IEC_USE_LINE_DRIVERS
  m_pinCLKout    = pinCLKout;
  m_pinDATAout   = pinDATAout;
#endif
#ifdef IEC_SPLIT_SRQ
  m_pinSRQout    = pinSRQout;
#endif
#ifdef IEC_SPLIT_ATN
  m_pinATNout    = pinATNout;
#endif
#ifdef IEC_SPLIT_RESET
  m_pinRESETout  = pinRESETout;
#endif

#if defined(IEC_SUPPORT_FASTLOAD)
#if IEC_DEFAULT_FASTLOAD_BUFFER_SIZE>254
  m_bufferSize = 254;
#elif IEC_DEFAULT_FASTLOAD_BUFFER_SIZE>0
  m_bufferSize = IEC_DEFAULT_FASTLOAD_BUFFER_SIZE;
#else
  m_buffer = NULL;
  m_bufferSize = 0;
#endif
#endif

#ifdef IOREG_TYPE
  m_bitRESET     = digitalPinToBitMask(pinRESET);
  m_regRESETread = portInputRegister(digitalPinToPort(pinRESET));
  m_bitSRQ       = digitalPinToBitMask(pinSRQ);
  m_regSRQread   = portInputRegister(digitalPinToPort(pinSRQ));
#ifdef IEC_SPLIT_SRQ
  const uint8_t srqOut = m_pinSRQout;
#else
  const uint8_t srqOut = pinSRQ;
#endif
  m_bitSRQout    = digitalPinToBitMask(srqOut);
  m_regSRQmode   = portModeRegister(digitalPinToPort(srqOut));
  m_regSRQwrite  = portOutputRegister(digitalPinToPort(srqOut));
  m_bitATN       = digitalPinToBitMask(pinATN);
  m_regATNread   = portInputRegister(digitalPinToPort(pinATN));
  m_regATNmode   = portModeRegister(digitalPinToPort(pinATN));
  m_regATNwrite  = portOutputRegister(digitalPinToPort(pinATN));
  m_bitCLK       = digitalPinToBitMask(pinCLK);
  m_regCLKread   = portInputRegister(digitalPinToPort(pinCLK));
  m_regCLKmode   = portModeRegister(digitalPinToPort(pinCLK));
  m_bitDATA      = digitalPinToBitMask(pinDATA);
  m_regDATAread  = portInputRegister(digitalPinToPort(pinDATA));
  m_regDATAmode  = portModeRegister(digitalPinToPort(pinDATA));
#ifdef IEC_USE_LINE_DRIVERS
  m_bitCLKout    = digitalPinToBitMask(pinCLKout);
  m_regCLKwrite  = portOutputRegister(digitalPinToPort(pinCLKout));
  m_bitDATAout   = digitalPinToBitMask(pinDATAout);
  m_regDATAwrite = portOutputRegister(digitalPinToPort(pinDATAout));
#else
  m_regCLKwrite  = portOutputRegister(digitalPinToPort(pinCLK));
  m_regDATAwrite = portOutputRegister(digitalPinToPort(pinDATA));
#endif
#endif

  m_atnInterrupt = digitalPinToInterrupt(m_pinATN);
}


// Attaches the shared ATN interrupt if this handler owns the ATN pin and
// isn't already attached. Used by begin() and by task()'s RESET handling
// when a RESET-line transition re-enables a previously end()'d bus.
void IECBusHandler::attachATNInterrupt()
{
  if( m_atnInterrupt!=NOT_AN_INTERRUPT && s_bushandler==NULL )
    {
      s_bushandler = this;
#if defined(IEC_USE_LINE_DRIVERS) && defined(IEC_USE_INVERTED_INPUTS)
      attachInterrupt(m_atnInterrupt, atnInterruptFcn, RISING);
#else
      attachInterrupt(m_atnInterrupt, atnInterruptFcn, FALLING);
#endif
      m_atnInterruptEnabled = true;
    }
}


void IECBusHandler::begin()
{
#ifdef IEC_PROTOCOL_FILES
  IECProtocolFiles::begin();
#endif
  JDEBUGI();
  timer_init();

#if defined(IEC_USE_LINE_DRIVERS)
  pinMode(m_pinCLKout,  OUTPUT);
  pinMode(m_pinDATAout, OUTPUT);
  writePinCLK(HIGH);
  writePinDATA(HIGH);
#else
  // set pins to output 0 (when in output mode)
  pinMode(m_pinCLK,  OUTPUT); digitalWrite(m_pinCLK, LOW);
  pinMode(m_pinDATA, OUTPUT); digitalWrite(m_pinDATA, LOW);
#endif

#ifdef IEC_SPLIT_SRQ
  if( m_pinSRQ<0xFF ) pinMode(m_pinSRQ, INPUT);
  const uint8_t pinSRQout = m_pinSRQout;
#else
  const uint8_t pinSRQout = m_pinSRQ;
#endif

#if defined(IEC_USE_SRQ_LINE_DRIVER)
  if( pinSRQout<0xFF )
    {
#if defined(IEC_USE_INVERTED_LINE_DRIVERS)
      digitalWrite(pinSRQout, LOW);
#else
      digitalWrite(pinSRQout, HIGH);
#endif
      pinMode(pinSRQout, OUTPUT);
    }
#else
  if( m_pinSRQ<0xFF ) pinMode(m_pinSRQ, INPUT);
#endif

#ifdef IEC_SPLIT_ATN
  if( m_pinATNout<0xFF )
    {
#if defined(IEC_USE_INVERTED_LINE_DRIVERS)
      digitalWrite(m_pinATNout, LOW);
#else
      digitalWrite(m_pinATNout, HIGH);
#endif
      pinMode(m_pinATNout, OUTPUT);
    }
#endif

#ifdef IEC_SPLIT_RESET
  if( m_pinRESETout<0xFF )
    {
#if defined(IEC_USE_INVERTED_LINE_DRIVERS)
      digitalWrite(m_pinRESETout, LOW);
#else
      digitalWrite(m_pinRESETout, HIGH);
#endif
      pinMode(m_pinRESETout, OUTPUT);
    }
#endif

  pinMode(m_pinATN,   INPUT);
  pinMode(m_pinCLK,   INPUT);
  pinMode(m_pinDATA,  INPUT);
  if( m_pinCTRL<0xFF )  pinMode(m_pinCTRL,  OUTPUT);
  if( m_pinRESET<0xFF ) pinMode(m_pinRESET, INPUT);
  m_flags = 0;
  m_resetLowStart = 0;
  m_resetLowActive = false;
  m_atnLowStart = 0;
  m_atnLowActive = false;
  m_atnStuck = false;
  m_atnHighSince = 0;
  m_currentDevice = NULL;

  // allow ATN to pull DATA low in hardware
  writePinCTRL(LOW);

  m_region.begin();

  // if the ATN pin is capable of interrupts then use interrupts to detect 
  // ATN requests, otherwise we'll poll the ATN pin in function microTask().
  attachATNInterrupt();

  // call begin() function for all attached devices
  for(uint8_t i=0; i<m_numDevices; i++)
    m_devices[i]->begin();

  // let task() start processing now that begin() has fully completed
  m_enabled = true;
}


void IECBusHandler::end()
{
  // Set this FIRST, before anything else. task() checks m_enabled right
  // after its RESET-pin handling (which stays active even while disabled --
  // see task()), so any call starting after this write skips straight past
  // the ATN/transfer handling. This has to be a flag nothing but begin()/
  // end() ever writes: m_flags gets many m_flags|=/&=~ updates throughout
  // task()'s ATN/transfer handling, so reusing it as a "disabled" sentinel
  // (as a stale comment here used to claim) is not safe -- a task() call
  // already past the ATN section when end() runs could clobber a sentinel
  // value via its own unrelated bitwise ops.
  m_enabled = false;
  m_hostFast = false;

  // Stop reacting to ATN edges: task() runs continuously on its own FreeRTOS
  // task (possibly on the other core), so if we changed pins before detaching
  // the interrupt, atnInterruptFcn() could still fire and call atnRequest().
  if( m_atnInterrupt!=NOT_AN_INTERRUPT && s_bushandler==this )
    {
      detachInterrupt(m_atnInterrupt);
      s_bushandler = NULL;
    }
  m_atnInterruptEnabled = false;

  m_currentDevice = NULL;

  // Same convention begin() uses: start with P_RESET clear rather than
  // asserting a stale value, so the next task() call resyncs it from a real
  // readPinRESET() rather than possibly reporting a phantom falling edge.
  m_flags = 0;
  m_atnStuck = false;
  m_atnHighSince = 0;

  // release CLK/DATA (switch to high-Z input) so we stop driving the bus,
  // as if this device were physically unplugged
  writePinCLK(HIGH);
  writePinDATA(HIGH);
  writePinCTRL(HIGH);  // disable ATN->DATA hardware coupling, if present
#ifdef IEC_SPLIT_ATN
  if( m_pinATNout<0xFF )
#if defined(IEC_USE_INVERTED_LINE_DRIVERS)
    digitalWrite(m_pinATNout, LOW);
#else
    digitalWrite(m_pinATNout, HIGH);
#endif
#endif
#ifdef IEC_SPLIT_RESET
  if( m_pinRESETout<0xFF )
#if defined(IEC_USE_INVERTED_LINE_DRIVERS)
    digitalWrite(m_pinRESETout, LOW);
#else
    digitalWrite(m_pinRESETout, HIGH);
#endif
#endif
}


bool IECBusHandler::canServeATN()
{
  return (m_pinCTRL!=0xFF) || (m_atnInterrupt != NOT_AN_INTERRUPT);
}


bool IECBusHandler::inTransaction()
{
  return (m_flags & (P_LISTENING|P_TALKING))!=0;
}


void IECBusHandler::setATNInterruptEnabled(bool enable)
{
  if( m_atnInterrupt==NOT_AN_INTERRUPT || s_bushandler!=this )
    {
      m_atnInterruptEnabled = false;
      return;
    }

  if( enable==m_atnInterruptEnabled )
    return;

  // Loader sessions disable the ATN interrupt while they own the bus. Clear
  // the shared glitch filter state at that boundary so it is not carried from
  // one session to the next.
  m_atnLowActive = false;

  if( enable )
    {
#if defined(IEC_USE_LINE_DRIVERS) && defined(IEC_USE_INVERTED_INPUTS)
      attachInterrupt(m_atnInterrupt, atnInterruptFcn, RISING);
#else
      attachInterrupt(m_atnInterrupt, atnInterruptFcn, FALLING);
#endif
      m_atnInterruptEnabled = true;
    }
  else
    {
      detachInterrupt(m_atnInterrupt);
      m_atnInterruptEnabled = false;
    }
}


bool IECBusHandler::attachDevice(IECDevice *dev)
{
  if( m_numDevices<IEC_MAX_DEVICES && findDevice(dev->m_devnr, true)==NULL )
    {
      dev->m_handler = this;
      dev->m_flFlags  = 0;
      dev->m_flProtocol = IEC_FL_PROT_NONE;
#ifdef IEC_SUPPORT_PARALLEL
      enableParallelPins();
#endif
      // if IECBusHandler::begin() has been called already then call the device's
      // begin() function now, otherwise it will be called in IECBusHandler::begin() 
      if( m_flags!=0xFF ) dev->begin();

      m_devices[m_numDevices] = dev;
      m_numDevices++;
      return true;
    }
  else
    return false;
}


bool IECBusHandler::detachDevice(IECDevice *dev)
{
  for(uint8_t i=0; i<m_numDevices; i++)
    if( dev == m_devices[i] )
      {
        dev->m_handler = NULL;
        m_devices[i] = m_devices[m_numDevices-1];
        m_numDevices--;
#ifdef IEC_SUPPORT_PARALLEL
        enableParallelPins();
#endif
        if( m_currentDevice==dev )  m_currentDevice = NULL;
        return true;
      }

  return false;
}


void IECBusHandler::setBusExclusive(IECDevice *dev)
{
  m_exclusiveDevice = dev;

  if( dev==NULL ) return;

  // Everything else goes quiet. Not detached and not reset -- just made
  // inactive, so it stops answering ATN; the next RESET puts it back.
  for(uint8_t i=0; i<m_numDevices; i++)
    if( m_devices[i]!=dev )
      m_devices[i]->setActive(false);
}


void IECBusHandler::claimBusExclusive(IECDevice *dev, uint8_t variant, uint8_t rxtx)
{
  if( dev!=NULL && iecFastLoadRequiresExclusiveBus(variant, rxtx) )
    setBusExclusive(dev);
}


IECDevice *IECBusHandler::findDevice(uint8_t devnr, bool includeInactive)
{
  for(uint8_t i=0; i<m_numDevices; i++)
    if( devnr == m_devices[i]->m_devnr && (includeInactive || m_devices[i]->isActive()) )
      return m_devices[i];

  return NULL;
}


bool IECBusHandler::changeDeviceNumber(IECDevice *dev, uint8_t devnr)
{
  IECDevice *other = findDevice(devnr, true);
  if( other==dev ) return true;
  if( other!=NULL )
    {
      if( other->isActive() ) return false;
      other->m_devnr = dev->m_devnr;
    }

  dev->m_devnr = devnr;
  return true;
}


void IECBusHandler::selectCurrentDevice(IECDevice *dev)
{
  m_currentDevice = dev;
  if( dev!=NULL ) currentDeviceSelected(dev);
}


void RAMFUNC(IECBusHandler::atnInterruptFcn)(INTERRUPT_FCN_ARG)
{ 
  if( s_bushandler!=NULL && !s_bushandler->m_inTask && !s_bushandler->m_atnStuck && ((s_bushandler->m_flags & P_ATN)==0) )
    s_bushandler->atnRequest();
}


#if defined(IEC_SUPPORT_FASTLOAD) && !defined(IEC_DEFAULT_FASTLOAD_BUFFER_SIZE)
void IECBusHandler::setBuffer(uint8_t *buffer, uint8_t bufferSize)
{
  m_buffer     = bufferSize>0 ? buffer : NULL;
  m_bufferSize = bufferSize>254 ? 254 : bufferSize;
}
#endif



// ------------------------------------  Generic Fast-Load support routines  ------------------------------------  


uint32_t IECBusHandler::getSupportedFastLoaders()
{
  uint32_t mask = 0;
#ifdef IEC_FP_FAST_SERIAL
  mask |= bit(IEC_FP_FAST_SERIAL);
#endif
#ifdef IEC_FP_JIFFY
  mask |= bit(IEC_FP_JIFFY);
#endif
#ifdef IEC_FP_EPYX
  mask |= bit(IEC_FP_EPYX);
#endif
#ifdef IEC_FP_FC3
  mask |= bit(IEC_FP_FC3);
#endif
#ifdef IEC_FP_AR6
  mask |= bit(IEC_FP_AR6);
#endif
#ifdef IEC_FP_HYPRALOAD
  mask |= bit(IEC_FP_HYPRALOAD);
#endif
#ifdef IEC_FP_DOLPHIN
  mask |= bit(IEC_FP_DOLPHIN);
#endif
#ifdef IEC_FP_SPEEDDOS
  mask |= bit(IEC_FP_SPEEDDOS);
#endif
  // software fast loaders -- no wiring to check for, see fastload.h
#ifdef IEC_FP_TURBODISK
  mask |= (1UL<<IEC_FP_TURBODISK);
#endif
#ifdef IEC_FP_DREAMLOAD
  mask |= (1UL<<IEC_FP_DREAMLOAD);
#endif
#ifdef IEC_FP_ULOAD3
  mask |= (1UL<<IEC_FP_ULOAD3);
#endif
#ifdef IEC_FP_GIJOE
  mask |= (1UL<<IEC_FP_GIJOE);
#endif
#ifdef IEC_FP_GEOS
  mask |= (1UL<<IEC_FP_GEOS);
#endif
#ifdef IEC_FP_WHEELS
  mask |= (1UL<<IEC_FP_WHEELS);
#endif
#ifdef IEC_FP_NIPPON
  mask |= (1UL<<IEC_FP_NIPPON);
#endif
#ifdef IEC_FP_ELOAD1
  mask |= (1UL<<IEC_FP_ELOAD1);
#endif
#ifdef IEC_FP_MMZAK
  mask |= (1UL<<IEC_FP_MMZAK);
#endif
#ifdef IEC_FP_N0SD0S
  mask |= (1UL<<IEC_FP_N0SD0S);
#endif
#ifdef IEC_FP_SAMSJOURNEY
  mask |= (1UL<<IEC_FP_SAMSJOURNEY);
#endif
#ifdef IEC_FP_ULTRABOOT
  mask |= (1UL<<IEC_FP_ULTRABOOT);
#endif
#ifdef IEC_FP_KRILL
  mask |= (1UL<<IEC_FP_KRILL);
#endif
#ifdef IEC_FP_BOOZE
  mask |= (1UL<<IEC_FP_BOOZE);
#endif
#ifdef IEC_FP_SPINDLE
  mask |= (1UL<<IEC_FP_SPINDLE);
#endif
#ifdef IEC_FP_BITFIRE
  mask |= (1UL<<IEC_FP_BITFIRE);
#endif
#ifdef IEC_FP_SPARKLE
  mask |= (1UL<<IEC_FP_SPARKLE);
#endif
#ifdef IEC_FP_TRANSWARP
  mask |= (1UL<<IEC_FP_TRANSWARP);
#endif
#ifdef IEC_FP_BKSLOAD
  mask |= (1UL<<IEC_FP_BKSLOAD);
#endif
#ifdef IEC_FP_NECIFFL
  mask |= (1UL<<IEC_FP_NECIFFL);
#endif
  return mask;
}

bool IECBusHandler::isFastLoaderSupported(uint8_t loader)
{
  return (loader<=31) && ((1UL<<loader) & getSupportedFastLoaders())!=0;
}


bool IECBusHandler::enableFastLoader(IECDevice *dev, uint8_t loader, bool enable)
{
  if( !isFastLoaderSupported(loader) ) return false;

  switch( loader )
    {
#ifdef IEC_FP_FAST_SERIAL
    case IEC_FP_FAST_SERIAL:
      dev->m_flFlags &= ~S_FAST_SERIAL;
      return !enable || startFastSerial();
#endif
#ifdef IEC_FP_JIFFY
    case IEC_FP_JIFFY:
      dev->m_flFlags &= ~(S_JIFFY_DETECTED|S_JIFFY_BLOCK);
      break;
#endif
#ifdef IEC_FP_EPYX
    case IEC_FP_EPYX:
      break;
#endif
#ifdef IEC_FP_DOLPHIN
    case IEC_FP_DOLPHIN:
      dev->m_flFlags |= S_DOLPHIN_BURST_ENABLED;
      dev->m_flFlags &= ~S_DOLPHIN_DETECTED;
      if( !checkParallelPins() ) return false;
      enableParallelPins();
      break;
#endif
#ifdef IEC_FP_SPEEDDOS
    case IEC_FP_SPEEDDOS:
      dev->m_flFlags &= ~(S_SPEEDDOS_DETECTED);
      if( !checkParallelPins() ) return false;
      enableParallelPins();
      break;
#endif

    default:
      break;
    }

  return true;
}


// The timed code of the loaders that handleFastLoadProtocols() serves. DolphinDOS
// burst code is resident.
static IECImage loaderImage(uint8_t loader)
{
  switch( loader )
    {
#ifdef IEC_FP_EPYX
    case IEC_FP_EPYX:      return IECImage::Epyx;
#endif
#ifdef IEC_FP_FC3
    case IEC_FP_FC3:       return IECImage::FC3;
#endif
#ifdef IEC_FP_AR6
    case IEC_FP_AR6:       return IECImage::AR6;
#endif
#ifdef IEC_FP_HYPRALOAD
    case IEC_FP_HYPRALOAD: return IECImage::HypraLoad;
#endif
#ifdef IEC_FP_TURBODISK
    case IEC_FP_TURBODISK: return IECImage::Turbodisk;
#endif
    default:               return IECImage::None;
    }
}


void IECBusHandler::fastLoadRequest(IECDevice *dev, uint8_t protocol, uint8_t request)
{
  selectCurrentDevice(dev);

  switch( protocol )
    {
#ifdef IEC_FP_DOLPHIN
    case IEC_FP_DOLPHIN:
      m_timeoutStart = micros();
      m_timeoutDuration = (request==IEC_FL_PROT_SAVE ? 500 : 200);
      break;
#endif
#ifdef IEC_FP_FC3
    case IEC_FP_FC3:
      m_timeoutStart = micros();
      m_timeoutDuration = 20000;
      if( request == IEC_FL_PROT_LOAD || request == IEC_FL_PROT_LOADIMG )
        {
          m_buffer[0] = 7; // not used, appears to be always 7
          m_buffer[1] = 0; // first block number
        }
      else if( request == IEC_FL_PROT_SAVE )
        {
          // signal "not ready"
          writePinDATA(LOW);
        }
      break;
#endif
#ifdef IEC_FP_AR6
    case IEC_FP_AR6:
      // signal "not ready"
      writePinCLK(LOW);

      // for LOAD request: set block count
      m_buffer[255] = 0;

      // wait 500us to make sure sender has pulled DATA low and seen our CLK low
      m_timeoutStart = micros();
      m_timeoutDuration = 500;
      break;
#endif

#ifdef IEC_FP_HYPRALOAD
    case IEC_FP_HYPRALOAD:
      // signal "not ready"
      writePinDATA(LOW);

      // cancel any ATN request that has already occurred
      // (HypraLoad uses ATN for clocking the data)
      m_flags &= ~P_ATN;

      // signals that this is the first sector read
      m_buffer[0] = 0x00;

      // wait 15ms to make sure C64 screen is off (affects timing)
      // on a real 1541 this would not be necessary since reading
      // the first sector would take longer than 20ms.
      m_timeoutStart = micros();
      m_timeoutDuration = 15000;
      break;
#endif
      
    default:
      break;
    }

  // after the "not ready" signals above: the computer may already look for them
  m_region.load(loaderImage(protocol));
}


// ------------------------------------  IEC protocol support routines  ------------------------------------  


// An ATN byte takes well under 1 ms. Give a host that stops clocking (or a
// device that never releases DATA) 50 ms before abandoning the sequence, so
// a hung computer cannot wedge the task loop.
#define IEC_ATN_STALL_TIMEOUT_US 50000

bool RAMFUNC(IECBusHandler::receiveIECByteATN)(uint8_t &data, uint8_t bytenum)
{
#if defined(IEC_FP_SPEEDDOS)
  // SpeedDos protocol detection
  // BEFORE receiving secondary address, wait for either:
  //  HIGH->LOW edge (1us pulse) on incoming parallel handshake signal, 
  //      if received pull outgoing parallel handshake signal LOW to confirm
  //  LOW->HIGH edge on ATN or CLK, 
  //      if so then timeout, host does not support SpeedDos
  if( bytenum==2 )
    {
      JDEBUG1();
      IECDevice *dev = findDevice(m_primary & 0x1F);
      if( dev!=NULL && dev->isFastLoaderEnabled(IEC_FP_SPEEDDOS) )
        if( waitParallelBusHandshakeReceivedISafe(true) )
          {
            dev->m_flFlags |= S_SPEEDDOS_DETECTED;
            parallelBusHandshakeTransmit();
          }

      // SpeedDos uses parallel protocol to transmit the secondary address
      if( dev!=NULL && (dev->m_flFlags & S_SPEEDDOS_DETECTED) )
        {
          // wait for CLK=1
          JDEBUG0();
          if( !waitPinCLK(HIGH, 0) ) return false;

          // release DATA ("ready-for-data")
          JDEBUG1();
          writePinDATA(HIGH);

          // wait for CLK=0
          if( !waitPinCLK(LOW, 0) ) return false;

          // wait for parallel data to be ready
          if( !waitParallelBusHandshakeReceivedISafe() ) return false;
          JDEBUG1();
      
          // get the parallel data
          data = readParallelData();

          // let the sender know we got the data
          parallelBusHandshakeTransmit();
          writePinDATA(LOW);
          JDEBUG0();

          return true;
        }
    }
#endif

  // wait for CLK=1
  if( !waitPinCLK(HIGH, IEC_ATN_STALL_TIMEOUT_US) ) return false;

  // release DATA ("ready-for-data")
  writePinDATA(HIGH);

  // other devices on the bus may be holding DATA low, the bus master
  // starts its 200us timeout (see below) once DATA goes high. Give them
  // 50 ms, then abandon the sequence instead of wedging the task loop.
  if( !waitPinDATA(HIGH, IEC_ATN_STALL_TIMEOUT_US) ) return false;

  // wait for sender to set CLK=0 ("ready-to-send")
  if( !waitPinCLK(LOW, 200) )
    {
      // sender did not set CLK=0 within 200us after DATA went high, it is signaling EOI
      // => acknowledge we received it by setting DATA=0 for 80us
      // note that EOI is not really used under ATN but may still be signaled, for example
      // the EPYX FastLoad cartridge's sector read/write function may signal EOI under ATN
      // also, game "Jet (Sublogic, 1986)
      writePinDATA(LOW);
      if( !waitTimeout(80) ) return false;
      writePinDATA(HIGH);

      // keep waiting for CLK=0. The bus master starts sending as soon as all
      // devices have released DATA, so a healthy computer does this within
      // microseconds; bound the wait so a host that stopped clocking cannot
      // wedge the task loop.
      if( !waitPinCLK(LOW, IEC_ATN_STALL_TIMEOUT_US) ) return false;
    }

  // receive data bits
  data = 0;
  for(uint8_t i=0; i<8; i++)
    {
      JDEBUG1();

#ifdef IEC_FP_JIFFY
      // JiffyDos protocol detection
      if( (i==7) && (bytenum==1) && !waitPinCLK(HIGH, 200) )
        {
          IECDevice *dev = findDevice((data>>1)&0x1F);
          JDEBUG0();
          if( (dev!=NULL) && (dev->isFastLoaderEnabled(IEC_FP_JIFFY)) )
            {
              JDEBUG1();
              // when sending final bit of primary address byte under ATN, host
              // delayed CLK=1 by more than 200us => JiffyDOS protocol detection
              // => if JiffyDOS support is enabled and we are being addressed then
              // respond that we support the protocol by pulling DATA low for 80us
              dev->m_flFlags |= S_JIFFY_DETECTED;
              writePinDATA(LOW);
              if( !waitTimeout(80) ) return false;
              writePinDATA(HIGH);
            }
        }
#endif

      // wait for CLK=1, signaling data is ready
      if( !waitPinCLK(HIGH) ) return false;
      JDEBUG0();

      // read DATA bit
      data >>= 1;
      if( readPinDATA() ) data |= 0x80;

      // wait for CLK=0, signaling "data not ready"
      if( !waitPinCLK(LOW) ) return false;
    }

  // Acknowledge receipt by pulling DATA low
  writePinDATA(LOW);

#if defined(IEC_FP_DOLPHIN)
  // DolphinDos parallel cable detection:
  // after receiving secondary address, wait for either:
  //  HIGH->LOW edge (1us pulse) on incoming parallel handshake signal, 
  //      if received pull outgoing parallel handshake signal LOW to confirm
  //  LOW->HIGH edge on ATN or CLK,
  //      if so then timeout, host does not support DolphinDos

  if( bytenum==2 )
    {
      IECDevice *dev = findDevice(m_primary & 0x1F);
      if( dev!=NULL && dev->isFastLoaderEnabled(IEC_FP_DOLPHIN) )
        if( waitParallelBusHandshakeReceivedISafe(true) )
          {
            dev->m_flFlags |= S_DOLPHIN_DETECTED;
            parallelBusHandshakeTransmit();
          }
    }
#endif

  return true;
}


bool IEC_IMAGE_CODE(std, IECBusHandler::receiveIECByte)(bool canWriteOk)
{
  // NOTE: we only get here if sender has already signaled ready-to-send
  // by releasing CLK
  bool eoi = false;

  noInterrupts();

  // release DATA ("ready-for-data")
  writePinDATA(HIGH);

  // wait for sender to set CLK=0 ("ready-to-send")
  if( !waitPinCLK(LOW, 200) )
    {
      // exit if waitPinCLK returned because of falling edge on ATN
      if( !readPinATN() ) { interrupts(); return false; }

      // sender did not set CLK=0 within 200us after we set DATA=1, it is signaling EOI
      // => acknowledge we received it by setting DATA=0 for 80us
      eoi = true;
      writePinDATA(LOW);
      if( !waitTimeout(80) ) { interrupts(); return false; }
      writePinDATA(HIGH);

      // keep waiting for CLK=0
      if( !waitPinCLK(LOW) ) { interrupts(); return false; }
    }

  // receive data bits
  uint8_t data = 0;
  for(uint8_t i=0; i<8; i++)
    {
      // wait for CLK=1, signaling data is ready
      if( !waitPinCLK(HIGH) ) { interrupts(); return false; }

      // read DATA bit
      data >>= 1;
      if( readPinDATA() ) data |= 0x80;

      // wait for CLK=0, signaling "data not ready"
      if( !waitPinCLK(LOW) ) { interrupts(); return false; }
    }

  // if device can receive data, acknowledge receipt by pulling DATA low
  // (do this before allowing interrupts to avoid long interrupts from
  // exceeding the 1ms timeout we have to acknowledge the receipt)
  if( canWriteOk ) writePinDATA(LOW);

  interrupts();

  if( canWriteOk )
    {
      // pass received data on to the device
      m_currentDevice->write(data, eoi);
      return true;
    }
  else
    {
      // canWrite() reported an error
      return false;
    }
}


bool IEC_IMAGE_CODE(std, IECBusHandler::transmitIECByte)(uint8_t numData)
{
  // check whether ready-to-receive was already signaled by the 
  // receiver before we signaled ready-to-send. The 1541 ROM 
  // disassembly (E919-E924) suggests that this signals a "verify error" 
  // condition and we should send EOI. Note that the C64 kernal does not
  // actually do this signaling during a "verify" operation so I don't
  // know whether my interpretation here is correct. However, some 
  // programs (e.g. "copy 190") lock up if we don't handle this case.
  bool verifyError = readPinDATA();

  noInterrupts();

  // ATN may have been asserted, and atnRequest() run, after task() last
  // looked at P_ATN. atnRequest() pulls DATA low, and with P_ATN set the wait
  // below no longer sees ATN as changed: it would wait for DATA high forever,
  // with interrupts off, while the bus master waits for us.
  if( m_flags & P_ATN ) { interrupts(); return false; }

  // signal "ready-to-send" (CLK=1)
  writePinCLK(HIGH);
  
  m_dbgStage = 1;
  // wait (indefinitely, no timeout) for DATA HIGH ("ready-to-receive")
  // NOTE: this must be in a blocking loop since the receiver starts counting
  // up the EOI timeout immediately after setting DATA HIGH. If we had exited the 
  // "task" function then it might be more than 200us until we get back here
  // to pull CLK low and the receiver will interpret that delay as EOI.
  if( !waitPinDATA(HIGH, 0) ) { interrupts(); return false; }
  
  if( numData==1 || verifyError )
    {
      // only this byte left to send => signal EOI by keeping CLK=1
      // wait for receiver to acknowledge EOI by setting DATA=0 then DATA=1
      // if we got here by "verifyError" then wait indefinitely because we
      // didn't enter the "wait for DATA high" state above
      m_dbgStage = 2;
      if( !waitPinDATA(LOW, verifyError ? 0 : 1000) ) { interrupts(); return false; }
      m_dbgStage = 3;
      if( !waitPinDATA(HIGH) ) { interrupts(); return false; }
    }

  // if we have nothing to send then there was some kind of error 
  // => aborting at this stage will signal the error condition to the receiver
  //    (e.g. "File not found" for LOAD)
  if( numData==0 ) { interrupts(); return false; }

  // signal "data not valid" (CLK=0)
  writePinCLK(LOW);

  interrupts();

  bool doPeek = false;
#if defined(IEC_FP_AR6) || defined(IEC_FP_HYPRALOAD)
  // After opening a file to load, Action Replay 6 and HypraLoad read the first 2 bytes (load address)
  // but then signal "ready" (DATA high) again before pulling ATN low which makes us
  // read and discard the third byte if we don't use peek() here
#ifdef IEC_FP_AR6
  doPeek |= m_currentDevice->isFastLoaderEnabled(IEC_FP_AR6);
#endif
#ifdef IEC_FP_HYPRALOAD
  doPeek |= m_currentDevice->isFastLoaderEnabled(IEC_FP_HYPRALOAD);
#endif

  // get the data byte from the device
  uint8_t data = doPeek ? m_currentDevice->peek() : m_currentDevice->read();
#else
  uint8_t data = m_currentDevice->read();
#endif

  m_dbgStage = 4;
  // transmit the byte
  for(uint8_t i=0; i<8; i++)
    {
      // signal "data not valid" (CLK=0)
      writePinCLK(LOW);

      // set bit on DATA line
      writePinDATA((data & 1)!=0);

      // hold for 80us
      if( !waitTimeout(80) ) return false;
      
      // signal "data valid" (CLK=1)
      writePinCLK(HIGH);

      // hold for 70us (60us is not enough for game "Mercenary" or "Tracer Junction")
      if( !waitTimeout(70) ) return false;

      // next bit
      data >>= 1;
    }

  // pull CLK=0 and release DATA=1 to signal "busy"
  writePinCLK(LOW);
  writePinDATA(HIGH);

  m_dbgStage = 5;
  // wait for receiver to signal "busy"
  if( !waitPinDATA(LOW) ) return false;
  m_dbgStage = 0;
  m_dbgBytes++;

  // discard previously read data byte
  if( doPeek ) m_currentDevice->read();
  
  return true;
}


// called when a falling edge on ATN is detected, either by the pin change
// interrupt handler or by polling within the microTask function
void RAMFUNC(IECBusHandler::atnRequest)()
{
  // check if ATN is actually LOW, if not then just return (stray interrupt request)
  if( readPinATN() ) return;

  // ATN was left low by a host that stopped clocking; wait for it to be
  // released before answering a new request.
  if( m_atnStuck ) return;

#ifdef IEC_FP_HYPRALOAD
  // Hypra-Load uses ATN to clock bytes during fastload
  if( m_currentDevice!=NULL && m_currentDevice->m_flProtocol == ((IEC_FP_HYPRALOAD<<3) | IEC_FL_PROT_LOAD) )
    return;
#endif

  JDEBUG1();

  // falling edge on ATN detected (bus master addressing all devices)
  m_atnClkLowSeen = false;
  m_flags |= P_ATN;
  m_flags &= ~P_DONE;

  // ignore anything for 100us after ATN falling edge
#ifdef ESP_PLATFORM
  // calling "micros()" (aka esp_timer_get_time()) within an interrupt handler
  // on ESP32 appears to sometimes return incorrect values. This was observed
  // when running Meatloaf on a LOLIN D32 board. So we just note that the 
  // timeout needs to be started and will actually set m_timeoutStart outside 
  // of the interrupt handler within the task() function
  m_timeoutStart = 0xFFFFFFFF;
#else
  m_timeoutStart = micros();
#endif

  // release CLK (in case we were holding it LOW before)
  writePinCLK(HIGH);
  
  // set DATA=0 ("I am here").  If nobody on the bus does this within 1ms,
  // busmaster will assume that "Device not present" 
  writePinDATA(LOW);

  // disable the hardware that allows ATN to pull DATA low
  writePinCTRL(HIGH);

  for(uint8_t i=0; i<m_numDevices; i++)
    {
#ifdef IEC_FP_JIFFY
      m_devices[i]->m_flFlags &= ~(S_JIFFY_DETECTED|S_JIFFY_BLOCK);
#endif
#ifdef IEC_FP_FAST_SERIAL
      m_devices[i]->m_flFlags &= ~S_FAST_SERIAL;
#endif
#ifdef IEC_FP_DOLPHIN
      m_devices[i]->m_flFlags &= ~S_DOLPHIN_DETECTED;
#endif
#ifdef IEC_FP_SPEEDDOS
      m_devices[i]->m_flFlags &= ~S_SPEEDDOS_DETECTED;
#endif

      m_devices[i]->m_flProtocol = IEC_FL_PROT_NONE;
    }

  JDEBUG0();
}


// Park ATN handling until the host releases the line. Shared by the ATN
// dispatch timeout and a failed Krill transfer.
void IECBusHandler::markAtnStuck()
{
  m_atnStuck = true;
  m_atnHighSince = 0;
  m_flags &= ~P_ATN;
}


// Wait for the host to release ATN at the end of an ATN sequence. A host
// that stopped clocking can hold it low forever, so after the bound mark it
// stuck and release the bus; task() keeps serving the system and re-arms
// when ATN has been released.
bool IECBusHandler::waitAtnRelease()
{
  if( waitPinATN(HIGH, 1000) ) return true;

  markAtnStuck();
  m_flags &= ~(P_LISTENING | P_TALKING | P_DONE);
  writePinCLK(HIGH);
  writePinDATA(HIGH);
  writePinCTRL(LOW);
  m_inTask = false;
  return false;
}


// Not RAMFUNC: standard ATN bytes use a clocked handshake and this dispatcher
// already calls device/file code in flash after decoding the address. The
// first ATN response (atnRequest) and receiveIECByteATN stay in IRAM; keeping
// this dispatcher in flash recovers 1139 bytes for the original ESP32 boards
// (fujiloaf-rev0 overflowed iram0_0_seg by 68 bytes with it in IRAM).
void IECBusHandler::handleATNSequence()
{
  checkFastSerial();

  // no more interrupts until the ATN sequence is finished. If we allowed interrupts
  // and a long interrupt occurred close to the end of the sequence then we may miss
  // a quick ATN low->high->low sequence, i.e completely missing the start of a new
  // ATN request.
  noInterrupts();

  // P_DONE flag may have gotten set again after it was reset in atnRequest()
  m_flags &= ~P_DONE;

  // bytenum counts the byte number within this ATN sequence,
  // used in receiveIECByteATN for fastloader detection
  uint8_t bytenum = 1;

  m_primary = 0;
  m_secondary = 0;
  if( receiveIECByteATN(m_primary, bytenum) && ((m_primary == 0x3f) || (m_primary == 0x5f) || (findDevice((unsigned int) m_primary & 0x1f)!=NULL)) )
    {
      // this is either UNLISTEN or UNTALK or we were addressed
      // => receive the secondary address, assume 0 if not sent
      uint8_t data;
      while( m_primary!=0x3f && m_primary!=0x5f && !readPinATN() && receiveIECByteATN(data, ++bytenum) )
        {
          // some games send multiple primary address bytes ("gwendolyn") or
          // send UNLISTEN after LISTEN ("tracer sanction"), within the same ATN sequence
          if( (data & 0xF0)==0xE0 )
            {
              // the 1541 ROM processes CLOSE requests immdediately while still
              // handling the ATN sequence ($E8CE in 1541 ROM), all other requests are handled
              // after the ATN sequence finishes. Used in game "tracer sanction".
              IECDevice *dev = findDevice(m_primary & 0x1F);
              if( dev!=NULL )
                {
                  dev->listen(data);
                  m_flags &= ~P_TALKING;
                  m_flags |= P_LISTENING;
                  m_secondary = data;
                }
            }
          else if( (data & 0x60)==0x60 )
            {
              // 1541 ROM stops processing after receiving secondary address (except CLOSE)
              m_secondary = data;
              break;
            }
          else if( data==0x3f || data==0x5f )
            m_primary = data;
          else if( ((data & 0x20)==0x20 || (data & 0x40)==0x40) && (data & 0x0f)==(m_primary & 0x0f) )
            { m_primary = data; m_secondary = 0; }
          else
            break;
        }

      // make sure ATN has been released
      if( !waitAtnRelease() ) { interrupts(); return; }
      m_flags &= ~P_ATN;

      // allow ATN to pull DATA low in hardware
      writePinCTRL(LOW);
          
      // see Hypra-Load comment below
      bool dataIdleState = HIGH;

      if( m_primary == 0x3f )
        {
          // all devices were told to stop listening
          m_hostFast = false;
          if( m_flags & P_LISTENING )
            {
              if( m_currentDevice!=NULL ) m_currentDevice->unlisten();
              m_currentDevice = NULL;
              m_flags &= ~P_LISTENING;
            }
        }
      else if( m_primary == 0x5f )
        {
          // all devices were told to stop talking
          m_hostFast = false;
          if( m_flags & P_TALKING )
            {
              if( m_currentDevice!=NULL ) m_currentDevice->untalk();

              m_currentDevice = NULL;
              m_flags &= ~P_TALKING;
            }
#ifdef IEC_FP_HYPRALOAD
          else if( m_flags & P_LISTENING )
            {
              // Hypra-Load sends LISTEN->DATA->UNTALK when transmitting
              // the final M-E command after uploading data. Also, it expects DATA=LOW
              // within 3us after setting ATN low again following the M-E command.
              // While the atnRequest() function does pull DATA low quickly, especially when
              // run in an interrupt, it is not always guaranteed within 3us. To avoid problems,
              // we just keep DATA low already after this UNTALK command
              if( m_currentDevice!=NULL ) { m_currentDevice->unlisten(); dataIdleState = LOW; }

              m_currentDevice = NULL;
              m_flags &= ~P_LISTENING;
            }
#endif
        }
      else if( (m_primary & 0xE0)==0x20 )
        {
          IECDevice *dev = findDevice(m_primary & 0x1F);
          if( dev!=NULL )
            {
              // we were told to listen - note that for CLOSE
              // (secondary=0xEx) the listen() call was aready made above
              selectCurrentDevice(dev);
              if( (m_secondary & 0xF0)!=0xE0 ) m_currentDevice->listen(m_secondary);
              m_flags &= ~P_TALKING;
              m_flags |= P_LISTENING;
#ifdef IEC_FP_FAST_SERIAL
              if( m_hostFast && dev->isFastLoaderEnabled(IEC_FP_FAST_SERIAL) ) dev->m_flFlags |= S_FAST_SERIAL;
              m_fastAnswer = true;
#endif
#ifdef IEC_FP_DOLPHIN
              // see comments in function receiveDolphinByte
              if( m_secondary==0x61 ) m_bufferCtr = 2*PARALLEL_PREBUFFER_BYTES;
#endif
              // set DATA=0 ("I am here")
              writePinDATA(LOW);
            }
        }
      else if( (m_primary & 0xE0)==0x40 )
        {
          IECDevice *dev = findDevice(m_primary & 0x1F);
          if( dev!=NULL  )
            {
              // we were told to talk
              selectCurrentDevice(dev);
#ifdef IEC_FP_JIFFY
              if( (m_currentDevice->m_flFlags & S_JIFFY_DETECTED)!=0 && m_secondary==0x61 )
                {
                  // in JiffyDOS, secondary 0x61 when talking enables "block transfer" mode
                  m_secondary = 0x60;
                  m_currentDevice->m_flFlags |= S_JIFFY_BLOCK;
                }
#endif        
#ifdef IEC_FP_FAST_SERIAL
              if( m_hostFast && dev->isFastLoaderEnabled(IEC_FP_FAST_SERIAL) ) dev->m_flFlags |= S_FAST_SERIAL;
#endif
              m_currentDevice->talk(m_secondary);
              m_flags &= ~P_LISTENING;
              m_flags |= P_TALKING;
#if defined(IEC_FP_DOLPHIN) || defined(IEC_FP_SPEEDDOS)
              // see comments in function transmitDolphinByte/transmitSpeedDosByte
              if( m_secondary==0x60 ) m_bufferCtr = 0;
#endif
              // wait for bus master to set CLK=1 (and DATA=0) for role reversal
              if( waitPinCLK(HIGH) )
                {
                  // now set CLK=0 and DATA=1
                  writePinCLK(LOW);
                  writePinDATA(HIGH);
                  
                  // wait 80us before transmitting first byte of data
                  delayMicrosecondsISafe(80);
                  m_timeoutDuration = 0;
                }
            }
        }
          
      if( !(m_flags & (P_LISTENING | P_TALKING)) )
        {
          // we're neither listening nor talking => release CLK/DATA
          writePinCLK(HIGH);
          writePinDATA(dataIdleState);
        }
    }
  else
    {
      // either we were not addressed or there was an error receiving the primary address
      delayMicrosecondsISafe(150);
      writePinCLK(HIGH);
      writePinDATA(HIGH);
      if( !waitAtnRelease() ) { interrupts(); return; }
      m_flags &= ~P_ATN;

      // if someone else was told to start talking then we must stop
      if( (m_primary & 0xE0)==0x40 ) m_flags &= ~P_TALKING;

      // allow ATN to pull DATA low in hardware
      writePinCTRL(LOW);
    }

  if( !(m_flags & (P_LISTENING | P_TALKING)) )
    {
      // we're neither listening nor talking
      // => allow the interrupt handler to call atnRequest() again, otherwise on
      // some platforms a long low-priority interrupt (e.g. WiFi interrupt on ESP32)
      // could cause us to fail to react in time to a subsequent ATN high->low edge
      // Note that such interrupts are likely to occur right here after we allow
      // interrupts again because they have been queued up during the time we were
      // in this function.
      m_inTask = false;
    }

  interrupts();
}


void IECBusHandler::handleFastLoadProtocols()
{
  if( m_currentDevice!=NULL )
    {
      uint8_t protocol = m_currentDevice->m_flProtocol;
      if( protocol != IEC_FL_PROT_NONE )
        {
          uint8_t loader = protocol >> 3;
          protocol &= 0x07;
          m_region.load(loaderImage(loader));

#ifdef IEC_FP_DOLPHIN
          // ------------------ DolphinDos burst transmit handling -------------------
          
          if( (loader==IEC_FP_DOLPHIN) && (protocol==IEC_FL_PROT_LOAD) && (micros()-m_timeoutStart)>m_timeoutDuration && !readPinDATA() )
            {
              // if we are in burst transmit mode, give other devices 200us to release
              // the DATA line and wait for the host to pull DATA LOW

              // pull CLK line LOW (host should have released it by now)
              writePinCLK(LOW);
              
              if( m_currentDevice->m_flFlags & S_DOLPHIN_BURST_ENABLED )
                {
                  // transmit data in burst mode
                  transmitDolphinBurst();
                  
                  // close the file (usually the host sends these but not in burst mode)
                  m_currentDevice->listen(0xE0);
                  m_currentDevice->unlisten();
                  
                  // check whether ATN has been asserted and handle if necessary
                  if( !readPinATN() ) atnRequest();
                }
              else
                {
                  // switch to regular transmit mode
                  m_flags = P_TALKING;
                  m_currentDevice->m_flFlags |= S_DOLPHIN_DETECTED;
                  m_secondary = 0x60;
                }
              
              m_currentDevice->m_flProtocol = IEC_FL_PROT_NONE;
            }

          // ------------------ DolphinDos burst receive handling -------------------
          
          if( (loader==IEC_FP_DOLPHIN) && (protocol==IEC_FL_PROT_SAVE) && (micros()-m_timeoutStart)>m_timeoutDuration && !readPinCLK() )
            {
              // if we are in burst receive mode, wait 500us to make sure host has released CLK after 
              // sending "XZ" burst request (Dolphin kernal ef82), and wait for it to pull CLK low again
              // (if we don't wait at first then we may read CLK=0 already before the host has released it)

              if( m_currentDevice->m_flFlags & S_DOLPHIN_BURST_ENABLED )
                {
                  // transmit data in burst mode
                  receiveDolphinBurst();
          
                  // check whether ATN has been asserted and handle if necessary
                  if( !readPinATN() ) atnRequest();
                }
              else
                {
                  // switch to regular receive mode
                  m_flags = P_LISTENING;
                  m_currentDevice->m_flFlags |= S_DOLPHIN_DETECTED;
                  m_secondary = 0x61;

                  // see comment in function receiveDolphinByte
                  m_bufferCtr = (2*PARALLEL_PREBUFFER_BYTES)-m_bufferCtr;

                  // signal NOT ready to receive
                  writePinDATA(LOW);
                }

              m_currentDevice->m_flProtocol = IEC_FL_PROT_NONE;
            }
#endif

#ifdef IEC_FP_SPEEDDOS
          // ------------------ SpeedDos burstload transfer handling -------------------

          if( (loader==IEC_FP_SPEEDDOS) && (protocol==IEC_FL_PROT_LOAD) )
            {
              transmitSpeedDosFile();

              // either end-of-data or transmission error => we are done
              writePinCLK(HIGH);
              writePinDATA(HIGH);
        
              // close the file (usually the host sends these but not in burst mode)
              m_currentDevice->listen(0xE0);
              m_currentDevice->unlisten();
            
              // check whether ATN has been asserted and handle if necessary
              if( !readPinATN() ) atnRequest();

              m_currentDevice->m_flProtocol = IEC_FL_PROT_NONE;
            }
#endif

#ifdef IEC_FP_EPYX
          // ------------------ Epyx FastLoad transfer handling -------------------
      
          if( (loader==IEC_FP_EPYX) && (protocol==IEC_FL_PROT_HEADER) && readPinDATA() )
            {
              m_currentDevice->m_flProtocol = IEC_FL_PROT_NONE;
              if( !receiveEpyxHeader() )
                {
                  // transmission error
                  writePinCLK(HIGH);
                  writePinDATA(HIGH);
                }
            }
          else if( (loader==IEC_FP_EPYX) && (protocol==IEC_FL_PROT_LOAD) )
            {
              if( !transmitEpyxBlock() )
                {
                  // either end-of-data or transmission error => we are done
                  writePinCLK(HIGH);
                  writePinDATA(HIGH);

                  // close the file (was opened in receiveEpyxHeader)
                  m_currentDevice->listen(0xE0);
                  m_currentDevice->unlisten();

                  // no more data to send
                  m_currentDevice->m_flProtocol = IEC_FL_PROT_NONE;
                }
            }
#ifdef IEC_FP_EPYX_SECTOROPS
          else if( (loader==IEC_FP_EPYX) && (protocol==IEC_FL_PROT_SECTOR) )
            {
              if( !finishEpyxSectorCommand() )
                {
                  // either no more operations or transmission error => we are done
                  writePinCLK(HIGH);
                  writePinDATA(HIGH);

                  // no more sector operations
                  m_currentDevice->m_flProtocol = IEC_FL_PROT_NONE;
                }
            }
#endif
#endif

#ifdef IEC_FP_HYPRALOAD
          // ------------------ HypraLoad transfer handling -------------------

          if( (loader==IEC_FP_HYPRALOAD) && (protocol==IEC_FL_PROT_LOAD) && (micros()-m_timeoutStart)>m_timeoutDuration && !readPinATN() )
            {
              if( !transmitHypraLoadBlock() )
                {
                  // either end-of-data or transmission error => we are done
                  writePinCLK(HIGH);
                  writePinDATA(HIGH);

                  // close the file (HypraLoad does not send an explicit CLOSE after load finishes)
                  m_currentDevice->listen(0xE0);
                  m_currentDevice->unlisten();

                  // no more data to send
                  m_currentDevice->m_flProtocol = IEC_FL_PROT_NONE;
                }
            }
#endif

#ifdef IEC_FP_TURBODISK
          // ------------------ Turbodisk transfer handling -------------------

          if( (loader==IEC_FP_TURBODISK) && (protocol==IEC_FL_PROT_LOAD) )
            {
              if( !transmitTurbodiskBlock() )
                {
                  // either end-of-data or transmission error => we are done
                  writePinCLK(HIGH);
                  writePinDATA(HIGH);

                  // close the file (Turbodisk sends no CLOSE of its own)
                  m_currentDevice->listen(0xE0);
                  m_currentDevice->unlisten();

                  m_currentDevice->m_flProtocol = IEC_FL_PROT_NONE;
                }
            }
#endif

#ifdef IEC_FP_FC3
          // ------------------ Final Cartridge 3 transfer handling -------------------

          if( (loader==IEC_FP_FC3) && (protocol==IEC_FL_PROT_LOAD) && ((m_timeoutDuration==0) || (micros()-m_timeoutStart)>m_timeoutDuration) )
            {
              m_timeoutDuration = 0;
              if( transmitFC3Block()!=1 )
                {
                  // either end-of-data or transmission error => we are done
                  m_currentDevice->m_flProtocol = IEC_FL_PROT_NONE;
                }
            }
          else if( (loader==IEC_FP_FC3) && (protocol==IEC_FL_PROT_LOADIMG) && ((m_timeoutDuration==0) || (micros()-m_timeoutStart)>m_timeoutDuration) )
            {
              m_timeoutDuration = 0;
              if( transmitFC3ImageBlock()!=1 )
                {
                  // either end-of-data or transmission error => we are done
                  m_currentDevice->m_flProtocol = IEC_FL_PROT_NONE;
                }
            }
          else if( (loader==IEC_FP_FC3) && (protocol==IEC_FL_PROT_SAVE) && ((m_timeoutDuration==0) || (micros()-m_timeoutStart)>m_timeoutDuration) )
            {
              int8_t res = receiveFC3Block();
              if( res!=1 )
                {
                  // either no more operations or transmission error => we are done
                  writePinCLK(HIGH);
                  writePinDATA(HIGH);
                  m_currentDevice->m_flProtocol = IEC_FL_PROT_NONE;

                  // close the file (usually the host sends these but not after fast-save)
                  m_currentDevice->listen(0xE1);
                  m_currentDevice->unlisten();
                }
            }
#endif

#ifdef IEC_FP_AR6
          // ------------------ Action Replay 6 transfer handling -------------------

          if( (loader==IEC_FP_AR6) && (protocol==IEC_FL_PROT_LOAD || protocol==IEC_FL_PROT_LOADIMG) &&
              ((m_timeoutDuration==0) || (micros()-m_timeoutStart)>m_timeoutDuration) )
            {
              m_timeoutDuration = 0;

              // use AR3 protocol for LOADIMG (we support AR3 stand-alone LOADER, not AR6)
              int8_t res = transmitAR6Block(protocol==IEC_FL_PROT_LOAD);
              if( res!=1 )
                {
                  // either end-of-data or transmission error => we are done
                  writePinCLK(HIGH);
                  writePinDATA(HIGH);
                  m_currentDevice->m_flProtocol = IEC_FL_PROT_NONE;

                  if( res<0 )
                    {
                      // close the file (usually the host sends these but not if the transfer was interrupted)
                      m_currentDevice->listen(0xE0);
                      m_currentDevice->unlisten();
                    }
                }
            }
          else if( (loader==IEC_FP_AR6) && (protocol==IEC_FL_PROT_SAVE) && ((m_timeoutDuration==0) || (micros()-m_timeoutStart)>m_timeoutDuration) )
            {
              if( receiveAR6Block()!=1 )
                {
                  // either no more blocks or transmission error => we are done
                  writePinCLK(HIGH);
                  writePinDATA(HIGH);
                  m_currentDevice->m_flProtocol = IEC_FL_PROT_NONE;
                }
            }
#endif
        }
    }
}


// We may have been too busy to see CLK low (the host then releases it after 1ms and
// waits for us with DATA low, set in atnRequest), so don't wait for it indefinitely.
#define IEC_ATN_CLK_LOW_TIMEOUT 5000

bool IECBusHandler::atnHostReady()
{
  return m_atnClkLowSeen || (micros()-m_timeoutStart)>IEC_ATN_CLK_LOW_TIMEOUT;
}


// Get the timed code for the current device's protocol into the shared region.
// Called right before the device is asked for data, which may take milliseconds:
// the computer waits, the interrupt answers ATN, and task() checks P_ATN again
// before it moves a byte.
// protocol is one reading of the device's m_flFlags. The byte routine is chosen by
// the same reading: the console can clear a flag while the device looks for data.
void IECBusHandler::loadTransferImage(uint8_t protocol)
{
  m_region.load(iecTransferImage((protocol & (S_JIFFY_DETECTED|S_JIFFY_BLOCK))!=0,
                                 (protocol & S_FAST_SERIAL)!=0,
                                 (protocol & S_DOLPHIN_DETECTED)!=0,
                                 (protocol & S_SPEEDDOS_DETECTED)!=0));
}


void IECBusHandler::task()
{
  // While host mode waits for the bus or drives it, the lines and the shared code
  // region are not ours.
  if( !m_gate.enterBus() ) return;
  busPass();

  // call "task" function for attached devices (may run a whole fast loader session)
  if( m_enabled )
    for(uint8_t i=0; i<m_numDevices; i++)
      m_devices[i]->task();

  // A loader's code stays only as long as its transfer does: ATN, an error or the
  // end of a session brings standard serial back.
  if( iecIsLoaderImage(m_region.current()) &&
      (m_currentDevice==NULL || m_currentDevice->m_flProtocol==IEC_FL_PROT_NONE) )
    m_region.load(IECImage::Standard);

  m_gate.leaveBus();
}


// One look at the bus: RESET, ATN, then what the current device has to do.
// Runs between enterBus() and leaveBus(), so host mode cannot start under it.
void IECBusHandler::busPass()
{
  // ------------------ check for activity on RESET pin -------------------
  // Checked even while disabled (after end()/sleep): a RESET-line transition
  // returns the bus to its default enabled state, the same way a real drive
  // responds to the C64's reset line regardless of its own power state.

  if( readPinRESET() )
    {
      m_resetLowActive = false;
      m_flags |= P_RESET;
    }
  else if( (m_flags & P_RESET)!=0 && !isResetPinIdle() )
    {
      // falling edge on RESET pin
      m_currentDevice = NULL;
      m_flags = 0;
      m_hostFast = false;
      m_atnStuck = false;
      m_atnHighSince = 0;
      m_region.load(IECImage::Standard);

      // release CLK and DATA, allow ATN to pull DATA low in hardware
      writePinCLK(HIGH);
      writePinDATA(HIGH);
      writePinCTRL(LOW);

      if( !m_enabled )
        {
          // bus was end()'d -- RESET brings it back to its default enabled
          // state, including re-arming the ATN interrupt end() tore down
          m_enabled = true;
          attachATNInterrupt();
        }

      // A RESET is what ends bus-exclusive mode. Clear it BEFORE the reset
      // calls below, because those are what restore each device's persisted
      // enabled flag -- clearing afterwards would leave the slept ones off.
      m_exclusiveDevice = NULL;

      // all numbers before the first reset(): two devices may have swapped
      for(uint8_t i=0; i<m_numDevices; i++)
        m_devices[i]->m_devnr = m_devices[i]->m_configuredDevnr;

      // call "reset" function for attached devices
      for(uint8_t i=0; i<m_numDevices; i++)
        m_devices[i]->reset();
    }

  // ------------------ check for activity on ATN pin -------------------
  // don't do anything else if the bus hasn't been begin()'d, or is end()'d
  // and hasn't seen a RESET-line transition yet (handled above)
  if( !m_enabled ) return;

  watchFastSerial();

  // A host that holds ATN low while stopped (for example after a Krill
  // transfer timed out) must not look like a new ATN request on every pass.
  // Re-arm only after ATN has been released for 1 ms.
  if( m_atnStuck )
    {
      if( readPinATN() )
        {
          uint32_t now = micros();
          if( m_atnHighSince==0 ) m_atnHighSince = now ? now : 1;
          else if( (uint32_t)(now - m_atnHighSince) > 1000UL )
            { m_atnStuck = false; m_atnHighSince = 0; }
        }
      else
        m_atnHighSince = 0;
    }

  // prevent interrupt handler from calling atnRequest()
  m_inTask = true;

  if( !m_atnStuck && !(m_flags & P_ATN) && !readPinATN() )
    {
      // falling edge on ATN (bus master addressing all devices)
      atnRequest();
    } 

  // The host pulls ATN low and then CLK low. The VIC-20 kernal does this with
  // interrupts enabled ($EE3D, $EE40), so an interrupt between the two leaves ATN
  // low and CLK high for the length of the handler (measured up to 1.6ms with a
  // key held down). That looks just like the host releasing CLK to send the first
  // byte, so only accept CLK high once CLK has been seen low (see atnHostReady).
  if( (m_flags & P_ATN)!=0 && !readPinCLK() ) m_atnClkLowSeen = true;

#ifdef ESP_PLATFORM
  // see comment in atnRequest function
  if( !m_atnStuck && (m_flags & P_ATN)!=0 && !readPinATN() &&
      (m_timeoutStart==0xFFFFFFFF ? (m_timeoutStart=micros(),false) : (micros()-m_timeoutStart)>100) &&
      readPinCLK() && atnHostReady() )
#else
  if( !m_atnStuck && (m_flags & P_ATN)!=0 && !readPinATN() && (micros()-m_timeoutStart)>100 && readPinCLK() && atnHostReady() )
#endif
    {
      // we are under ATN, have waited 100us and the host has released CLK
      handleATNSequence();

      if( (m_flags & P_LISTENING)!=0 )
        {
          // a device is supposed to listen, check if it can accept data
          // (meanwhile allow atnRequest to be called in interrupt)
          m_inTask = false;
          m_currentDevice->task();
          bool canWrite = (m_currentDevice->canWrite()!=0);
          m_inTask = true;

          if( (m_flags & P_ATN)==0 && !canWrite )
            {
              // device can't accept data => signal error by releasing DATA line
              writePinDATA(HIGH);
              m_flags |= P_DONE;
            }
        }
    }
  else if( (m_flags & P_ATN)!=0 && readPinATN() )
    {
      // host has released ATN
      m_flags &= ~P_ATN;

      // ATN was released before handleATNSequence() ran, i.e. no address byte
      // was received (e.g. ATN glitched low while the host powers up, or we
      // missed the sequence entirely). atnRequest() pulled DATA low ("I am
      // here") and disabled the hardware ATN->DATA path; if no transaction is
      // in progress nothing else will release DATA, leaving it latched low on
      // an idle bus and wedging hosts that poll for bus-free before starting
      // a transfer => restore the idle bus state
      if( (m_flags & (P_LISTENING|P_TALKING))==0 )
        {
          writePinCLK(HIGH);
          writePinDATA(HIGH);
        }

      // allow ATN to pull DATA low in hardware
      writePinCTRL(LOW);
    }

  // ------------------ fast-load protocol handling -------------------

  handleFastLoadProtocols();

  // ------------------ receiving data -------------------

  if( (m_flags & (P_ATN|P_LISTENING|P_DONE))==P_LISTENING && (m_currentDevice!=NULL) )
    {
     // we are not under ATN, are in "listening" mode and not done with the transaction

      // check if we can write (also gives devices a chance to
      // execute time-consuming tasks while bus master waits for ready-for-data)
      const uint8_t protocol = m_currentDevice->m_flFlags;
      m_inTask = false;
      loadTransferImage(protocol);
      int8_t numData = m_currentDevice->canWrite();
      m_inTask = true;

      if( m_flags & P_ATN )
        { 
         // a falling edge on ATN happened while we were stuck in "canWrite"
        }
#ifdef IEC_FP_JIFFY
      else if( (protocol & S_JIFFY_DETECTED)!=0 && numData>=0 )
        {
          // receiving under JiffyDOS protocol
          if( !receiveJiffyByte(numData>0) )
            {
              // receive failed => release DATA 
              // and stop listening.  This will signal
              // an error condition to the sender
              writePinDATA(HIGH);
              m_flags |= P_DONE;
            }
          }
#endif
#ifdef IEC_FP_FAST_SERIAL
      else if( (protocol & S_FAST_SERIAL)!=0 && numData>=0 )
        {
          // receiving under Fast Serial
          if( !readPinCLK() )
            { /* CLK is still low => sender is not ready yet */ }
          else if( !receiveFastByte(numData>0) )
            {
              // standard bytes from here on, unless this was only the next ATN
              if( readPinATN() ) m_hostFast = false;
              m_flags |= P_DONE;
            }
        }
#endif
#ifdef IEC_FP_DOLPHIN
      else if( (protocol & S_DOLPHIN_DETECTED)!=0 && numData>=0 )
        {
          // receiving under DolphinDOS protocol
          if( !readPinCLK() )
            { /* CLK is still low => sender is not ready yet */ }
          else if( !receiveDolphinByte(numData>0) )
            {
              // receive failed => release DATA 
              // and stop listening.  This will signal
              // an error condition to the sender
              writePinDATA(HIGH);
              m_flags |= P_DONE;
            }
        }
#endif
#ifdef IEC_FP_SPEEDDOS
      else if( (protocol & S_SPEEDDOS_DETECTED)!=0 && numData>=0 )
        {
          // receiving under SpeedDos protocol
          if( !readPinCLK() )
            { /* CLK is still low => sender is not ready yet */ }
          else if( !receiveSpeedDosByte(numData>0) )
            {
              // receive failed => release DATA 
              // and stop listening.  This will signal
              // an error condition to the sender
              writePinDATA(HIGH);
              m_flags |= P_DONE;
            }
        }
#endif
      else if( numData>=0 && readPinCLK() )
        {
          // canWrite() result was non-negative
          // CLK high signals sender is ready to transmit
          if( !receiveIECByte(numData>0) )
            {
              // receive failed => transaction is done
              m_flags |= P_DONE;
            }
        }
    }

  // ------------------ transmitting data -------------------

  if( (m_flags & (P_ATN|P_TALKING|P_DONE))==P_TALKING && (m_currentDevice!=NULL) )
  {
    // we are not under ATN, are in "talking" mode and not done with the transaction
    const uint8_t protocol = m_currentDevice->m_flFlags;

#ifdef IEC_FP_JIFFY
    if( (protocol & S_JIFFY_BLOCK)!=0 )
      {
        // JiffyDOS block transfer mode
        m_inTask = false;
        loadTransferImage(protocol);
        uint8_t numData = m_currentDevice->read(m_buffer, m_bufferSize);
        m_inTask = true;

        // delay to make sure receiver sees our CLK LOW and enters "new data block" state.
        // If a possible VIC "bad line" occurs right after reading bits 6+7 it may take
        // the receiver up to 160us after reading bits 6+7 (at FB71) to checking for CLK low (at FB54).
        // If we make it back into transmitJiffyBlock() during that time period
        // then we may already set CLK HIGH again before receiver sees the CLK LOW, 
        // preventing the receiver from going into "new data block" state
        while( (micros()-m_timeoutStart)<175 );

        if( (m_flags & P_ATN) || !readPinATN() || !transmitJiffyBlock(m_buffer, numData) )
          {
            // either a transmission error, no more data to send or falling edge on ATN
            m_flags |= P_DONE;
          }
        else
          {
            // remember time when previous transmission finished
            m_timeoutStart = micros();
          }
      }
    else
#endif
      {
        // check if we can read (also gives devices a chance to
        // execute time-consuming tasks while bus master waits for ready-to-send)
        m_inTask = false;

        // An ATN edge that arrived since task() last looked was taken by the
        // interrupt handler while m_inTask was set, so it did nothing, and the
        // edge will not interrupt again. canRead() can take milliseconds: if we
        // are not holding CLK low (after EOI) the host starts its command byte
        // without us and our late "I am here" (DATA low) lands in the middle of
        // it. JiffyDOS takes DATA low before the last bit as a device answering
        // and waits for DATA high with no timeout while we wait for CLK high.
        if( m_atnInterrupt!=NOT_AN_INTERRUPT && !readPinATN() && !(m_flags & P_ATN) ) { noInterrupts(); atnRequest(); interrupts(); }

        loadTransferImage(protocol);
        m_dbgStage = 6;
        int8_t numData = m_currentDevice->canRead();
        m_dbgStage = 0;
        m_inTask = true;

        if( m_flags & P_ATN )
          {
            // a falling edge on ATN happened while we were stuck in "canRead"
          }
        else if( (micros()-m_timeoutStart)<m_timeoutDuration || numData<0 )
          {
            // either timeout not yet met or canRead() returned a negative value => do nothing
          }
#ifdef IEC_FP_JIFFY
        else if( (protocol & S_JIFFY_DETECTED)!=0 )
          {
            // JiffyDOS byte-by-byte transfer mode
            if( !transmitJiffyByte(numData) )
              {
                // either a transmission error, no more data to send or falling edge on ATN
                m_flags |= P_DONE;
              }
          }
#endif
#ifdef IEC_FP_FAST_SERIAL
        else if( (protocol & S_FAST_SERIAL)!=0 )
          {
            // Fast Serial
            if( transmitFastByte(numData) )
              {
                m_timeoutStart = micros();
                m_timeoutDuration = 0;
              }
            else
              {
                // either a transmission error, no more data to send or falling edge on ATN
                if( readPinATN() ) m_hostFast = false;
                m_flags |= P_DONE;
              }
          }
#endif
#ifdef IEC_FP_DOLPHIN
        else if( (protocol & S_DOLPHIN_DETECTED)!=0 )
          {
            // DolphinDOS byte-by-byte transfer mode
            if( !transmitDolphinByte(numData) )
              {
                // either a transmission error, no more data to send or falling edge on ATN
                writePinCLK(HIGH);
                m_flags |= P_DONE;
              }
          }
#endif
#ifdef IEC_FP_SPEEDDOS
        else if( (protocol & S_SPEEDDOS_DETECTED)!=0 )
          {
            // SpeedDOS byte-by-byte transfer mode
            if( !transmitSpeedDosByte(numData) )
              {
                // either a transmission error, no more data to send or falling edge on ATN
                writePinCLK(HIGH);
                m_flags |= P_DONE;
              }
          }
#endif
        else
          {
            // regular IEC transfer
            if( transmitIECByte(numData) )
              {
                // delay before next transmission ("between bytes time")
                m_timeoutStart = micros();
                m_timeoutDuration = 200;
              }
            else
              {
                // either a transmission error, no more data to send or falling edge on ATN
                m_flags |= P_DONE;
              }
          }
      }
  }

  // allow the interrupt handler to call atnRequest() again
  m_inTask = false;

  // if ATN is low and we don't have P_ATN then we missed the falling edge,
  // make sure to process it before we leave
  if( m_atnInterrupt!=NOT_AN_INTERRUPT && !m_atnStuck && !readPinATN() && !(m_flags & P_ATN) ) { noInterrupts(); atnRequest(); interrupts(); }
}



// "iec reset": zero the diagnostic counters and put the lines back where
// begin() leaves them - CLK, DATA and the split SRQ/ATN/RESET outputs
// released, ATN->DATA hardware coupling on. Called from the console task, so
// it touches only the pins and the counters: m_flags belongs to task() on the
// IEC core (see end()).
void IECBusHandler::debugReset()
{
  m_dbgStage = 0;
  m_dbgBytes = 0;
  m_dbgTimeouts = 0;
  m_dbgLastWaitWanted = 0;
  m_dbgLastWaitCond = 0;
  clearHandProbe();
  m_jiffyStats = {};

  writePinCLK(HIGH);
  writePinDATA(HIGH);

#if defined(IEC_USE_INVERTED_LINE_DRIVERS)
  const uint8_t released = LOW;
#else
  const uint8_t released = HIGH;
#endif
#if defined(IEC_USE_SRQ_LINE_DRIVER)
#ifdef IEC_SPLIT_SRQ
  if( m_pinSRQout<0xFF ) digitalWrite(m_pinSRQout, released);
#else
  if( m_pinSRQ<0xFF ) digitalWrite(m_pinSRQ, released);
#endif
#endif
#ifdef IEC_SPLIT_ATN
  if( m_pinATNout<0xFF ) digitalWrite(m_pinATNout, released);
#endif
#ifdef IEC_SPLIT_RESET
  if( m_pinRESETout<0xFF ) digitalWrite(m_pinRESETout, released);
#endif
  (void)released;

  writePinCTRL(LOW);
}

static const char *debugStageName(uint8_t stage)
{
  switch( stage )
    {
    case 0:  return "idle";
    case 1:  return "IEC wait ready-to-receive (DATA high)";
    case 2:  return "IEC EOI wait ack (DATA low)";
    case 3:  return "IEC EOI wait release (DATA high)";
    case 4:  return "IEC sending bits";
    case 5:  return "IEC wait byte ack (DATA low)";
    case 6:  return "in device canRead()";
    case 11: return "JiffyDOS wait ready (DATA high)";
    case 12: return "JiffyDOS sending";
    case 13: return "JiffyDOS wait done (DATA low)";
    default: return "unknown";
    }
}

static const char *debugCondName(uint8_t cond)
{
  switch( cond )
    {
    case TC_NONE:      return "none";
    case TC_DATA_LOW:  return "DATA low";
    case TC_DATA_HIGH: return "DATA high";
    case TC_CLK_LOW:   return "CLK low";
    case TC_CLK_HIGH:  return "CLK high";
    default:           return "unknown";
    }
}

void IECBusHandler::debugState(char *buf, int len)
{
  uint8_t stage = m_dbgStage;   // read once: it can change under us
  snprintf(buf, len, "stage[%u %s] bytes[%lu] ATN[%d] CLK[%d] DATA[%d] SRQ[%d] flags[%02X] timeouts[%lu] last[%u us waiting for %s]",
           stage, debugStageName(stage), (unsigned long)m_dbgBytes,
           readPinATN() ? 1 : 0, readPinCLK() ? 1 : 0, readPinDATA() ? 1 : 0, readPinSRQ() ? 1 : 0, m_flags,
           (unsigned long)m_dbgTimeouts, m_dbgLastWaitWanted, debugCondName(m_dbgLastWaitCond));
}
