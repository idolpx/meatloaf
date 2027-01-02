// -----------------------------------------------------------------------------
// Copyright (C) 2023 David Hansel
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
//
// JiffyDOS
//
// These are IECBusHandler member functions living in their own translation
// unit. Everything they need from the bus handler -- the timer macros, the
// inline pin accessors and the state flags -- comes from
// IECBusHandlerInternal.h.
// -----------------------------------------------------------------------------

//
// https://github.com/MEGA65/open-roms/blob/master/doc/Protocol-JiffyDOS.md
// http://www.nlq.de/
// http://www.baltissen.org/newhtm/sourcecodes.htm
// https://www.amigalove.com/viewtopic.php?t=1734
// https://ar.c64.org/rrwiki/images/4/48/The_Transactor_Vol09_03_1989_Feb_JD_review.pdf
// https://web.archive.org/web/20090826145226/http://home.arcor.de/jochen.adler/ajnjil-t.htm
// https://web.archive.org/web/20220423162959/https://sites.google.com/site/h2obsession/CBM/C128/JiffySoft128
// https://web.archive.org/web/20090211031551/http://hem.passagen.se/harlekin/jiffy1.doc
// https://www.c64-wiki.com/wiki/SJLOAD
// https://github.com/mist64/cbmbus_doc/blob/cb021f3454b499c579c265859ce67ba99e85652b/7%20JiffyDOS.md
// https://ar.c64.org/rrwiki/images/4/48/The_Transactor_Vol09_03_1989_Feb_JD_review.pdf
// https://c65gs.blogspot.com/2023/10/hardware-accelerated-iec-serial.html?m=0
// https://c65gs.blogspot.com/2023/12/hardware-accelerated-iec-serial.html?m=0
// https://c65gs.blogspot.com/2024/01/hardware-accelerated-iec-serial-bus.html?m=0
// https://c65gs.blogspot.com/2024/01/hardware-accelerated-iec-controller.html?m=0
//

// https://retrocomputing.stackexchange.com/questions/14071/what-are-my-options-for-fast-bidirectional-transfer-between-a-c64-and-a-1541?rq=1
//
// ltransferbyte:
//     nop     ; timing critical section
//     nop
//     nop
//     nop
//     lda #$03
//     ldx #$23
//     stx $dd00   ; data=active,clock=inactive,ATN=inactive
//     bit $dd00
//     bvc lloadinnerloop  ; branch if 1541 sets clock active (needs to load next block)
//     nop
//     sta $dd00   ; set data inactive
//     lda $dd00   ; read bits 1/0
//     nop
//     lsr
//     lsr
//     eor $dd00   ; read bits 3/2
//     bit $00     ; burn cycles
//     lsr
//     lsr
//     eor $dd00   ; read bits 5/4
//     bit $00     ; burn cycles
//     lsr
//     lsr
//     eor $dd00   ; read bits 7/6
//     eor #$03
//     sta ($ae),y ; store byte
//     inc $ae     ; load address lo
//     bne ltransferbyte
//     inc $af     ; load address hi
//     jmp ltransferbyte
//

#include "../IECBusHandlerInternal.h"

#ifdef IEC_FP_JIFFY

// ------------------------------------  JiffyDos support routines  ------------------------------------  

