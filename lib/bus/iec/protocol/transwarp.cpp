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
// Transwarp loader: boot stream, trampoline upload and timed payload streams.
//
// Transwarp does not load from a conventional CBM DOS chain.  The CBM directory
// entry points at a boot file; the first two sectors of that file are a CBM
// loader that overwrites the C64 STOP vector and sends "M-E $0205" with the
// stub lda #<bootcode; jmp $F377.  The 1541 then reads the remaining sectors of
// the boot file and clocks their 254 data bytes to the C64 with a 2-bit
// open-collector protocol, using the VIC raster to pace the bytes.
//
// This file implements the Transwarp loader: the boot stream, the trampoline
// upload (stages A/B/C), the directory response and the timed base/buffer
// payload streams.  Sleep detection stays in fastload.cpp.
// -----------------------------------------------------------------------------

#include "../IECBusHandlerInternal.h"
#include <string.h>

#if defined(IEC_FP_TRANSWARP) && defined(IEC_IMPL_SOFTLOAD)

#ifdef ESP_PLATFORM
#define TW_SIZE_OPT __attribute__((optimize("Oz")))
#else
#define TW_SIZE_OPT
#endif

// The boot loader sends one C64 byte as four 2-bit pairs.  A set bit pulls the
// line low; C64 getblock() inverts the sampled CLK/DATA inputs.
TW_SIZE_OPT void IEC_IMAGE_CODE(transwarp, IECBusHandler::twBootPair)(uint8_t pair)
{
  writePinCLK(((pair & 1) == 0));
  writePinDATA(((pair & 2) == 0));
}

#ifdef ESP_PLATFORM
// Wait until halfUs half-microseconds after t0.  All the Transwarp timings
// below are whole half-microseconds, so no runtime floating point is involved.
static void IEC_IMAGE_CODE(transwarp, twDelayHalf)(uint32_t t0, uint32_t halfUs, uint32_t cps)
{
  uint32_t cycles = (halfUs * cps) >> 1;
  while( (uint32_t)(esp_cpu_get_cycle_count() - t0) < cycles ) ;
}
static inline __attribute__((always_inline)) void twWaitHalf(uint32_t t0, uint32_t halfUs, uint32_t cps)
{
  uint32_t cycles = (halfUs * cps) >> 1;
  while( (uint32_t)(esp_cpu_get_cycle_count() - t0) < cycles ) ;
}
#endif

static volatile uint8_t twDbgWhere, twDbgBlock;
static volatile uint16_t twDbgByte;
static volatile uint8_t twDbgLines;
static volatile uint32_t twDbgEntryUs, twDbgChainUs, twDbgFailUs;

// Scan the CBM directory for the Transwarp boot file.  Every Transwarp file
// entry points at that same chain, so any valid PRG entry would do; prefer the
// loader entry (a name beginning TRANSWARP without the "TW" file signature).
bool IECBusHandler::twFindBootTS(uint8_t &bootT, uint8_t &bootS)
{
  uint8_t sec[256];
  uint8_t dtrack = 18, dsector = 1;
  bool haveFirst = false;
  uint8_t firstT = 0, firstS = 0;

  for(uint8_t guard=0; guard<19 && dtrack>=1 && dtrack<=35 && dsector<21; guard++)
    {
      if( !m_currentDevice->epyxReadSector(dtrack, dsector, sec) ) break;

      for(uint8_t i=0; i<8; i++)
        {
          const uint8_t *e = sec + i*32;
          uint8_t type = e[2];
          uint8_t t = e[3], s = e[4];
          if( type==0 || t<1 || t>35 ) continue;
          if( (type & 7)!=2 ) continue;

          if( !haveFirst ) { haveFirst = true; firstT = t; firstS = s; }

          if( memcmp(e+5, "TRANSWARP", 9)==0 &&
              !(e[21]=='T' && e[22]=='W') )
            {
              bootT = t; bootS = s;
              return true;
            }
        }

      uint8_t nt = sec[0], ns = sec[1];
      if( nt==0 || (nt==dtrack && ns==dsector) ) break;
      dtrack = nt; dsector = ns;
    }

  if( haveFirst ) { bootT = firstT; bootS = firstS; return true; }
  return false;
}

// Send one 254-byte boot block.  Called with interrupts off and CLK high (the
// C64 is held at TKATN1 until we pull CLK low here).
TW_SIZE_OPT uint16_t IEC_IMAGE_CODE(transwarp, IECBusHandler::twSendBootBlock)(const uint8_t *data, uint32_t readyTimeoutUs)
{
  // Let the C64 pass TKATN1.  At block start it has already pulled DATA low
  // with DATALO; wait for the first byte's release below.
  twBootPair(1);

  uint16_t i = 0;
  uint8_t fail = 0;
#ifdef ESP_PLATFORM
  const uint32_t cps = 2UL * timer_cycles_per_us_div2;
  const uint32_t timeoutCycles = readyTimeoutUs * cps;
  const uint32_t lowTimeoutCycles = 1000UL * cps;
#endif

  for(; i<254; i++)
    {
      uint8_t b = data[i];
      uint8_t lo = b & 0x0F, hi = b >> 4;

#ifdef ESP_PLATFORM
      uint32_t start = esp_cpu_get_cycle_count();
      while( !readPinDATA() )
        {
          if( !isResetPinIdle() ) { fail=1; goto done; }
          if( (uint32_t)(esp_cpu_get_cycle_count() - start) > timeoutCycles )
            { fail=2; goto done; }
        }
      start = esp_cpu_get_cycle_count();

      // C64 read4 samples at about 16, 26, 36 and 46 us after releasing
      // DATA (PAL), then pulls DATA low near 51 us.  Put each pair in the
      // middle of its sample window and hold DATA past the last sample.
      twBootPair(lo & 3);
      twDelayHalf(start, 36, cps);
      twBootPair(lo >> 2);
      twDelayHalf(start, 56, cps);
      twBootPair(hi & 3);
      twDelayHalf(start, 76, cps);
      twBootPair(hi >> 2);
      twDelayHalf(start, 96, cps);
      writePinDATA(HIGH);

      // Release of our own DATA pin can read low briefly.  Wait 3 us for that
      // transient, then accept DATA low as the C64 ACK even if it is already
      // active: on NTSC the ACK starts about 1 us after the 48 us release, so
      // waiting for a high first misses it and lets the free-running C64
      // receiver advance an extra byte.
      uint32_t waitStart = esp_cpu_get_cycle_count();
      twDelayHalf(waitStart, 6, cps);
      while( readPinDATA() )
        {
          if( !isResetPinIdle() ) { fail=3; goto done; }
          if( (uint32_t)(esp_cpu_get_cycle_count() - waitStart) > lowTimeoutCycles )
            { fail=4; goto done; }
        }
#else
      while( !readPinDATA() )
        if( !isResetPinIdle() ) return false;
      twBootPair(lo & 3);
      delayMicrosecondsISafe(18);
      twBootPair(lo >> 2);
      delayMicrosecondsISafe(10);
      twBootPair(hi & 3);
      delayMicrosecondsISafe(10);
      twBootPair(hi >> 2);
      delayMicrosecondsISafe(10);
      writePinDATA(HIGH);
      while( !readPinDATA() ) ;
      while( readPinDATA() )
        if( !isResetPinIdle() ) return false;
#endif
    }

done:
  if( fail )
    return (uint16_t)((fail << 8) | (i & 0xFF));

  // Hold the C64 at the next block's TKATN1 until the caller has read the
  // next sector.
  twBootPair(0);
  return 0;
}

