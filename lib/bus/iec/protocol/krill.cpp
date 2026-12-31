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
// Krill's loader. Ported from sd2iec's fl-krill.c (Ingo Korb, GPL v2).
//
// Nine revisions between r58 and r192, and unlike Bitfire the differences are
// not confined to a table -- which line requests, which line carries data,
// what the two metadata bytes in front of a block mean, and even which line
// means "ready" all move between revisions. Everything below that branches on
// the variant does so because the wire behaviour genuinely differs.
//
// A file is asked for BY NAME, except that a request of one or two bytes which
// look like a valid track and sector is taken as a direct block address --
// sd2iec notes this misreads a one-character filename whose PETSCII code is
// 41 or less, and that no affected production is known.
//
// Three things are deliberately not supported, all of which need to run 6502
// code on a real drive:
//
//   - Custom drive-code upload (r186's Scramble Infinity, and r192's, which
//     announces itself by sending a name longer than 17 bytes).
//   - The save plugin, which backs up drive memory and writes it back.
//   - Fast serial (burst) transfer on r184 and later, which needs a C128's
//     hardware shift register. Those revisions fall back to the two-bit
//     protocol, which they also speak.
//
// The uploaded drive code itself is consumed and discarded: which revision it
// is has already been decided by the CRC of that same upload (see fastload.h),
// so there is nothing left for it to tell us.
// -----------------------------------------------------------------------------

#include "../IECBusHandlerInternal.h"
#include <string.h>

#if defined(IEC_FP_KRILL) && defined(IEC_IMPL_SOFTLOAD)

#define KR_CBM_NAME_LENGTH 16
#define KR_R192_NAME_LENGTH (KR_CBM_NAME_LENGTH+1)

// The closing wait takes the final ATN edge of the block: the computer's
// fourth sample write for the last byte, 18 cycles after the edge that
// released the last pair. In step this returns almost at once. If an edge
// was missed, the pair stream stays shifted and this line never comes while
// the computer polls for the next block; the long bound ends the session so
// the board recovers instead of sitting in IRAM with interrupts off.
#define KR_ATN_READY_TIMEOUT_MS 10000

// Productions that need a pause between blocks, keyed by the CRC of the
// previous file (sd2iec fl-krill.c file_quirks).
struct KrillQuirk { uint16_t crc; uint8_t blockDelayMs; };
static const KrillQuirk s_krQuirks[] = {
  { 0x1ba6,  20 }, // coma light 13 / SAMPLE
  { 0xe5ac,  80 }, // coma light 13 / PICDAT
  { 0xfe43,  80 }, // protogeo 100% / 13th file
  { 0x7f19, 120 }, // pearls for pigs / 03
  { 0x8e1e,  20 }, // cause of death / PLOTBALL
  { 0xe3cb,  80 }, // the wild bunch / 02
  { 0xcea3, 100 }, // out of contex / FREE NAME KEK3
  { 0x449f, 160 }, // flashbang / 0002
  { 0x279d,  20 }, // vicious sid 2 / LOADER for CREDITS
  { 0x3493,  20 }, // vicious sid 2 / LOADER for GREETS1
  { 0xd366,  80 }, // we are all connected / UO
  { 0x0974, 240 }, // time paradox 90% / F3
  { 0x24ba, 240 }, // time paradox 90% / F5
  { 0xa139, 240 }, // time paradox 90% / F7
  { 0x9d06, 240 }, // time paradox 90% / C2
  { 0, 0 }
};


// One byte, clocked by the computer: a bit per edge of the clock line, with
// the data line's sense inverted. Three line pairings are used: r164 reads its
// filename with ATN as the data line, r159 and later clock on DATA, and
// everything earlier clocks on CLK.
bool IECBusHandler::krillReadByte(uint8_t rxtx, uint8_t &data, bool atnData)
{
  bool clkOnData = (rxtx==IEC_FLRX_KRILL_CLOCK) && !atnData;

  uint8_t b = 0;
  bool prev = clkOnData ? readPinDATA() : readPinCLK();

  for(uint8_t i=8; i!=0; i--)
    {
      uint32_t start = micros();
      while( (clkOnData ? readPinDATA() : readPinCLK()) == prev )
        {
          if( !isResetPinIdle() ) return false;
          if( (micros()-start) > 90000UL ) return false;   // 90ms: host reset
        }

      delayMicrosecondsISafe(2);
      prev = clkOnData ? readPinDATA() : readPinCLK();
      bool bit = atnData ? readPinATN() : (clkOnData ? readPinCLK() : readPinDATA());
      b = (uint8_t)((b >> 1) | (bit ? 0 : 0x80));
    }

  data = b;
  return true;
}