bool IEC_IMAGE_CODE(jiffy, IECBusHandler::receiveJiffyByte)(bool canWriteOk)
{
  uint8_t data = 0;
  JDEBUG1();
  timer_init();
  timer_reset();

  noInterrupts(); 

  // signal "ready" by releasing DATA
  writePinDATA(HIGH);

  // wait (indefinitely) for either CLK high ("ready-to-send") or ATN low
  // NOTE: this must be in a blocking loop since the sender starts transmitting
  // the byte immediately after setting CLK high. If we exit the "task" function then
  // we may not get back here in time to receive.
  beginLongWait();
  while( !digitalReadFastExtIEC(m_pinCLK, m_regCLKread, m_bitCLK) && digitalReadFastExtIEC(m_pinATN, m_regATNread, m_bitATN) )
#if defined(ESP_PLATFORM) && !defined(MEATLOAF_VICE)
    if( !timer_less_than(IWDT_FEED_TIME) )
      {
        // briefly enable interrupts to "feed" the WDT, otherwise we'll get re-booted
        interrupts(); noInterrupts();
        timer_reset();
      }
#else
    {}
#endif
  endLongWait();

  // start timer (on AVR, lag from CLK high to timer start is between 700...1700ns)
  timer_start();
  JDEBUG0();

  // abort if ATN low. Raw read here: ATN low is also how the computer ends the
  // filename/fast-save transfer, and a delayed filtered abort makes the fixed
  // timing sampler decode one spurious byte (0x5C) before it sees ATN.
  if( !readPinATN() )
    { interrupts(); return false; }

  // bits 4+5 are set by sender 11 cycles after CLK HIGH (FC51)
  // wait until 14us after CLK
  timer_wait_until(14);
  
  JDEBUG1();
  if( !readPinCLK()  ) data |= bit(4);
  if( !readPinDATA() ) data |= bit(5);
  JDEBUG0();

  // bits 6+7 are set by sender 24 cycles after CLK HIGH (FC5A)
  // wait until 27us after CLK
  timer_wait_until(27);
  
  JDEBUG1();
  if( !readPinCLK()  ) data |= bit(6);
  if( !readPinDATA() ) data |= bit(7);
  JDEBUG0();

  // bits 3+1 are set by sender 35 cycles after CLK HIGH (FC62)
  // wait until 38us after CLK
  timer_wait_until(38);

  JDEBUG1();
  if( !readPinCLK()  ) data |= bit(3);
  if( !readPinDATA() ) data |= bit(1);
  JDEBUG0();

  // bits 2+0 are set by sender 48 cycles after CLK HIGH (FC6B)
  // wait until 51us after CLK
  timer_wait_until(51);

  JDEBUG1();
  if( !readPinCLK()  ) data |= bit(2);
  if( !readPinDATA() ) data |= bit(0);
  JDEBUG0();

  // sender sets EOI status 61 cycles after CLK HIGH (FC76)
  // wait until 64us after CLK
  timer_wait_until(64);

  // if CLK is high at this point then the sender is signaling EOI
  JDEBUG1();
  bool eoi = readPinCLK();

  // acknowledge receipt
  writePinDATA(LOW);

  // sender reads acknowledgement 80 cycles after CLK HIGH (FC82)
  // wait until 83us after CLK
  timer_wait_until(83);

  JDEBUG0();

  interrupts();

  if( canWriteOk )
    {
      // pass received data on to the device
      m_currentDevice->write(data, eoi);
    }
  else
    {
      // canWrite() reported an error
      return false;
    }
  
  return true;
}


bool IEC_IMAGE_CODE(jiffy, IECBusHandler::transmitJiffyByte)(uint8_t numData)
{
  uint8_t data = numData>0 ? m_currentDevice->peek() : 0;

  JDEBUG1();
  timer_init();
  timer_reset();

  noInterrupts();

  // signal "READY" by releasing CLK
  writePinCLK(HIGH);
  m_dbgStage = 11;
  
  // wait (indefinitely) for either DATA high ("ready-to-receive", FBCB) or ATN low
  // NOTE: this must be in a blocking loop since the receiver receives the data
  // immediately after setting DATA high. If we exit the "task" function then
  // we may not get back here in time to transmit.
  beginLongWait();
  while( !digitalReadFastExtIEC(m_pinDATA, m_regDATAread, m_bitDATA) && digitalReadFastExtIEC(m_pinATN, m_regATNread, m_bitATN) )
#if defined(ESP_PLATFORM) && !defined(MEATLOAF_VICE)
    if( !timer_less_than(IWDT_FEED_TIME) )
      {
        // briefly enable interrupts to "feed" the WDT, otherwise we'll get re-booted
        interrupts(); noInterrupts();
        timer_reset();
      }
#else
    {}
#endif
  endLongWait();

  // start timer (on AVR, lag from DATA high to timer start is between 700...1700ns)
  timer_start();
  JDEBUG0();

  // abort if ATN low
  if( !readPinATN() )
    { interrupts(); m_dbgStage = 0; return false; }

  m_dbgStage = 12;
  writePinCLK(data & bit(0));
  writePinDATA(data & bit(1));
  JDEBUG1();
  // bits 0+1 are read by receiver 16 cycles after DATA HIGH (FBD5)

  // wait until 16.5 us after DATA
  timer_wait_until(16.5);
  
  JDEBUG0();
  writePinCLK(data & bit(2));
  writePinDATA(data & bit(3));
  JDEBUG1();
  // bits 2+3 are read by receiver 26 cycles after DATA HIGH (FBDB)

  // wait until 27.5 us after DATA
  timer_wait_until(27.5);

  JDEBUG0();
  writePinCLK(data & bit(4));
  writePinDATA(data & bit(5));
  JDEBUG1();
  // bits 4+5 are read by receiver 37 cycles after DATA HIGH (FBE2)

  // wait until 39 us after DATA
  timer_wait_until(39);

  JDEBUG0();
  writePinCLK(data & bit(6));
  writePinDATA(data & bit(7));
  JDEBUG1();
  // bits 6+7 are read by receiver 48 cycles after DATA HIGH (FBE9)

  // wait until 50 us after DATA
  timer_wait_until(50);
  JDEBUG0();
      
  // numData:
  //   0: no data was available to read (error condition, discard this byte)
  //   1: this was the last byte of data
  //  >1: more data is available after this
  if( numData>1 )
    {
      // CLK=LOW  and DATA=HIGH means "at least one more byte"
      writePinCLK(LOW);
      writePinDATA(HIGH);
    }
  else
    {
      // CLK=HIGH and DATA=LOW  means EOI (this was the last byte)
      // CLK=HIGH and DATA=HIGH means "error"
      writePinCLK(HIGH);
      writePinDATA(numData==0);
    }

  // EOI/error status is read by receiver 59 cycles after DATA HIGH (FBEF)
  timer_wait_until(61);

  JDEBUG1();
  if( numData==1 )
    {
      // A VIC bad line can hold the receiver up for 40-43 cycles just before
      // it reads the status: keep signaling EOI that long. With DATA released
      // at 61us the receiver then read CLK=HIGH and DATA=HIGH ("error", ST $42),
      // threw the byte away, and we took its "done" for a byte delivered.
      // The receiver's "done" is DATA low too, so holding DATA does not hide it.
      timer_wait_until(110);
      writePinDATA(HIGH);    // make sure DATA is released after signaling EOI
      timer_wait_until(114); // give it time to settle
    }

  // receiver signals "done" by pulling DATA low (FBF2)
  // 63 cycles after initial DATA HIGH (FBF2)
  m_dbgStage = 13;
  if( !waitPinDATA(LOW) ) { interrupts(); return false; }
  JDEBUG0();

  interrupts();
  m_dbgStage = 0;

  if( numData>0 )
    {
      // success => discard transmitted byte (was previously read via peek())
      m_dbgBytes++;
      m_currentDevice->read();
      return true;
    }
  else
    return false;
}