// Wait for ATN to go low and then high.  Stage B pulses it low before each
// byte; getbyteex() pulls it low after a byte and releases it for the next
// command.  Returns 0 at the rising edge with tHigh set to the cycle count,
// 1 if ATN never went low, 2 if it never went high.  The interrupt watchdog is
// fed only after the bus has been quiet for 2 ms, so an active transfer never
// lets an interrupt into the middle of a bit pair.
TW_SIZE_OPT uint8_t IEC_IMAGE_CODE(transwarp, IECBusHandler::twWaitATNRise)(uint32_t timeoutUs, uint32_t cps, uint32_t &tHigh)
{
#ifdef ESP_PLATFORM
  uint32_t timeoutCycles = timeoutUs * cps;
  uint32_t quietCycles = 2000UL * cps;
  for(uint8_t phase=0; phase<2; phase++)
    {
      uint32_t start = esp_cpu_get_cycle_count();
      while( (readPinATN() ? 1 : 0) != phase )
        {
          uint32_t elapsed = (uint32_t)(esp_cpu_get_cycle_count() - start);
          if( elapsed > timeoutCycles ) return phase ? 2 : 1;
          if( elapsed > quietCycles && !timer_less_than(IWDT_FEED_TIME) )
            { interrupts(); noInterrupts(); timer_reset(); }
        }
    }
  tHigh = esp_cpu_get_cycle_count();
  return 0;
#else
  (void)timeoutUs; (void)cps; tHigh = 0; return 0xFE;
#endif
}

// Receive one byte per ATN low/high sequence: four two-bit pairs sampled
// `firstHalfUs` half-microseconds after the ATN rising edge and every 10 us
// after that.  Stage B uses firstHalfUs=6 (3 us), stage C uses 46 (23 us).
uint8_t IEC_IMAGE_CODE(transwarp, IECBusHandler::twReceivePairs)(uint8_t *out, uint16_t len, uint32_t timeoutUs,
    uint32_t cps, uint16_t *progress, uint32_t firstHalfUs, uint8_t errBase)
{
#ifdef ESP_PLATFORM
  for(uint16_t n=0; n<len; n++)
    {
      uint32_t t0 = 0;
      uint8_t e = twWaitATNRise(timeoutUs, cps, t0);
      if( e ) { *progress = n; return (uint8_t)(errBase + e - 1); }
      uint8_t b = 0, cb = 0x80, db = 0x20;
      uint32_t h = firstHalfUs;
      for(uint8_t p=0; p<4; p++)
        {
          twWaitHalf(t0, h, cps);
          if( !readPinCLK() )  b |= cb;
          if( !readPinDATA() ) b |= db;
          h += 20;
          if( p==1 ) { cb >>= 3; db >>= 3; }
          else { cb >>= 1; db >>= 1; }
        }
      out[n] = b;
    }
  *progress = len;
  return 0;
#else
  (void)out; (void)len; (void)timeoutUs; (void)cps; (void)firstHalfUs; (void)errBase; *progress = 0; return 0xFE;
#endif
}

// Stage A: the trampoline toggles CLK+DATA once per bit and puts the data bit
// on ATN.  Send 60 bytes, LSB first, before the drive's upload routine takes
// over.
uint8_t IEC_IMAGE_CODE(transwarp, IECBusHandler::twReceiveStageA)(uint8_t *out, uint32_t timeoutUs, uint32_t cps, uint16_t *progress)
{
#ifdef ESP_PLATFORM
  *progress = 0;
  writePinCLK(HIGH);
  writePinDATA(HIGH);
  bool last = readPinCLK();
  uint32_t timeoutCycles = timeoutUs * cps;
  uint32_t quietCycles = 2000UL * cps;
  uint8_t cur = 0;
  for(uint16_t bit=0; bit<480; bit++)
    {
      uint32_t start = esp_cpu_get_cycle_count();
      bool now;
      while( (now = readPinCLK()) == last )
        {
          uint32_t elapsed = (uint32_t)(esp_cpu_get_cycle_count() - start);
          if( elapsed > timeoutCycles )
            {
              *progress = (uint16_t)(bit >> 3);
              return 1;
            }
          if( elapsed > quietCycles && !timer_less_than(IWDT_FEED_TIME) )
            { interrupts(); noInterrupts(); timer_reset(); }
        }
      last = now;
      twWaitHalf(esp_cpu_get_cycle_count(), 4, cps);   // 2 us
      cur |= (uint8_t)((readPinATN() ? 0 : 1) << (bit & 7));
      if( (bit & 7) == 7 )
        {
          out[bit >> 3] = cur;
          cur = 0;
          *progress = (uint16_t)((bit >> 3) + 1);
        }
    }
  return 0;
#else
  (void)out; (void)timeoutUs; (void)cps; *progress = 0; return 0xFE;
#endif
}