bool IEC_IMAGE_CODE(clocked, IECBusHandler::krillSendByte)(uint8_t rxtx, uint8_t b)
{
  if( rxtx==IEC_FLRX_KRILL_58PRE )
    {
      // r58pre shuffles its bits on the way out: bit pairs {7,5} {6,4}
      // {3,1} {2,0} (sd2iec encoding_r58pre). Worked out from the bit numbers
      // rather than read from a table so this stays out of flash while the
      // computer is clocking.
      uint8_t v = (uint8_t) ~b;
      for(uint8_t k=0; k<4; k++)
        {
          uint8_t o = 0;
          uint8_t sh = (uint8_t)((k<2 ? 7 : 5) - k);
          if( v & (uint8_t)(1u << sh) )     o |= 0x01;
          if( v & (uint8_t)(1u << (sh-2)) ) o |= 0x02;

          if( k & 1 )
            { if( !fastWaitATN(LOW, 1000) ) return false; }
          else
            { if( !fastWaitATN(HIGH, 1000) ) return false; }

          writePinCLK (o & 1);
          writePinDATA(o & 2);
        }

      return true;
    }

  return clockedWriteByte(b, 1000);
}


// One whole timed block: data ready, metadata, payload, the closing
// acknowledge and busy. Runs from IRAM, including the CRC update between
// payload bytes (sd2iec keeps it inside the loop as well): the computer
// samples CLK/DATA about 10 us after it toggles ATN, and a flash cache miss
// between those steps is longer than that.
bool IEC_IMAGE_CODE(clocked, IECBusHandler::krillSendBlock)(uint8_t rxtx, uint8_t variant,
                                           const uint8_t *hdr, uint8_t hdrLen,
                                           const uint8_t *data, uint16_t dataLen,
                                           uint16_t &crc)
{
  // data ready -- r164 signals on the opposite lines from everything else
  writePinDATA(variant == IEC_FLV_KRILL_R164);
  writePinCLK (variant != IEC_FLV_KRILL_R164);

  if( variant <= IEC_FLV_KRILL_R146 )
    {
      if( !fastWaitATN(LOW, 1000) ) return false;
    }

  for(uint8_t i=0; i<hdrLen; i++)
    { if( !krillSendByte(rxtx, hdr[i]) ) return false; }

  for(uint16_t i=0; i<dataLen; i++)
    {
      uint8_t b = data[i];
      if( !krillSendByte(rxtx, b) ) return false;
      crc ^= b;
      for(uint8_t j=0; j<8; j++)
        crc = (crc & 1) ? (uint16_t)((crc >> 1) ^ 0xA001) : (uint16_t)(crc >> 1);
    }

  // the two-bit sender leaves the last pair unacknowledged; the closing wait
  // is for the computer's final sample write, which also ends its receive
  // loop. The long bound only matters when an edge was missed.
  if( !fastWaitATN(HIGH, KR_ATN_READY_TIMEOUT_MS) ) return false;

  // busy
  writePinCLK (variant == IEC_FLV_KRILL_R164);
  writePinDATA(variant != IEC_FLV_KRILL_R164);

  return true;
}