bool IEC_IMAGE_CODE(jiffy, IECBusHandler::transmitJiffyBlock)(uint8_t *buffer, uint8_t numBytes)
{
  JDEBUG1();
  timer_init();

  // wait (indefinitely) until receiver is not holding DATA low anymore (FB07)
  // NOTE: this must be in a blocking loop since the receiver starts counting
  // up the EOI timeout immediately after setting DATA HIGH. If we had exited the 
  // "task" function then it might be more than 200us until we get back here
  // to pull CLK low and the receiver will interpret that delay as EOI.
  while( !readPinDATA() )
    if( !readPinATN() )
      { JDEBUG0(); return false; }

  // receiver will be in "new data block" state at this point,
  // waiting for us (FB0C) to release CLK
  if( numBytes==0 )
    {
      // nothing to send => signal EOI by keeping DATA high
      // and pulsing CLK high-low
      writePinDATA(HIGH);
      writePinCLK(HIGH);
      if( !waitTimeout(100) ) return false;
      writePinCLK(LOW);
      if( !waitTimeout(100) ) return false;
      JDEBUG0(); 
      return false;
    }

  // signal "ready to send" by pulling DATA low and releasing CLK
  writePinDATA(LOW);
  writePinCLK(HIGH);

  // delay to make sure receiver has seen DATA=LOW - even though receiver 
  // is in a tight loop (at FB0C), a VIC "bad line" may steal 40-50us.
  if( !waitTimeout(60) ) return false;

  noInterrupts();

  for(uint8_t i=0; i<numBytes; i++)
    {
      uint8_t data = buffer[i];

      // release DATA
      writePinDATA(HIGH);

      // stop and reset timer
      timer_stop();
      timer_reset();

      // signal READY by releasing CLK
      writePinCLK(HIGH);

      // make sure DATA has settled on HIGH
      // (receiver takes at least 19 cycles between seeing DATA HIGH [at FB3E] and setting DATA LOW [at FB51]
      // so waiting a couple microseconds will not hurt transfer performance)
      delayMicrosecondsISafe(2);

      // wait (indefinitely) for either DATA low (FB51) or ATN low
      // NOTE: this must be in a blocking loop since the receiver receives the data
      // immediately after setting DATA high. If we exit the "task" function then
      // we may not get back here in time to transmit.
      beginLongWait();
      while( digitalReadFastExtIEC(m_pinDATA, m_regDATAread, m_bitDATA) && digitalReadFastExtIEC(m_pinATN, m_regATNread, m_bitATN) )
#if defined(ESP_PLATFORM) && !defined(MEATLOAF_VICE)
        if( !timer_less_than(IWDT_FEED_TIME) )
          {
            // briefly enable interrupts to "feed" the WDT, otherwise we'll get re-booted
            interrupts(); noInterrupts();
            timer_reset();
          }
#else
        {}
#endif
      endLongWait();

      // start timer (on AVR, lag from DATA low to timer start is between 700...1700ns)
      timer_start();
      JDEBUG0();
      
      // abort if ATN low
      if( !readPinATN() )
        { interrupts(); return false; }

      // receiver expects to see CLK high at 4 cycles after DATA LOW (FB54)
      // wait until 6 us after DATA LOW
      timer_wait_until(6);

      JDEBUG0();
      writePinCLK(data & bit(0));
      writePinDATA(data & bit(1));
      JDEBUG1();
      // bits 0+1 are read by receiver 16 cycles after DATA LOW (FB5D)

      // wait until 17 us after DATA LOW
      timer_wait_until(17);
  
      JDEBUG0();
      writePinCLK(data & bit(2));
      writePinDATA(data & bit(3));
      JDEBUG1();
      // bits 2+3 are read by receiver 26 cycles after DATA LOW (FB63)

      // wait until 27 us after DATA LOW
      timer_wait_until(27);

      JDEBUG0();
      writePinCLK(data & bit(4));
      writePinDATA(data & bit(5));
      JDEBUG1();
      // bits 4+5 are read by receiver 37 cycles after DATA LOW (FB6A)

      // wait until 39 us after DATA LOW
      timer_wait_until(39);

      JDEBUG0();
      writePinCLK(data & bit(6));
      writePinDATA(data & bit(7));
      JDEBUG1();
      // bits 6+7 are read by receiver 48 cycles after DATA LOW (FB71)

      // wait until 50 us after DATA LOW
      timer_wait_until(50);
    }

  // signal "not ready" by pulling CLK LOW
  writePinCLK(LOW);

  // release DATA
  writePinDATA(HIGH);

  interrupts();

  JDEBUG0();

  return true;
}