// Stage B: four two-bit pairs per byte, 10 C64 cycles apart, synchronized by
// the ATN low pulse at the start of each byte.
uint8_t IEC_IMAGE_CODE(transwarp, IECBusHandler::twReceiveStageB)(uint8_t *out, uint16_t len, uint32_t timeoutUs, uint32_t cps, uint16_t *progress)
{
#ifdef ESP_PLATFORM
  *progress = 0;
  writePinCLK(HIGH);
  writePinDATA(HIGH);
  uint8_t e = twReceivePairs(out, len, timeoutUs, cps, progress, 6, 1);
  if( e ) return e;
  // DATA low, CLK high: passes the C64's mistype check while making its
  // getbyteex() wait loop hold until the directory response is ready.
  writePinCLK(HIGH);
  writePinDATA(LOW);
  return 0;
#else
  (void)out; (void)len; (void)timeoutUs; (void)cps; *progress = 0; return 0xFE;
#endif
}

// Send the 8-byte directory response (status + 7 metadata bytes) with the
// getbyteex pair encoding, then receive the 813-byte stage C upload.
uint8_t IEC_IMAGE_CODE(transwarp, IECBusHandler::twSendDirAndReceiveStageC)(const uint8_t *dir, uint8_t dirLen,
    uint8_t *out, uint16_t len, uint32_t timeoutUs, uint32_t cps, uint16_t *progress)
{
#ifdef ESP_PLATFORM
  *progress = 0;
  for(uint8_t i=0; i<dirLen; i++)
    {
      twBootPair(3);
      uint32_t t0 = 0;
      uint8_t e = twWaitATNRise(timeoutUs, cps, t0);
      if( e ) { *progress = (uint16_t)(0x8000 | i); return e; }
      uint8_t b = dir[i];
      twBootPair((uint8_t)(b & 3));
      for(uint8_t p=1; p<4; p++)
        {
          twDelayHalf(t0, (uint32_t)(20 + 16*p), cps);
          twBootPair((uint8_t)((b >> (p*2)) & 3));
        }
      twDelayHalf(t0, 86, cps);
    }
  twBootPair(0);
  return twReceivePairs(out, len, timeoutUs, cps, progress, 46, 3);
#else
  (void)dir; (void)dirLen; (void)out; (void)len; (void)timeoutUs; (void)cps; *progress = 0; return 0xFE;
#endif
}

// Match a 16-byte Transwarp open name against a directory name using the
// drive's '*' and '?' rules and $A0 end marker.
static bool twNameMatch(const uint8_t *pat, const uint8_t *name)
{
  for(uint8_t i=0; i<16; i++)
    {
      uint8_t c = pat[i];
      if( c=='*' ) return true;
      if( c==name[i] || c=='?' )
        {
          if( c==0xA0 ) return true;
          continue;
        }
      return false;
    }
  return true;
}

#ifdef ESP_PLATFORM
// ---- Transwarp payload: decode disk blocks, checksum, timed base and buffer streams ----
static uint8_t twGcr[325];
static uint8_t twSecBuf[256];
static uint8_t twTblT[256];
static uint8_t twCrcTab[256];
static uint8_t twBase[192];
static uint8_t twLookBase[192];
static uint8_t twChunkPairs[64][13];
static uint8_t twLookPairs[64][13];
static uint8_t twPush[64];
static uint8_t twTrackData[21][31];
static uint8_t twRing[23][31];
static uint16_t twRingId[23];
static uint8_t twSemi[31];
static uint8_t twBufPlain[31];
static uint8_t twGbPairs[5];
static const uint16_t *twPlayDelay;
static const uint8_t *twPlayPairs;
static uint8_t twPlayCount;
static uint8_t twSendAccu, twSendCarry, twRecvCarry2, twBufCarry;
static uint16_t twBaseDelay[13] = {16,36,52,68,85,103,121,139,156,174,190,206,231};
static uint16_t twGbDelay[5] = {0,36,52,68,86};
static uint16_t twBufDelay[31][5];

static inline uint8_t twAdc(uint8_t A, uint8_t x, uint8_t *C)
{
  uint16_t t = (uint16_t)A + x + *C;
  *C = (uint8_t)(t >> 8);
  return (uint8_t)t;
}

static inline uint8_t twRor1(uint8_t A, uint8_t *C)
{
  uint8_t nc = A & 1;
  A = (uint8_t)((A >> 1) | (*C << 7));
  *C = nc;
  return A;
}

static inline uint8_t twArrFb(uint8_t A, uint8_t *C)
{
  A &= 0xFB;
  A = (uint8_t)((A >> 1) | (*C << 7));
  *C = (uint8_t)((A >> 6) & 1);
  return A;
}

static inline uint8_t twStateFromPb(uint8_t pb)
{
  uint8_t dataLow = ((pb & 2) || (pb & 0x10)) ? 1 : 0;
  uint8_t clkLow = (pb & 8) ? 1 : 0;
  uint8_t v = (uint8_t)(0x02 | (clkLow ? 0 : 0x40) | (dataLow ? 0 : 0x80));
  return (uint8_t)(((v >> 6) & 1) + 2 * ((v >> 7) & 1));
}

static void twGcr4(const uint8_t *b, uint8_t *o)
{
  static const uint8_t n[16] = {10,11,18,19,14,15,22,23,9,25,26,27,13,29,30,21};
  uint8_t b0=b[0], b1=b[1], b2=b[2], b3=b[3];
  o[0] = (uint8_t)((n[b0>>4] << 3) | (n[b0&15] >> 2));
  o[1] = (uint8_t)((n[b0&15] << 6) | (n[b1>>4] << 1) | (n[b1&15] >> 4));
  o[2] = (uint8_t)((n[b1&15] << 4) | (n[b2>>4] >> 1));
  o[3] = (uint8_t)((n[b2>>4] << 7) | (n[b2&15] << 2) | (n[b3>>4] >> 3));
  o[4] = (uint8_t)((n[b3>>4] << 5) | n[b3&15]);
}