// Consume the drive code the computer uploads. Its bytes are not kept: the CRC
// of this same upload is what already identified the revision. The handshake
// and the line pairing depend on the revision (sd2iec load_drivecode).
bool IECBusHandler::krillLoadDrivecode(uint8_t rxtx, uint8_t variant)
{
  (void) rxtx;

  uint8_t readRxtx = (variant >= IEC_FLV_KRILL_R159) ? IEC_FLRX_KRILL_CLOCK
                                                      : IEC_FLRX_KRILL_DATA;

  // The drive signals ready on CLK, then waits for the computer to pull ATN
  // (>= r184) or DATA (earlier) low before releasing CLK and receiving.
  writePinCLK(LOW);

  uint32_t start = micros();
  bool waitAtn = (variant >= IEC_FLV_KRILL_R184);
  while( waitAtn ? readPinATN() : readPinDATA() )
    {
      if( !isResetPinIdle() ) { writePinCLK(HIGH); return false; }
      if( (micros()-start) > 1000000UL ) { writePinCLK(HIGH); return false; }
    }

  writePinCLK(HIGH);
  writePinDATA(HIGH);
  delayMicrosecondsISafe(2);

  // Once the last build-time option byte has arrived, hold the busy line so
  // the first request cannot arrive while the rest of the upload drains
  // (sd2iec ld_variants: busy starts at max option offset + 2).
  uint16_t busyAt;
  switch( variant )
    {
    case IEC_FLV_KRILL_R184: busyAt = 0x386; break;
    case IEC_FLV_KRILL_R186: busyAt = 0x3a3; break;
    case IEC_FLV_KRILL_R164: busyAt = 0x435; break;
    case IEC_FLV_KRILL_R146: busyAt = 0x3fb; break;
    case IEC_FLV_KRILL_R58:  busyAt = 0x344; break;
    default:                 busyAt = 0x0F1; break;
    }

  uint16_t i = 0;
  bool timedOut = false;
  while( true )
    {
      uint8_t b;
      if( !krillReadByte(readRxtx, b, false) )
        {
          timedOut = isResetPinIdle();
          break;
        }

      if( i == busyAt )
        {
          if( variant >= IEC_FLV_KRILL_R184 ) writePinCLK(LOW);
          else if( variant == IEC_FLV_KRILL_R164 ) writePinDATA(LOW);
        }
      i++;
    }

  if( !timedOut ) return false;

  writePinCLK(LOW);
  if( variant < IEC_FLV_KRILL_R184 ) writePinDATA(LOW);
  return true;
}


// Read the name of the file being asked for. One or two bytes that look like a
// valid track and sector are taken as a block address instead -- see the
// header comment about the one-character-filename case that misreads.
int16_t IECBusHandler::krillReadFilename(uint8_t rxtx, uint8_t variant,
                                         char *name, uint8_t maxLen, bool allowTS)
{
  uint8_t limit = (variant >= IEC_FLV_KRILL_R192) ? (KR_R192_NAME_LENGTH+2) : maxLen;

  writePinCLK(HIGH);
  writePinDATA(HIGH);

  uint8_t i = 0;
  for(; i<limit; i++)
    {
      uint8_t b;
      if( !krillReadByte(rxtx, b, variant==IEC_FLV_KRILL_R164) ) return -1;
      name[i] = (char) b;
      if( b==0 ) break;

      // A plausible track/sector pair ends the request early. Only <= r146
      // supports track/sector addressing; once it starts it stays for the
      // rest of the session (sd2iec ts_load). Later revisions use names.
      if( i==1 && allowTS && variant <= IEC_FLV_KRILL_R146 )
        {
          uint8_t t = (uint8_t) name[0], sec = (uint8_t) name[1];
          uint8_t spt = m_currentDevice->sectorsPerTrack(t);
          if( t>0 && spt>0 && sec<spt ) { i = 2; break; }
        }
    }

  if( variant != IEC_FLV_KRILL_R164 ) writePinCLK(LOW);
  writePinDATA(LOW);

  if( i==0 )
    {
      name[0] = '*';   // match the next file
      name[1] = 0;
    }
  else
    {
      // a full-length name has no trailing zero from the host
      name[i] = 0;

      if( maxLen < KR_CBM_NAME_LENGTH )
        {
          // only maxLen characters have to match, so the rest is a prefix
          name[maxLen]   = '*';
          name[maxLen+1] = 0;
        }
    }

  return i;
}