// ---- host side: the bus master as master of the same protocol ----

// JiffyDOS, host sends to a listening device. The reference is the C64's own
// send routine, the one receiveJiffyByte() above already cites: bits 4+5 are
// set 11 cycles after CLK HIGH (FC51), 6+7 at 24 (FC5A), 3+1 at 35 (FC62),
// 2+0 at 48 (FC6B) and the EOI status at 61 (FC76). The 1541's receive
// routine samples at 14, 27, 38, 51 and 64us, 3us after each write, so those
// are the host's write times. The receiver reads "line LOW = 1"; each level is
// inverted here.
enum : uint8_t
{
  JS_SETTLE_US = 4,    // DATA released -> Go: the 1541 needs 4us here
  JS_P0_US     = 11,   // pair 0, bits 4+5
  JS_P1_US     = 24,   // pair 1, bits 6+7
  JS_P2_US     = 35,   // pair 2, bits 3+1
  JS_P3_US     = 48,   // pair 3, bits 2+0
  JS_EOI_US    = 61,   // EOI/!EOI on CLK, read at 64us
  JS_ACK_US    = 64,   // status sample is over
  JS_HOLD_US   = 80,   // EOI level held past the sample window (C64: 20us)
  JS_LATE_US   = 2,    // a write later than its time + this counts the byte as late
};

bool IEC_IMAGE_CODE(host, IECBusHandler::transmitJiffyByteHost)(uint8_t data, bool eoi)
{
  timer_init();

  // The device signals "ready for data" by releasing DATA. A 1541 can take
  // its time here after a sector it just wrote, so poll for up to 1s, in 1ms
  // slices with interrupts OFF so that seeing "ready" and the Go below happen
  // in one critical section (interrupts are on for a moment between slices for
  // the watchdog). With the poll's interrupts on, a task switch under WiFi load
  // put milliseconds between "ready" and the Go, and the drive misread the
  // command now and then (30,SYNTAX ERROR during an HTTP transfer, 2026-12-14).
  bool ready = false;
  for( uint16_t i=0; i<1000 && !ready; i++ )
    {
      noInterrupts();
      ready = waitPinDATA(HIGH, 1000);
      if( !ready ) interrupts();
    }
  if( !ready )
    return false;

  // Let DATA settle before the Go; the 1541 needs 4us here.
  timer_reset();
  timer_wait_until(JS_SETTLE_US);

  // Go: release CLK. The 1541 sees this within a few microseconds and starts
  // its own timer, then samples the four pairs and the EOI flag.
  //
  // Nothing tells the host whether the drive sampled a pair before or after it
  // was written, and noInterrupts() does not stop everything: something still
  // stalls this core for up to ~9us with interrupts off. Measured 2026-12-15
  // over a 683-block write (about 1M timing points): 224 points late by 1-8us,
  // evenly spread, none later. A 2 MHz capture showed pairs written 8us late
  // (pair 0 at 19us, pair 3 at 56.5us) reaching the disk with the previous
  // pair's bits, 5 bytes per disk; one 5us late was still read right. So the
  // host checks its own clock after the Go and after each pair and counts the
  // byte as late (txLate) from 2us on; the block mover then sends the block
  // again before the U2.
  timer_reset();
  writePinCLK(true);
  bool late = !timer_less_than(JS_LATE_US);

  timer_wait_until(JS_P0_US);
  writePinCLK(((data >> 4) & 1)==0);
  writePinDATA(((data >> 5) & 1)==0);
  late |= !timer_less_than(JS_P0_US + JS_LATE_US);


  timer_wait_until(JS_P1_US);
  writePinCLK(((data >> 6) & 1)==0);
  writePinDATA(((data >> 7) & 1)==0);
  late |= !timer_less_than(JS_P1_US + JS_LATE_US);


  timer_wait_until(JS_P2_US);
  writePinCLK(((data >> 3) & 1)==0);
  writePinDATA(((data >> 1) & 1)==0);
  late |= !timer_less_than(JS_P2_US + JS_LATE_US);


  timer_wait_until(JS_P3_US);
  writePinCLK(((data >> 2) & 1)==0);
  writePinDATA(((data >> 0) & 1)==0);
  late |= !timer_less_than(JS_P3_US + JS_LATE_US);


  // EOI: CLK released (HIGH) and DATA pulled (LOW). No EOI: CLK pulled LOW
  // and DATA released. A released DATA with a released CLK is the timeout
  // error pattern, so DATA must be pulled here. Hold the level past the
  // sample window (the C64 holds it 20us) and only then release DATA, so the
  // acknowledge of the receiver can be seen below.
  timer_wait_until(JS_EOI_US);
  writePinCLK(eoi);
  writePinDATA(!eoi);
  late |= !timer_less_than(JS_EOI_US + JS_LATE_US);

  if( late ) m_jiffyStats.txLate++;
  timer_wait_until(eoi ? JS_HOLD_US : JS_ACK_US);
  if( eoi ) writePinDATA(true);

  // The 1541 acknowledges ~80us after the Go by pulling DATA LOW, and holds it
  // only ~270us before it releases DATA again to ask for the next byte. Wait
  // with interrupts still off: with them on, a task switch longer than that
  // hid the whole acknowledge, the wait then ran out its 1ms on a released
  // DATA, and the command was abandoned part way ("B-" then UNLISTEN, capture
  // 2026-12-14; the drive answered 30,SYNTAX ERROR).
  m_jiffyStats.txBytes++;
  bool ack = waitPinDATA(LOW, 1000);

  // After an EOI byte CLK is still released. Pull it LOW ("not ready") here,
  // with interrupts still off: the drive releases DATA ~270us after its
  // acknowledge to ask for the next byte, and a released CLK then is a Go. The
  // CLK LOW in waitListenerIdle() came too late when the task was preempted:
  // CLK stayed released 9.7ms, the drive clocked phantom bytes into its command
  // buffer and the U1 answered 30,SYNTAX ERROR (2 MHz capture 2026-12-15).
  if( eoi ) writePinCLK(false);
  interrupts();
  if( !ack ) m_jiffyStats.txNoAck++;
  return ack;
}