static void twEncodeGcrSector(const uint8_t *im, uint8_t *g)
{
  uint8_t b[4] = {7, im[0], im[1], im[2]};
  twGcr4(b, g);
  for(uint8_t i=0; i<63; i++)
    {
      b[0]=im[3+4*i]; b[1]=im[4+4*i]; b[2]=im[5+4*i]; b[3]=im[6+4*i];
      twGcr4(b, g + 5 + 5*i);
    }
  uint8_t chk = 0;
  for(uint16_t i=0; i<255; i++) chk ^= im[i];
  b[0]=im[255]; b[1]=(uint8_t)(im[255]^chk); b[2]=0; b[3]=0;
  twGcr4(b, g + 320);
}

static void twFillBaseStates(const uint8_t *g, uint8_t pairs[64][13], uint8_t *pushes)
{
  uint8_t A=0, C=0, part[11], cur[11], prev[11], st[12];
  // Partial pass $g[3..6], then start full pass 0 with its carry and A.
  A = twAdc(A, twTblT[g[3]], &C); part[0] = twStateFromPb((uint8_t)(A & 0x0A));
  A = twRor1(A, &C);               part[1] = twStateFromPb((uint8_t)(A & 0x0A));
  A = twArrFb(A, &C);              part[2] = twStateFromPb(A);
  A = twAdc(A, twTblT[g[4]], &C); part[3] = twStateFromPb((uint8_t)(A & 0x0A));
  A = twRor1(A, &C);               part[4] = twStateFromPb((uint8_t)(A & 0x0A));
  A = twArrFb(A, &C);              part[5] = twStateFromPb(A);
  A = twAdc(A, twTblT[g[5]], &C); part[6] = twStateFromPb((uint8_t)(A & 0x0A));
  A = twRor1(A, &C);               part[7] = twStateFromPb((uint8_t)(A & 0x0A));
  A = twArrFb(A, &C);              part[8] = twStateFromPb(A);
  A = twAdc(A, twTblT[g[6]], &C); part[9] = twStateFromPb((uint8_t)(A & 0x0A));
  A = twRor1(A, &C);               part[10] = twStateFromPb((uint8_t)(A & 0x0A));

  pushes[0] = 0;
  for(uint8_t p=0; p<63; p++)
    {
      const uint8_t *raw = g + 7 + 5*p;
      A = (uint8_t)((C << 7) | ((A & 0x3B) >> 1));
      C = (A & 0x40) ? 1 : 0;
      uint8_t w0 = A;
      uint8_t push = (uint8_t)(0x08 ^ twTblT[raw[0]]);
      pushes[p+1] = push;
      A = push;
      A = twAdc(A, twTblT[raw[1]], &C); cur[0] = twStateFromPb((uint8_t)(A & 0x0A));
      A = twRor1(A, &C);               cur[1] = twStateFromPb((uint8_t)(A & 0x0A));
      A = twArrFb(A, &C);              cur[2] = twStateFromPb(A);
      A = twAdc(A, twTblT[raw[2]], &C); cur[3] = twStateFromPb((uint8_t)(A & 0x0A));
      A = twRor1(A, &C);               cur[4] = twStateFromPb((uint8_t)(A & 0x0A));
      A = twArrFb(A, &C);              cur[5] = twStateFromPb(A);
      A = twAdc(A, twTblT[raw[3]], &C); cur[6] = twStateFromPb((uint8_t)(A & 0x0A));
      A = twRor1(A, &C);               cur[7] = twStateFromPb((uint8_t)(A & 0x0A));
      A = twArrFb(A, &C);              cur[8] = twStateFromPb(A);
      A = twAdc(A, twTblT[raw[4]], &C); cur[9] = twStateFromPb((uint8_t)(A & 0x0A));
      A = twRor1(A, &C);               cur[10] = twStateFromPb((uint8_t)(A & 0x0A));
      if( p==0 ) memcpy(st, part, 11); else memcpy(st, prev, 11);
      st[11] = twStateFromPb(w0);
      for(uint8_t i=0; i<12; i++) pairs[p][i] = (uint8_t)(3 - st[i]);
      pairs[p][12] = 1;
      memcpy(prev, cur, 11);
    }
  uint8_t lastA = (uint8_t)((C << 7) | ((A & 0x3B) >> 1));
  memcpy(st, prev, 11);
  st[11] = twStateFromPb(lastA);
  for(uint8_t i=0; i<12; i++) pairs[63][i] = (uint8_t)(3 - st[i]);
  pairs[63][12] = 1;
}

static void twDecodeBaseChunks(const uint8_t pairs[64][13], uint8_t blkidx, uint8_t out[192], uint8_t *finalCarry)
{
  uint8_t Ap = blkidx, carry = 0, idx = 0;
  for(uint8_t p=0; p<64; p++)
    {
      const uint8_t *pk = pairs[p];
      for(uint8_t b=0; b<3; b++)
        {
          uint8_t s0=(uint8_t)(3-pk[b*4]), s1=(uint8_t)(3-pk[b*4+1]);
          uint8_t s2=(uint8_t)(3-pk[b*4+2]), s3=(uint8_t)(3-pk[b*4+3]);
          uint8_t E = (uint8_t)(s0 | (s1<<2) | (s2<<4));
          uint16_t tot = (uint16_t)(Ap ^ E) + (uint16_t)(2 + 64*s3) + carry;
          Ap = (uint8_t)tot;
          carry = (uint8_t)(tot >> 8);
          out[idx++] = Ap;
        }
    }
  *finalCarry = carry;
}

static inline uint8_t twStackByte(uint16_t addr)
{
  if( addr == 0x1C0 ) return twPush[0];
  if( addr >= 0x1C1 && addr <= 0x1FF ) return twPush[0x200 - addr];
  return 0;
}

static void twStackToSemi(uint8_t semi[31])
{
  uint8_t A=0, C=0;
  int Y=16;
  A ^= twStackByte((uint16_t)(0x1D0+Y)); A = twRor1(A, &C);
  A ^= twStackByte((uint16_t)(0x1EF+Y)); semi[14+Y] = A;
  A ^= twStackByte((uint16_t)(0x1C0+Y)); A = twRor1(A, &C);
  for(Y=15; Y>=1; Y--)
    {
      A ^= twStackByte((uint16_t)(0x1E0+Y)); semi[Y-1] = A;
      A ^= twStackByte((uint16_t)(0x1D0+Y)); A = twRor1(A, &C);
      A ^= twStackByte((uint16_t)(0x1EF+Y)); semi[14+Y] = A;
      A ^= twStackByte((uint16_t)(0x1C0+Y)); A = twRor1(A, &C);
    }
  A ^= twStackByte(0x1C0);
}