// Build the two metadata bytes that precede a block. Every revision means
// something different by them, which is why this is a switch and not a table.
void IECBusHandler::krillBlockHeader(uint8_t variant, uint8_t bi, uint8_t lastUsed,
                                     bool eoi, uint8_t hd[2])
{
  switch( variant )
    {
    case IEC_FLV_KRILL_R58PRE:
    case IEC_FLV_KRILL_R58:
    case IEC_FLV_KRILL_R146:
      // here the EOF marker is the status byte instead
      hd[0] = bi;
      hd[1] = (uint8_t)(lastUsed - 2);
      break;

    case IEC_FLV_KRILL_R159:
    case IEC_FLV_KRILL_R164:
      hd[0] = (uint8_t)(0x82 - (eoi?1:0));
      hd[1] = !eoi ? (uint8_t)(bi+2) : (uint8_t)(~lastUsed + 2);
      break;

    case IEC_FLV_KRILL_R184:
      hd[0] = (uint8_t)(2 | (eoi?1:0));
      hd[1] = !eoi ? (uint8_t)(bi+2) : (uint8_t)(~lastUsed + 1);
      break;

    default:   // r186 and later swap the two
      hd[0] = !eoi ? (uint8_t)(bi+1) : (uint8_t)(~lastUsed + 1);
      hd[1] = (uint8_t)(2 | (eoi?1:0));
      break;
    }
}