// Four 2-bit bus states (bit 1 = CLK, bit 0 = DATA) to one byte: CLK carries
// the even bit of each pair, DATA the odd one, pairs in the order the talker
// sends them (bits 0+1 first). That is the mirror of transmitJiffyByte(),
// which drives CLK from bit 0 and DATA from bit 1 of the same pair. Kept out
// of the RAM function: IRAM has no room for it.
__attribute__((noinline)) static uint8_t jrDecode(uint16_t p)
{
  uint8_t v = 0;
  for (uint8_t i = 0; i < 4; i++)
    {
      uint8_t pv = (uint8_t)((p >> (8 - i * 2)) & 3);
      if (pv & 2) v |= (uint8_t)(1 << (i * 2));
      if (pv & 1) v |= (uint8_t)(1 << (i * 2 + 1));
    }
  return v;
}


// JiffyDOS receive timing, fixed in code. These were run-time values until
// 2026-12-14; the numbers below are the ones this drive needs. All in us after
// the Go unless marked:
//   JR_GAP_US   wait after the talker says "ready" and before the Go
//   JR_S1..S4   the four pair samples, counted from the start of pair 0
//   JR_EOI_US   the EOI flag sample
//   JR_ACK_US   DATA goes LOW again (R8) and stays until the next Go
//   JR_CUT_US   a change later than this is not pair 0, so the grid stays
//               nominal; without it a byte that starts 1,1 read a full pair late
// Measured 2026-12-14: 11 of 11 plain reads gave "00, OK,00,00" and crc32
// CF1B17F9 (8 with the trace on, 3 with it off). These are that set, fixed.
enum : uint8_t
{
  JR_GAP_US    = 36,
  JR_SETTLE_US = 3,    // after the Go, before pair 0 is first read
  JR_GRID_US   = 14,   // nominal start of pair 0 when there is no change to see
  JR_S1_US     = 2,
  JR_S2_US     = 12,
  JR_S3_US     = 22,
  JR_S4_US     = 33,
  JR_EOI_US    = 44,
  JR_ACK_US    = 50,
  JR_CUT_US    = 12,
  JR_LATE_US   = 2,    // a sample later than its time + this counts the byte as late
};


// Receive trace. The console switch `iec jiffy <id> t` turns it on, and
// iecJiffyTraceDump() prints what the read recorded - after the read, never
// between two bytes, so the trace cannot land inside the handshake window.
#define IEC_JIFFY_TRACE_MAX 16
DRAM_ATTR uint8_t iecJiffyTraceOn = 0;
DRAM_ATTR uint8_t iecJiffyTraceN = 0;
DRAM_ATTR uint16_t iecJiffyTraceP[IEC_JIFFY_TRACE_MAX];
DRAM_ATTR uint8_t iecJiffyTraceB[IEC_JIFFY_TRACE_MAX];
DRAM_ATTR uint8_t iecJiffyTraceE[IEC_JIFFY_TRACE_MAX];   // bit 1 = edge, bit 0 = eoi