static inline uint8_t twInvSendDiff(uint8_t semi, uint8_t *accu, uint8_t *carry)
{
  uint16_t t = (uint16_t)semi + *accu + *carry;
  uint8_t a = (uint8_t)t;
  uint8_t borrow = (uint8_t)(t >> 8);
  uint8_t newAccu = (uint8_t)((((a>>7)&1)<<7) | (((a>>1)&1)<<6) | (((a>>7)&1)<<5) |
                              (borrow<<4) | (((a>>6)&1)<<2) | (((a>>5)&1)<<1));
  *carry = (uint8_t)((newAccu >> 6) & 1);
  *accu = newAccu;
  uint8_t b = (uint8_t)(a ^ 0xFF);
  return (uint8_t)((b & ~0x09) | ((b & 1) << 3) | ((b >> 3) & 1));
}

static inline void twRecvDiff(uint8_t value, uint8_t prev, uint8_t carry, uint8_t *ob, uint8_t *nc)
{
  int out = (int)value - (int)carry - 2;
  int diff = out - (int)((prev & 0xC0) | (out & 0x3F));
  *nc = (diff < 0) ? 1 : 0;
  *ob = (uint8_t)(((out ^ prev) & 0x3F) | (diff & 0xFF));
}

static uint8_t twDecodeBuffer(const uint8_t semi[31], uint8_t out[31])
{
  uint8_t prev = 0;
  for(int i=30; i>=0; i--)
    {
      uint8_t v = twInvSendDiff(semi[i], &twSendAccu, &twSendCarry);
      uint8_t found = 0;
      for(uint16_t val=0; val<256; val++)
        {
          uint8_t ob, nc;
          twRecvDiff((uint8_t)val, prev, twRecvCarry2, &ob, &nc);
          if( ob == v )
            {
              out[i] = (uint8_t)val;
              prev = (uint8_t)val;
              twRecvCarry2 = nc;
              found = 1;
              break;
            }
        }
      if( !found ) return 1;
    }
  return 0;
}

// Pack one 31-byte buffer block into the four 2-bit pair states per byte
// that the C64 receives during the buffer phase.  The C64 stores the bytes
// in reverse order, resets its accumulator A to zero at the start of each
// block, and keeps the ADC carry across bytes, blocks and tracks.
static void twPackBufferBlock(const uint8_t plain[31], uint8_t *packed, uint8_t *carry)
{
  uint8_t A = 0;
  uint8_t C = *carry;
  for(uint8_t n=0; n<31; n++)
    {
      uint8_t target = plain[30 - n];
      uint8_t found = 0;
      for(uint8_t s4=0; s4<4 && !found; s4++)
        for(uint8_t s3=0; s3<4 && !found; s3++)
          for(uint8_t s2=0; s2<4 && !found; s2++)
            for(uint8_t s1=0; s1<4 && !found; s1++)
              {
                uint8_t amid = (uint8_t)(A ^ s1 ^ (s2<<2) ^ (s3<<4));
                uint16_t sum = (uint16_t)amid + 2 + ((uint16_t)s4 << 6) + C;
                if( (sum & 0xFF) != target ) continue;
                uint8_t p0 = (uint8_t)(3 - s1), p1 = (uint8_t)(3 - s2);
                uint8_t p2 = (uint8_t)(3 - s3), p3 = (uint8_t)(3 - s4);
                packed[n] = (uint8_t)(p0 | (p1<<2) | (p2<<4) | (p3<<6));
                A = target;
                C = (uint8_t)(sum >> 8);
                found = 1;
              }
    }
  *carry = C;
}

TW_SIZE_OPT void IEC_IMAGE_CODE(transwarp, IECBusHandler::twSendGetByte)(IECBusHandler *h, uint8_t b, uint32_t t0, uint32_t cps)
{
  (void)b;
  const uint16_t *d = twPlayDelay;
  const uint8_t *s = twPlayPairs;
  uint8_t n = twPlayCount;
  for(uint8_t p=0; p<n; p++)
    {
      twDelayHalf(t0, d[p], cps);
      h->twBootPair(s[p]);
    }
}

TW_SIZE_OPT uint8_t IEC_IMAGE_CODE(transwarp, IECBusHandler::twSendBaseBlock)(IECBusHandler *h, const uint8_t *packed, uint8_t driveChk,
    uint8_t lastInTrack, uint32_t cps, uint32_t timeoutUs)
{
  twPlayDelay = twBaseDelay;
  twPlayCount = 13;
  uint32_t t0;
  h->twBootPair(3);
  t0 = esp_cpu_get_cycle_count();
  for(uint8_t ch=0; ch<64; ch++)
    {
      twPlayPairs = packed + ch*13;
      twSendGetByte(h, 0, t0, cps);
      if( ch < 63 )
        {
          twDelayHalf(t0, 268, cps);
          h->twBootPair(3);
          t0 = esp_cpu_get_cycle_count();
        }
      else
        {
          twDelayHalf(t0, 272, cps);
          h->twBootPair(3);
        }
    }
  for(uint8_t p=0; p<4; p++) twGbPairs[p] = (uint8_t)((driveChk >> (2*p)) & 3);
  twGbPairs[4] = twGbPairs[3];
  twPlayDelay = twGbDelay;
  twPlayPairs = twGbPairs;
  twPlayCount = 5;
  uint32_t tHigh = 0;
  uint8_t e = h->twWaitATNRise(timeoutUs, cps, tHigh);
  if( e ) return e;
  twSendGetByte(h, 0, tHigh, cps);
  h->twBootPair(lastInTrack ? 3 : 1);
  return 0;
}