bool IECBusHandler::krillSendFile(uint8_t rxtx, uint8_t variant, const char *name,
                                  bool byTS, uint16_t &fileCrc)
{
  uint8_t blockDelay = 0;
  for(const KrillQuirk *q = s_krQuirks; q->crc!=0; q++)
    if( q->crc==fileCrc ) { blockDelay = q->blockDelayMs; break; }

  bool found;
  uint8_t track = 0, sector = 0;
  uint8_t got = 0;
  bool eoi = false;
  bool haveNext = false;
  uint8_t nextByte = 0;

  // Read one 254-byte block from the open file. A full block needs a one-byte
  // peek to know whether the file ends on the block boundary: IECFileDevice
  // stops reading as soon as the requested count is reached, so its EOI flag
  // is only set when the next read comes back empty. Keep the peeked byte for
  // the next block.
  auto readBlock = [&]() -> uint8_t
  {
    uint8_t n = 0;
    m_currentDevice->talk(0);
    m_inTask = false;
    if( haveNext )
      {
        m_buffer[2] = nextByte;
        n = 1;
        haveNext = false;
      }
    n += m_currentDevice->read(m_buffer+2+n, (uint8_t)(254-n));
    if( n==254 )
      {
        uint8_t b;
        if( m_currentDevice->read(&b, 1)==0 )
          eoi = true;
        else
          { nextByte = b; haveNext = true; }
      }
    else
      eoi = true;
    m_inTask = true;
    return n;
  };

  if( byTS )
    {
      track  = (uint8_t) name[0];
      sector = (uint8_t) name[1];
      found  = m_currentDevice->epyxReadSector(track, sector, m_buffer);
    }
  else
    {
      m_currentDevice->listen(0xF0);
      bool sent = true;
      for(uint8_t i=0; name[i] && sent; i++)
        {
          int8_t w;
          while( (w = m_currentDevice->canWrite())<0 )
            if( !isResetPinIdle() ) { sent = false; break; }

          if( sent && w>0 )
            m_currentDevice->write((uint8_t)name[i], name[i+1]==0);
          else
            sent = false;
        }
      // Krill requests are raw directory names (e.g. ",+"), not CBM OPEN specs.
      m_currentDevice->m_rawFilenameOpen = true;
      m_currentDevice->unlisten();

      // Process the open and read the first block now: a failed open must
      // still answer the computer with the 0xFF "not found" marker.
      found = sent;
      got = 0;
      if( found )
        {
          got = readBlock();
          if( got==0 && m_currentDevice->openFailed() ) found = false;
        }
      m_currentDevice->m_rawFilenameOpen = false;
    }

  if( found ) fileCrc = 0xFFFF;

  // Missing named files answer 0xFF. Only a "next file" request at the end of
  // the directory gets the EOF marker instead (sd2iec send_file).
  uint8_t hd[2] = { 0xFF, 0 };
  if( !found && name[0]=='*' )
    hd[0] = (variant > IEC_FLV_KRILL_R146) ? 0 : 0xFE;

  uint8_t bi = 0;
  bool ok = true;

  while( ok )
    {
      uint16_t n = 0;
      bool last = true;

      if( found )
        {
          if( byTS )
            {
              // a block chain: byte 0 is the next track, 0 when this is the last
              last = (m_buffer[0]==0);
              n    = last ? (uint16_t)(m_buffer[1]) : 255;
              krillBlockHeader(variant, bi, (uint8_t)n, last, hd);
            }
          else
            {
              last = eoi;
              n = (uint16_t)(got + 1);
              krillBlockHeader(variant, bi, (uint8_t)n, last, hd);
            }
        }

      noInterrupts();

      if( variant >= IEC_FLV_KRILL_R192 )
        {
          // data ready -- the exists check below samples CLK after releasing it
          writePinDATA(false);
          writePinCLK(true);

          // This check runs before every r192 block. r192 can also ask only
          // whether a file EXISTS, without loading it: host holds ATN low and
          // sets CLK low before the metadata goes out. Let the released CLK
          // line rise before sampling it (the ESP32 open-collector emulation
          // otherwise reads its own pull-down).
          delayMicrosecondsISafe(20);
          while( !readPinATN() && readPinCLK() )
            if( !isResetPinIdle() ) { ok = false; break; }

          if( ok && !readPinCLK() )
            {
              if( !fastWaitATN(HIGH, 1000) ) ok = false;
              writePinDATA(found);
              // The host pulls ATN low again to go on with the session.
              // Returning with ATN high ends the session in the outer loop,
              // and "done:" would release the reply before the host reads it.
              if( ok && !fastWaitATN(LOW, 50) ) ok = false;
              interrupts();
              break;
            }
        }

      // data ready, metadata, payload, closing acknowledge and busy all run
      // from IRAM; see krillSendBlock.
      if( ok )
        ok = krillSendBlock(rxtx, variant, hd, (uint8_t)(found ? 2 : 1),
                            m_buffer + 2, found ? (uint16_t)(n - 1) : 0, fileCrc);

      interrupts();

      if( !ok )
        {
          Debug_printv("krill: block send failed at block %u ATN[%d] CLK[%d] DATA[%d]",
                       bi, readPinATN()?1:0, readPinCLK()?1:0, readPinDATA()?1:0);
          break;
        }
      if( found && blockDelay!=0 ) delay(blockDelay);

      if( !found )
        {
          if( variant==IEC_FLV_KRILL_R58PRE && !fastWaitATN(LOW, 1000) ) ok = false;
          if( ok ) fastWaitATN(LOW, 1000);
          break;
        }

      if( (variant > IEC_FLV_KRILL_R146) && !fastWaitATN(LOW, 1000) )
        {
          Debug_printv("krill: request wait failed at block %u ATN[%d] CLK[%d] DATA[%d]",
                       bi, readPinATN()?1:0, readPinCLK()?1:0, readPinDATA()?1:0);
          break;
        }

      if( !last )
        {
          if( byTS )
            {
              uint8_t nt = m_buffer[0], ns = m_buffer[1];
              if( !m_currentDevice->epyxReadSector(nt, ns, m_buffer) ) { hd[0] = 0xFF; found = false; }
              else { bi++; continue; }
            }
          else
            {
              bi++;
              got = readBlock();
              if( got==0 ) { hd[0] = 0xFF; found = false; }
              continue;
            }
        }
      else
        {
          hd[0] = (variant > IEC_FLV_KRILL_R146) ? 0 : 0xFE;
          found = false;
        }
    }

  if( !byTS )
    {
      m_currentDevice->listen(0xE0);
      m_currentDevice->unlisten();
    }

  return ok;
}