// Called from the RAM function with interrupts back on. It only stores numbers:
// no formatting and no serial write, so the next byte's window is untouched.
// Kept out of the RAM function on purpose: IRAM has no room for it.
__attribute__((noinline)) void iecJiffyTraceRecord(bool edged, uint16_t p, uint8_t b, bool eoi)
{
  if( !iecJiffyTraceOn || iecJiffyTraceN >= IEC_JIFFY_TRACE_MAX ) return;
  iecJiffyTraceP[iecJiffyTraceN] = p;
  iecJiffyTraceB[iecJiffyTraceN] = b;
  iecJiffyTraceE[iecJiffyTraceN] = (uint8_t)((edged ? 2 : 0) | (eoi ? 1 : 0));
  iecJiffyTraceN++;
}

// Print one line per received byte. Called by the console after the read.
void iecJiffyTraceDump()
{
  if( !iecJiffyTraceOn ) return;
  for( uint8_t i = 0; i < iecJiffyTraceN; i++ )
    {
      uint16_t p = iecJiffyTraceP[i];
      Serial.printf("  jr %s p[%u,%u,%u,%u,%u] b[%02X] eoi[%u]\r\n",
                    (iecJiffyTraceE[i] & 2) ? "edge" : "nom",
                    (unsigned)((p >> 8) & 3), (unsigned)((p >> 6) & 3),
                    (unsigned)((p >> 4) & 3), (unsigned)((p >> 2) & 3),
                    (unsigned)(p & 3), (unsigned)iecJiffyTraceB[i],
                    (unsigned)(iecJiffyTraceE[i] & 1));
    }
  iecJiffyTraceN = 0;
}