TW_SIZE_OPT void IEC_IMAGE_CODE(transwarp, IECBusHandler::twSendBufferBlock)(IECBusHandler *h, const uint8_t *packed, uint32_t t0High, uint32_t cps)
{
  for(uint8_t n=0; n<31; n++)
    {
      uint8_t pk = packed[n];
      uint16_t *dly = twBufDelay[n];
      for(uint8_t j=0; j<=4; j++)
        {
          twDelayHalf(t0High, dly[j], cps);
          uint8_t pv = (j < 4) ? (uint8_t)((pk >> (j*2)) & 3) : 3;
          h->twBootPair(pv);
        }
    }
}

bool IECBusHandler::twRunPayload(const uint8_t *stageC, const uint8_t *dir, uint32_t cps, uint16_t *progress)
{
  *progress = 0;
  if( !m_currentDevice ) return false;
  memcpy(twTblT, stageC + 0x12F, 256);
  for(uint16_t i=0; i<256; i++)
    {
      uint8_t v = (uint8_t)i;
      for(uint8_t b=0; b<8; b++)
        v = (v & 0x80) ? (uint8_t)((v << 1) ^ 0x31) : (uint8_t)(v << 1);
      twCrcTab[i] = v;
    }
  for(uint8_t i=0; i<23; i++) twRingId[i] = 0xFFFF;
  twSendAccu = twSendCarry = twRecvCarry2 = twBufCarry = 0;
  for(uint8_t n=0; n<31; n++)
    {
      uint32_t B = 11 + 47*n;
      twBufDelay[n][0] = (n == 0) ? 0 : (uint16_t)(((B - 6) * 203UL + 50UL) / 100UL);
      twBufDelay[n][1] = (uint16_t)(((B + 4) * 203UL + 50UL) / 100UL);
      twBufDelay[n][2] = (uint16_t)(((B + 12) * 203UL + 50UL) / 100UL);
      twBufDelay[n][3] = (uint16_t)(((B + 20) * 203UL + 50UL) / 100UL);
      twBufDelay[n][4] = (uint16_t)(((B + 28) * 203UL + 50UL) / 100UL);
    }

  uint16_t load = (uint16_t)dir[3] | ((uint16_t)dir[4] << 8);
  uint16_t end = (uint16_t)dir[5] | ((uint16_t)dir[6] << 8);
  uint32_t filesize = (end > load) ? (uint32_t)(end - load) : 0;
  uint16_t calcBlocks = filesize ? (uint16_t)((filesize + 222) / 223) : 0;
  uint16_t blocks = calcBlocks ? calcBlocks : dir[7];
  if( blocks == 0 ) return false;
  uint16_t lastBlock = (uint16_t)(blocks - 1);

  auto getBodyByte = [&](uint32_t off, uint8_t *val) -> bool
  {
    if( off >= filesize || filesize < 223 ) { *val = 0; return true; }
    uint16_t q;
    if( off >= filesize - 223 ) q = lastBlock;
    else q = (uint16_t)(off / 223);
    if( q >= blocks ) q = lastBlock;
    uint32_t pos = (q == lastBlock) ? (filesize - 223) : (uint32_t)q * 223;
    uint32_t local = off - pos;
    if( local < 192 )
      {
        uint8_t tr = (uint8_t)(17 - q / 21);
        uint8_t se = (uint8_t)(q % 21);
        if( !m_currentDevice->epyxReadSector(tr, se, twSecBuf) ) return false;
        twEncodeGcrSector(twSecBuf, twGcr);
        twFillBaseStates(twGcr, twLookPairs, twPush);
        uint8_t c;
        twDecodeBaseChunks(twLookPairs, (uint8_t)q, twLookBase, &c);
        *val = twLookBase[local];
        return true;
      }
    uint8_t idx = (uint8_t)(local - 192);
    if( twRingId[q % 23] == q ) { *val = twRing[q % 23][idx]; return true; }
    *val = 0;
    return true;
  };

  uint32_t tHigh = 0;
  memset(twGbPairs, 0, sizeof(twGbPairs));
  twPlayDelay = twGbDelay;
  twPlayPairs = twGbPairs;
  twPlayCount = 5;
  writePinCLK(LOW);
  writePinDATA(LOW);
  noInterrupts();
  uint8_t err = twWaitATNRise(500000, cps, tHigh);
  if( !err )
    {
      twSendGetByte(this, 0, tHigh, cps);
      twBootPair(1);
    }
  if( err )
    {
      interrupts(); timer_reset();
      writePinCLK(HIGH); writePinDATA(HIGH);
      *progress = 0x100;
      return false;
    }

  uint8_t failPhase = 0;
  uint8_t failLoc = 0;
  uint16_t failBlk = 0;
  uint16_t b = 0;
  while( b < blocks && !err )
    {
      uint16_t rem = (uint16_t)(blocks - b);
      uint8_t ns = (rem > 21) ? 21 : (uint8_t)rem;
      uint16_t trackBase = b;
      for(uint8_t loc=0; loc<ns && !err; loc++)
        {
          uint16_t blkidx = (uint16_t)(trackBase + loc);
          failPhase = 1; failLoc = loc; failBlk = blkidx;
          interrupts(); timer_reset();
          uint8_t tr = (uint8_t)(17 - blkidx / 21);
          uint8_t se = (uint8_t)(blkidx % 21);
          if( !m_currentDevice->epyxReadSector(tr, se, twSecBuf) ) { err = 10; break; }
          twEncodeGcrSector(twSecBuf, twGcr);
          twFillBaseStates(twGcr, twChunkPairs, twPush);
          uint8_t baseCarry = 0;
          twDecodeBaseChunks(twChunkPairs, (uint8_t)blkidx, twBase, &baseCarry);
          twStackToSemi(twSemi);
          if( twDecodeBuffer(twSemi, twBufPlain) ) { err = 11; break; }

          uint8_t chk = twBase[191];
          for(uint8_t k=0; k<24; k++) chk = (uint8_t)(twCrcTab[chk] ^ twBase[k*8]);
          if( blkidx >= 22 )
            {
              uint8_t l0 = 0, l1 = 0;
              if( blkidx == lastBlock )
                {
                  uint32_t o0 = (filesize > 4937) ? (filesize - 4937) : 0;
                  if( filesize > 4937 )
                    {
                      if( !getBodyByte(o0, &l0) || !getBodyByte(o0 + 30, &l1) ) { err = 12; break; }
                    }
                }
              else
                {
                  uint16_t p = (uint16_t)(blkidx - 22);
                  if( twRingId[p % 23] != p ) { err = 13; break; }
                  l0 = twRing[p % 23][0];
                  l1 = twRing[p % 23][30];
                }
              chk = (uint8_t)(twCrcTab[chk] ^ l0);
              chk = (uint8_t)(twCrcTab[chk] ^ l1);
            }
          chk = twCrcTab[chk];
          uint8_t driveChk = (uint8_t)(0 - (int)chk - (int)baseCarry);

          memcpy(twRing[blkidx % 23], twBufPlain, 31);
          twRingId[blkidx % 23] = blkidx;
          twPackBufferBlock(twBufPlain, twTrackData[loc], &twBufCarry);

          noInterrupts();
          failPhase = 2;
          err = twSendBaseBlock(this, (const uint8_t *)twChunkPairs, driveChk, (uint8_t)(loc == ns - 1), cps, 500000);
          if( err ) break;
        }
      if( err ) break;

      for(uint8_t loc=0; loc<ns; loc++)
        {
          failPhase = 3; failLoc = loc; failBlk = (uint16_t)(trackBase + loc);
          tHigh = 0;
          err = twWaitATNRise(500000, cps, tHigh);
          if( err ) { err = (uint8_t)(30 + err); break; }
          twSendBufferBlock(this, twTrackData[loc], tHigh, cps);
        }
      if( err ) break;

      b = (uint16_t)(b + ns);
      if( b < blocks )
        {
          failPhase = 4; failLoc = ns; failBlk = b;
          tHigh = 0;
          memset(twGbPairs, 0, sizeof(twGbPairs));
          twPlayDelay = twGbDelay;
          twPlayPairs = twGbPairs;
          twPlayCount = 5;
          err = twWaitATNRise(500000, cps, tHigh);
          if( err ) { err = (uint8_t)(40 + err); break; }
          twSendGetByte(this, 0, tHigh, cps);
          twBootPair(1);
        }
      else
        {
          delayMicrosecondsISafe(200);
          writePinCLK(HIGH);
          writePinDATA(HIGH);
        }
    }

  interrupts(); timer_reset();
  if( err )
    {
      writePinCLK(HIGH); writePinDATA(HIGH);
      *progress = (uint16_t)(0x100 | (b & 0xFF));
      Debug_printv("transwarp: payload failed err[%u] b[%u] phase[%u] loc[%u] blk[%u]", err, b, failPhase, failLoc, failBlk);
      return false;
    }
  *progress = b;
  return true;
}