bool IECBusHandler::runKrillLoader(uint8_t rxtx, uint8_t variant,
                                   const uint8_t *cmd, uint8_t cmdLen)
{
  uint16_t meAddr = (cmdLen>=5) ? (uint16_t)(cmd[3] | (cmd[4]<<8)) : 0;

#if defined(IEC_FP_KRILL) && defined(IEC_IMPL_SOFTLOAD)
  // r146 drvchkme is identified by its M-W CRC, then executed at $0300.
  if( variant==IEC_FLV_KRILL_R146 && meAddr==0x0300 && m_currentDevice )
    return m_currentDevice->krillDriveCheck();
#else
  (void) meAddr;
#endif

  bool atnInterruptWasEnabled = isATNInterruptEnabled();
  setATNInterruptEnabled(false);
  m_region.load(IECImage::Clocked);

  uint8_t maxLen = (variant != IEC_FLV_KRILL_R58PRE) ? KR_CBM_NAME_LENGTH : 2;

  // r192 announces itself with an id string in the M-E and carries its
  // parameters there. ID_FN_MAXLEN is byte 17 of the command:
  // M-E $0209 KRILL AD AD RV RV PF DR DT FL CF
  if( variant >= IEC_FLV_KRILL_R192 && cmdLen>=18 )
    maxLen = cmd[17];
  if( maxLen==0 || maxLen>KR_CBM_NAME_LENGTH ) maxLen = KR_CBM_NAME_LENGTH;

  bool failed = false;

  if( !krillLoadDrivecode(rxtx, variant) ) { failed = true; goto done; }

  // Wait for the host to assert ATN after the drive-code upload.
  {
    uint32_t start = micros();
    while( readPinATN() )
      {
        if( !isResetPinIdle() || (micros()-start) > 1000000UL ) { failed = true; goto done; }
      }
  }

  {
  // r159 and r184 and later request on DATA; the rest on ATN
  bool reqOnData = (variant==IEC_FLV_KRILL_R159 || variant >= IEC_FLV_KRILL_R184);
  uint16_t fileCrc = 0xFFFF;
  bool firstFile = true;
  bool tsLoad = false;
  char name[KR_R192_NAME_LENGTH+4];

  while( !readPinATN() )
    {
      writePinCLK (variant == IEC_FLV_KRILL_R164);
      writePinDATA(variant != IEC_FLV_KRILL_R164);

      // wait for a request
      while( !(reqOnData ? readPinDATA() : readPinATN()) )
        if( !isResetPinIdle() ) { failed = true; goto done; }

      delayMicrosecondsISafe(10);

      // both released means the computer has finished with us
      if( readPinDATA() && readPinATN() ) break;

      if( variant >= IEC_FLV_KRILL_R184 )
        {
          writePinCLK(HIGH);
          delayMicrosecondsISafe(2);
        }

      // r186 and later use CLK to say "this is a custom drive-code upload",
      // which is not supported -- see the header comment
      if( variant >= IEC_FLV_KRILL_R186 && !readPinCLK() ) break;

      int16_t len = krillReadFilename(rxtx, variant, name, maxLen, tsLoad || firstFile);
      if( len < 0 ) { failed = true; break; }

      // more than 17 bytes can only be r192 announcing a drive-code upload
      if( len > KR_R192_NAME_LENGTH ) break;

      bool byTS = (len==2 && (tsLoad || firstFile) && variant <= IEC_FLV_KRILL_R146);
      if( byTS ) tsLoad = true;
      firstFile = false;

      if( !krillSendFile(rxtx, variant, name, byTS, fileCrc) ) { failed = true; break; }

      // r192 leaves the request line high for the next file as soon as the
      // EOF marker is acknowledged; waiting for a drop would deadlock.
      if( variant < IEC_FLV_KRILL_R192 )
        while( reqOnData ? readPinDATA() : readPinATN() )
          if( !isResetPinIdle() ) { failed = true; goto done; }
    }
  }

 done:
  writePinCLK(HIGH);
  writePinDATA(HIGH);
  setATNInterruptEnabled(atnInterruptWasEnabled);

  if( !readPinATN() )
    {
      if( failed )
        {
          // The computer may still be holding ATN low from the clocked
          // transfer or a decompression pause. That low level is not a new
          // ATN request; wait for ATN to be released before answering again.
          Debug_printv("krill: transfer failed with ATN low, waiting for release");
          markAtnStuck();
        }
      else
        {
          Debug_printv("krill done: ATN low, requesting ATN");
          atnRequest();
        }
    }

  return true;
}

#endif