// JiffyDOS, host receives from a talking device. The reference is the 1541
// JiffyDOS talk routine and the matching C64 receive routine in
// .archive/jiffydos-timing.txt (C64 JIFFYDOS-LOAD):
//   - the talker releases CLK when it is ready to send, the host releases DATA
//     to say it is ready to receive, and there is no other handshake
//     (MEGA65/open-roms doc/Protocol-JiffyDOS.md, "Receiving a byte"),
//   - the bit pairs come without confirmation, two bits per step, bits 0+1 on
//     CLK+DATA first (same document),
//   - after the last pair CLK set means EOI, then the host pulls DATA.
bool IEC_IMAGE_CODE(host, IECBusHandler::receiveJiffyByteHost)(uint8_t &data, bool &eoi)
{
  eoi = false;
  data = 0;

  timer_init();
  noInterrupts();

  // The talker shows "ready to send" by releasing CLK. It stays busy until the
  // controller releases DATA, so a held ack leaves it here for ~438us before
  // its own timeout moves it on (capture /tmp/ml_dp.raw). Between the blocks
  // of a file a 1541 needs tens of milliseconds to fetch the next sector, and
  // the KERNAL waits here with no timeout at all (jiffydos-load.txt, $fb57
  // jumps back to this wait while the drive loads the next block), so poll in
  // 5ms steps with interrupts on, the way receiveIECByteHost() does. 200 steps
  // is 1s, which only a dead device reaches.
  //
  // Leave a gap before the Go (JR_GAP_US). A C64 with JiffyDOS waits
  // 36us between the talker releasing CLK ("ready to send") and releasing DATA
  // (capture /tmp/ml_c64u.raw); with 1us the drive answered 42us late instead
  // of 13us (probe capture /tmp/ml_probe.raw).
  //
  // The "ready" may not be the talker's: right after the TALK turn-around CLK
  // is HIGH because the host just released it, and the 1541 pulls it LOW only
  // ~36us later; inside a file this drive also releases CLK in short pulses
  // while it loads. So CLK must still be HIGH after the gap, and if it is not,
  // wait for "ready" again and take the whole gap again. Waiting only for CLK
  // HIGH instead gave a Go 1us after the drive's real "ready", the drive started
  // 63us late, and block 15/0 read 0 bytes on every retry (capture 2026-12-14).
  bool clkHigh = false;
  for( uint8_t i=0; i<200 && !clkHigh; i++ )
    {
      interrupts();
      if( !waitPinCLK(HIGH, 5000) ) continue;
      noInterrupts();
      timer_reset();
      timer_wait_until(JR_GAP_US);
      clkHigh = readPinCLK();
    }
  if( !clkHigh || !readPinATN() ) { interrupts(); m_jiffyStats.rxAnchorMiss++; return false; }

  // In this direction the talker drives "line HIGH = 1" (transmitJiffyByte()
  // does `writePinCLK(data & bit(0))`), the opposite of the send direction.
#define JR_PAIR() ((uint8_t)((readPinCLK() ? 2 : 0) | (readPinDATA() ? 1 : 0)))

  // Go: DATA is released (cbmbus_doc "7 JiffyDOS.md", step R2). The talker
  // starts pair 0 7..14 cycles later, so its first change marks the pair grid
  // and takes out the talker's Go-detection jitter. When bits 0 and 1 are both
  // 1 the lines are already HIGH and there is no change: the grid then uses the
  // nominal start of 14 cycles, which is what the C64 counts (R3 = 14).
  // Anchoring on the change alone made " OK" of "00, OK,00,00" wrong (0x4F and
  // 0x4B both start 1,1); anchoring on the Go alone broke bytes that start at
  // 7 cycles. Both cases are handled here.
  writePinDATA(true);
  timer_reset();
  bool edged;
  {
    // Let the DATA release settle before the first pair is read. One microsecond
    // after the Go the line can still be rising, and that edge was taken for
    // pair 0's change, which anchored the grid up to 13us early and misread the
    // byte. Pair 0 cannot start before 7us, so 3us is free.
    timer_wait_until(JR_SETTLE_US);
    uint8_t first = JR_PAIR();
    uint8_t now = first;
    uint8_t lim = JR_CUT_US;
    while( now == first && timer_less_than(lim) )       // pair 0 start
      now = JR_PAIR();
    edged = (now != first);
    if( !edged ) timer_wait_until(JR_GRID_US);          // pair 0 is 1,1
    timer_reset();
  }

  // cbmbus_doc timing table, receive direction, in cycles after the Go: pair 0
  // at 14, pair 1 at 24, pair 2 at 34, pair 3 at 45, EOI at 55, and the
  // controller's DATA change (R8) at 55-58. Measured on this drive: 13, 23,
  // 34, 44 and 55. Every sample sits in the middle of its pair.
  //
  // The samples are 3us earlier than those centres on purpose: a byte that
  // starts with two 1,1 pairs has no change to anchor on and uses the nominal
  // 14, and this drive sometimes starts its grid at 7 instead (measured
  // 2026-12-14 by misreading 'O'/'K' of "00, OK,00,00" a full pair late).
  // Plain-read results on this drive, every sample set a full line with CRC
  // CF1B17F9 unless noted:
  //   5/15/26/37/45: 7 of 8, the miss was the 7us grid reading 'O'/'K' late
  //   3/13/24/35/43: 8 of 8, then 7 of 8 with the samples on pair boundaries
  //   2/12/22/33/44: 8 of 8, then 7 of 8 -- the miss was one extra leading byte,
  //     which was our own early start, fixed by the "ready" check above; with
  //     that check the same points gave 11 of 11.
  uint16_t p = 0;   // 2-bit bus states, one per sample point

  // A sample taken late may read the next pair (see transmitJiffyByteHost()):
  // count the byte as late (rxLate) and let the block mover read it again.
  bool late = false;
  timer_wait_until(JR_S1_US); p |= (uint16_t)JR_PAIR() << 8; late |= !timer_less_than(JR_S1_US + JR_LATE_US);
  timer_wait_until(JR_S2_US); p |= (uint16_t)JR_PAIR() << 6; late |= !timer_less_than(JR_S2_US + JR_LATE_US);
  timer_wait_until(JR_S3_US); p |= (uint16_t)JR_PAIR() << 4; late |= !timer_less_than(JR_S3_US + JR_LATE_US);
  timer_wait_until(JR_S4_US); p |= (uint16_t)JR_PAIR() << 2; late |= !timer_less_than(JR_S4_US + JR_LATE_US);
  timer_wait_until(JR_EOI_US); p |= (uint16_t)JR_PAIR() << 0;   // EOI flag (R7)
  late |= !timer_less_than(JR_EOI_US + JR_LATE_US);
  if( late ) m_jiffyStats.rxLate++;
#undef JR_PAIR

  data = jrDecode(p);
  eoi = ((p & 2) != 0) && ((p & 1) == 0);

  // step R8: the controller pulls DATA LOW to say "busy, byte taken" and holds
  // it until the next Go. A short pulse instead was measured on 2026-12-13 to
  // leave the same 494us wait and to read 1 byte instead of 7 (/tmp/ml_p70.raw),
  // so the width knob that used to sit here is gone.
  timer_wait_until(JR_ACK_US);
  writePinDATA(false);

  interrupts();

  iecJiffyTraceRecord(edged, p, data, eoi);

  m_jiffyStats.rxBytes++;
  if( (p & 3) == 3 ) { m_jiffyStats.rxAnchorMiss++; return false; }
  return true;
}