#endif

bool IECBusHandler::runTranswarpLoader(const uint8_t *cmd, uint8_t cmdLen)
{
  if( cmdLen<10 ) return false;

  twDbgWhere = 0;
  twDbgEntryUs = micros();
  twDbgLines = (readPinATN() ? 1 : 0) | (readPinCLK() ? 2 : 0) | (readPinDATA() ? 4 : 0);

  uint16_t meAddr = (uint16_t)(cmd[3] | (cmd[4]<<8));
  if( meAddr!=0x0205 ) return false;

  bool isBoot = (cmd[5]==0xA9 && cmd[7]==0x4C && cmd[8]==0x77 && cmd[9]==0xF3);
  bool isTrampoline = (cmdLen>=11 && cmd[5]==0x78 && cmd[6]==0xA9 && cmd[7]==0x7A &&
                       cmd[8]==0x8D && cmd[9]==0x02 && cmd[10]==0x18);
  if( !isBoot && !isTrampoline ) return false;

  if( isTrampoline )
    {
      static uint8_t twStageA[60];
      static uint8_t twStageB[559];
      static uint8_t twStageC[813];
      uint16_t pA = 0, pB = 0, pC = 0;
      uint8_t eA = 0, eB = 0, eC = 0;
      uint8_t dir[8];
      uint8_t dirErr = 0x62;
      bool haveDir = false;
      uint8_t dirLen = 1;
      uint16_t cLen = 0;
      bool atnWasEnabled = isATNInterruptEnabled();
      setATNInterruptEnabled(false);
      writePinCLK(HIGH);
      writePinDATA(HIGH);
      m_region.load(IECImage::Transwarp);
      uint32_t cps = 1;
#ifdef ESP_PLATFORM
      timer_init();
      timer_reset();
      cps = (uint32_t)timer_cycles_per_us_div2 * 2;
#endif

      noInterrupts();
      eA = twReceiveStageA(twStageA, 500000, cps, &pA);
      interrupts();
      timer_reset();

      if( !eA )
        {
          noInterrupts();
          eB = twReceiveStageB(twStageB, sizeof(twStageB), 500000, cps, &pB);
          interrupts();
          timer_reset();
        }

      if( !eA && !eB && m_currentDevice )
        {
          // Find the first matching directory entry, validate its Transwarp
          // metadata checksum and return the exact status+metadata bytes the
          // C64 expects after the upload.
          uint8_t sec[256];
          uint8_t dt = 18, ds = 1;
          const uint8_t *pat = twStageB + 0x21F;
          for(uint8_t guard=0; guard<20 && dt>=1 && dt<=35 && ds<21 && !haveDir; guard++)
            {
              if( !m_currentDevice->epyxReadSector(dt, ds, sec) ) break;
              for(uint8_t i=0; i<8 && !haveDir; i++)
                {
                  const uint8_t *e = sec + i*32;
                  if( !twNameMatch(pat, e+5) ) continue;
                  if( e[0x15]!='T' || e[0x16]!='W' ) { dirErr = 0x64; break; } // MISTYP
                  uint8_t a = 0, c = 1;
                  for(uint8_t j=0; j<8; j++)
                    {
                      uint16_t sum = (uint16_t)e[0x17+j] + a + c;
                      a = (uint8_t)sum;
                      c = (uint8_t)(sum >> 8);
                    }
                  if( a != 0 ) { dirErr = 0x71; break; } // DIRERR
                  if( e[0x18]==0 || e[0x18]>41 ) { dirErr = 0x66; break; } // BADTS
                  dir[0] = 0;
                  for(uint8_t j=0; j<7; j++) dir[1+j] = e[0x18+j];
                  uint16_t ld = (uint16_t)e[0x1A] | ((uint16_t)e[0x1B] << 8);
                  uint16_t en = (uint16_t)e[0x1C] | ((uint16_t)e[0x1D] << 8);
                  if( en > ld ) dir[7] = (uint8_t)(((uint32_t)(en - ld) + 222) / 223);
                  haveDir = true;
                }
              if( haveDir ) break;
              uint8_t nt = sec[0], ns = sec[1];
              if( nt==0 || (nt==dt && ns==ds) ) break;
              dt = nt; ds = ns;
            }
          if( haveDir ) { dirLen = 8; cLen = sizeof(twStageC); }
          else { dirErr = (dirErr == 0x62) ? 0x62 : dirErr; dir[0] = dirErr; }
        }
      else
        dir[0] = 0x62;

      if( !eA && !eB )
        {
          noInterrupts();
          eC = twSendDirAndReceiveStageC(dir, dirLen, twStageC, cLen, 500000, cps, &pC);
          interrupts();
          timer_reset();
        }

      uint8_t postErr = 0;
      uint16_t postPos = 0;
      bool postRan = false;
      if( !eA && !eB && !eC && haveDir && m_currentDevice )
        {
#ifdef ESP_PLATFORM
          postRan = true;
          postErr = twRunPayload(twStageC, dir, cps, &postPos) ? 0 : 1;
          if( postErr ) postErr = 2;
#endif
          m_currentDevice->transwarpSetSignature(true);
        }
      setATNInterruptEnabled(atnWasEnabled);

      Debug_printv("transwarp: trampoline A[%u:%u] B[%u:%u] dir[%u:%u:%02X %02X %02X %02X %02X %02X %02X %02X] C[%u:%u] post[%u:%u:%u] fname[%02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X]",
                   eA, pA, eB, pB, haveDir ? 1 : 0, dirErr, dir[0], dir[1], dir[2], dir[3], dir[4], dir[5], dir[6], dir[7],
                   eC, pC, postRan ? 1 : 0, postErr, postPos,
                   twStageB[0x21F], twStageB[0x220], twStageB[0x221], twStageB[0x222],
                   twStageB[0x223], twStageB[0x224], twStageB[0x225], twStageB[0x226],
                   twStageB[0x227], twStageB[0x228], twStageB[0x229], twStageB[0x22A],
                   twStageB[0x22B], twStageB[0x22C], twStageB[0x22D], twStageB[0x22E]);
      return (!eA && !eB && !eC && (!postRan || postErr == 0));
    }

  uint8_t bootT, bootS;
  if( !twFindBootTS(bootT, bootS) )
    {
      Debug_printv("transwarp: no boot file in directory");
      return false;
    }

  // Walk the boot chain first so a broken directory link fails before we take
  // the bus.  Only the track/sector pairs are needed here.
  uint8_t ts[40][2];
  uint8_t count = 0;
  uint8_t t = bootT, s = bootS;
  while( t!=0 && count<40 && t>=1 && t<=35 && s<21 )
    {
      ts[count][0] = t; ts[count][1] = s; count++;
      uint8_t sec[256];
      if( !m_currentDevice->epyxReadSector(t, s, sec) ) { count = 0; break; }
      t = sec[0]; s = sec[1];
    }

  if( count<=2 )
    {
      Debug_printv("transwarp: boot chain too short [%u]", count);
      return false;
    }

  twDbgChainUs = micros();

  bool atnInterruptWasEnabled = isATNInterruptEnabled();
  setATNInterruptEnabled(false);

  // Hold CLK high so the C64 waits at TKATN1 while we prepare each sector.
  writePinCLK(HIGH);
  writePinDATA(HIGH);
  m_region.load(IECImage::Transwarp);

  bool ok = true;
  uint8_t sec[256];

  // The C64 calls DATALO (pulling DATA low) just before TKATN1.  Wait for that
  // before releasing the first block, otherwise idle-high DATA would look like
  // the first byte's release.
  {
    uint32_t start = micros();
    while( readPinDATA() )
      {
        if( !isResetPinIdle() ) { ok = false; twDbgWhere = 5; break; }
        if( (micros()-start) > 500000UL ) { ok = false; twDbgWhere = 6; break; }
        delayMicrosecondsISafe(10);
      }
  }

  // The first two blocks build the 1541-side boot code; blocks 3..end are the
  // C64 payload, sent as bytes 2..255 of each sector (254 bytes, including the
  // unused tail of the last sector).
  for(uint8_t block=2; block<count && ok; block++)
    {
      twDbgBlock = block;
      if( !m_currentDevice->epyxReadSector(ts[block][0], ts[block][1], sec) )
        { ok = false; twDbgWhere = 7; break; }

      noInterrupts();
      uint16_t bootFail = twSendBootBlock(sec + 2, block==2 ? 500000UL : 5000UL);
      if( bootFail )
        {
          ok = false;
          twDbgWhere = (uint8_t)(bootFail >> 8);
          twDbgByte = (uint16_t)(bootFail & 0xFF);
        }
      interrupts();
      timer_reset();

      // Give the C64 a moment to run its between-block progress code while it
      // is held at TKATN1; this also feeds the interrupt watchdog.
      if( ok && block+1<count ) delayMicrosecondsISafe(100);
    }

  writePinCLK(HIGH);
  writePinDATA(HIGH);
  setATNInterruptEnabled(atnInterruptWasEnabled);

  if( ok && m_currentDevice ) m_currentDevice->transwarpSetSignature(true);

  twDbgFailUs = micros();
  Debug_printv("transwarp: boot TS[%u/%u] %s blocks[%u] where[%u] blk[%u] byte[%u] lines[%02X] t[%u/%u/%u]",
               bootT, bootS, ok ? "done" : "failed", count-2, twDbgWhere, twDbgBlock, twDbgByte,
               twDbgLines, twDbgEntryUs, twDbgChainUs, twDbgFailUs);

  if( !readPinATN() ) atnRequest();
  return ok;
}

#endif