// JiffyDOS LOAD, host side: one block from a talking device. The reference is
// the C64's own LOAD receiver (JiffyDOS KERNAL $FB0C-$FB7A) and a drive's
// transmitter (transmitJiffyBlock() above):
//  - escape mode: a block starts with DATA low and CLK released; the end of
//    the stream is DATA released with CLK released, then a CLK low pulse,
//  - each byte: the host pulls DATA low (Go) and reads four inverted bit pairs
//    that the talker writes 6, 17, 27 and 39us after it sees the Go. The host
//    reads at 15, 25, 36 and 47us, the middle of each window, so a talker that
//    detects the Go up to 7us late still lands inside it,
//  - the last byte of a block is followed by CLK low with DATA released, and
//    that flag is what the host samples 4us after the Go.
// The one attempt before this rewrite (2026-12-14) read that flag BEFORE the
// Go, so the talker never saw the next Go and the read stopped after one byte.
// numBytes is the block length (0..256). eoi is set when the escape sequence
// after the block says the file is complete; such a block is still valid.
// Not RAMFUNC: IRAM overflowed by 20 bytes with it. A loader with no per-bit
// handshake must run from SRAM once it is verified (see the fast loader notes
// in AGENTS.md).
bool IECBusHandler::receiveJiffyBlockHost(uint8_t *buffer, uint16_t &numBytes, uint16_t maxBytes, bool &eoi)
{
  numBytes = 0;
  eoi      = false;

  timer_init();

  if( m_jiffyBlockPending )
    {
      // The escape of the previous block already saw the talker's "next block
      // ready" signal. It releases DATA for its first byte and then waits for
      // the Go, so there is nothing left to wait for but that release.
      m_jiffyBlockPending = false;
      if( !waitPinDATA(HIGH, 1000) )
        {
          fail("talker did not start the block");
          return false;
        }
    }
  else
    {
      writePinDATA(true);        // the receiver holds neither line
      writePinCLK(true);

      // Escape mode. A 1541 can need a second to find the first sector, so
      // poll in 5ms steps with interrupts on.
      bool ready = false;
      for( uint8_t i=0; i<200 && !ready; i++ )
        {
          if( !readPinATN() )
            {
              fail("ATN went low while waiting for a block");
              return false;
            }
          ready = waitPinDATA(LOW, 5000);
        }
      if( !ready )
        {
          fail("no JiffyDOS block started");
          return false;
        }
      if( !waitPinCLK(HIGH, 5000) )
        {
          fail("talker held CLK low at the block start");
          return false;
        }
      if( !waitPinDATA(HIGH, 1000) )
        {
          fail("talker held DATA low at the block start");
          return false;
        }
    }

  noInterrupts();

  for( ;; )
    {
      // the talker releases DATA before every byte
      if( !waitPinDATA(HIGH, 5000) )
        {
          interrupts();
          fail("talker held DATA low inside the block");
          return false;
        }

      // Go: a short DATA pulse. The talker marks the block's last byte by
      // holding CLK low, and the C64 reads that 4us after this edge.
      timer_reset();
      writePinDATA(false);
      timer_wait_until(4);
      bool blockEnd = !readPinCLK();
      writePinDATA(true);

      if( blockEnd )
        break;

      uint8_t data = 0;
      timer_wait_until(15);      // pair 0, written 6us after the Go
      if( readPinCLK() )  data |= (1 << 0);
      if( readPinDATA() ) data |= (1 << 1);

      timer_wait_until(25);      // pair 1, written at 17us
      if( readPinCLK() )  data |= (1 << 2);
      if( readPinDATA() ) data |= (1 << 3);

      timer_wait_until(36);      // pair 2, written at 27us
      if( readPinCLK() )  data |= (1 << 4);
      if( readPinDATA() ) data |= (1 << 5);

      timer_wait_until(47);      // pair 3, written at 39us
      if( readPinCLK() )  data |= (1 << 6);
      if( readPinDATA() ) data |= (1 << 7);

      // The talker ends the byte at 50us after ITS Go: it releases DATA,
      // releases CLK and only then waits for the next Go. It can see the Go
      // up to 7us late, so 57us is the latest that release can happen. A Go
      // before it sampled an idle bus and cut the block after 6-9 bytes: CLK
      // still held bit 6 of pair 3, so a 0 read as the block-end flag. 65us
      // is past every case and still matches the C64's own slow byte loop.
      timer_wait_until(65);

      if( numBytes >= maxBytes )
        {
          interrupts();
          fail("a JiffyDOS block was longer than the buffer");
          return false;
        }
      buffer[numBytes++] = data;
    }

  interrupts();

  // The talker holds CLK low after the block and waits for the Go to end.
  // It then either starts the next block or ends the stream.
  bool clkHigh = false;
  for( uint8_t i=0; i<200 && !clkHigh; i++ )
    {
      if( !readPinATN() )
        {
          fail("ATN went low after a block");
          return false;
        }
      clkHigh = waitPinCLK(HIGH, 5000);
    }
  if( !clkHigh )
    {
      fail("talker held CLK low after the block");
      return false;
    }

  if( !readPinDATA() )
    {
      // Next block: DATA low with CLK released. The talker releases DATA to
      // start its first byte, and the next call waits for that release.
      m_jiffyBlockPending = true;
      return true;
    }

  // End of the stream: the talker pulses CLK low within 1100us.
  if( !waitPinCLK(LOW, 1200) )
    {
      fail("no JiffyDOS end-of-file signal after the block");
      return false;
    }
  if( !waitPinCLK(HIGH, 5000) )
    {
      fail("talker held CLK low after the end signal");
      return false;
    }

  eoi = true;
  return true;
}

#endif // IEC_FP_JIFFY

