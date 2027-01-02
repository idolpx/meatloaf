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
// N0SD0S F128 file read. The computer sends one request byte; the low seven
// bits select file NN.GA (two uppercase hex digits). Newer N0SD0S disks pack
// those files into one IFFL container instead: the intro uploads a table of
// 24-bit start offsets to drive RAM $0400 / $0480 / $0780, and the same
// request byte indexes that table.
// NN.GA receivers want 254-byte blocks:
//   - full block: header 0x00, then 254 bytes
//   - last partial block: header byte_count+2, then byte_count bytes
//   - end of file (empty file or exact multiple): header 0x01
// The Robocop-family IFFL receiver reads that first header, then a raw
// byte stream. A second block header is stored as file data and the load
// desynchronises, so an IFFL request sends the header once and then the
// rest of the file with no further headers.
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

#include "../IECConfig.h"
#if defined(IEC_FP_N0SD0S) && defined(IEC_IMPL_SOFTLOAD) && !defined(MEATLOAF_VICE)
#include "../../../device/iec/meatloaf.h"
#include "../../../device/iec/drive.h"
#include "../../../fuji/fujiDisk.h"
#include "../../../../include/debug.h"
#endif

#include "../IECBusHandlerInternal.h"

#if defined(IEC_FP_N0SD0S) && defined(IEC_IMPL_SOFTLOAD)

#ifndef DRAM_ATTR
#define DRAM_ATTR
#endif

#if defined(MEATLOAF_VICE)
// The library has no disk drives, so no device has an IFFL container.
struct iecDrive
{
  const char *n0sd0sContainer() { return nullptr; }
  bool n0sd0sFileOffset(uint8_t, uint32_t &) { return false; }
};
static iecDrive *n0sd0sDrive(IECDevice *) { return nullptr; }
#else
static iecDrive *n0sd0sDrive(IECDevice *dev)
{
  if( dev==nullptr ) return nullptr;
  uint8_t id = dev->getDeviceNumber();
  for(int i=0; i<MAX_DISK_DEVICES; i++)
    {
      fujiDisk *disk = Meatloaf.get_disks(i);
      if( disk!=nullptr && disk->disk_dev.getDeviceNumber()==id )
        return &disk->disk_dev;
    }
  return nullptr;
}
#endif

bool IECBusHandler::openN0SD0SFile(const char *name)
{
  m_currentDevice->listen(0xF0);
  bool ok = true;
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
  return ok;
}

bool IECBusHandler::skipN0SD0SBytes(uint32_t count)
{
  while( count>0 )
    {
      uint8_t want = count>254 ? 254 : (uint8_t)count;
      m_currentDevice->talk(0);
      m_inTask = false;
      uint8_t got = m_currentDevice->read(m_buffer, want);
      m_inTask = true;
      if( got==0 ) return false;
      count -= got;
    }
  return true;
}

// DRAM_ATTR: the Defender sender reads this inside the timed byte. A flash
// table stalls on a cache miss, and the C64 samples on a fixed delay.
static const DRAM_ATTR uint8_t s_n0sd0sLineTable[16] =
{
  0x0F, 0x07, 0x0D, 0x05, 0x0B, 0x03, 0x09, 0x01,
  0x0E, 0x06, 0x0C, 0x04, 0x0A, 0x02, 0x08, 0x00
};

// Receive one byte, most significant bit first. Returns false when the
// computer asserts ATN or the board is reset, which ends the session.
// Not RAMFUNC: the receive is handshaked, and the IRAM is needed by the
// Defender sender, whose computer samples on a fixed delay.
bool IECBusHandler::receiveN0SD0SByte(uint8_t &data, bool lsbFirst)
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
          if( !isATNIdleFiltered() || !isResetPinIdle() ) return false;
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

      if( lsbFirst )
        {
          // Defender pulls CLK for a 0 and DATA for a 1, the opposite of the
          // other n0sd0s senders. The acknowledge still follows the line that
          // was pulled.
          value = (uint8_t)((value >> 1) | (bit ? 0x00 : 0x80));
        }
      else
        value = (uint8_t)((value << 1) | (bit ? 1 : 0));

      // acknowledge on the line the computer did not use
      if( bit ) writePinDATA(LOW); else writePinCLK(LOW);
      delayMicrosecondsISafe(2);

      // wait for the computer to release its line
      if( bit )
        {
          while( true )
            {
              if( !isATNIdleFiltered() || !isResetPinIdle() ) return false;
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
              if( !isATNIdleFiltered() || !isResetPinIdle() ) return false;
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


// Defender of the Crown uses the same four line states as the other n0sd0s
// senders, but its receiver does not start a byte by pulling DATA low. The
// drive releases both lines, waits until the computer has released them too,
// then writes the four states. The computer samples about 8 us apart.
//
// The wait and the four writes stay in IRAM. The computer starts its sample
// clock when it sees the lines released, so a flash miss after that point
// delays phase 1 and the first sample lands on the wrong state.
bool IECBusHandler::transmitDefenderByte(uint8_t value)
{
  uint8_t pLow  = s_n0sd0sLineTable[value & 0x0F];
  uint8_t qLow  = (uint8_t)((pLow << 1) & 0x0A);
  uint8_t pHigh = s_n0sd0sLineTable[(value >> 4) & 0x0F];
  uint8_t qHigh = (uint8_t)((pHigh << 1) & 0x0A);

  // CLK stays low until the IRAM sender releases it. A sector read runs
  // flash code, and releasing here would start the computer's sample clock
  // while this wrapper and timer_init are still coming back from flash.
  timer_init();

  // The computer holds both lines released for the whole lead-in. A 1 us
  // release is the drive letting go while the receiver is still finishing
  // the previous byte; starting on that pulse sends a byte nobody samples,
  // and the stored stream then skips every other sector byte.
  // The wait itself is in IRAM: once both lines rise, a flash miss before
  // the lead-in timer starts shifts every sample.
  return transmitDefenderPhases(pLow, qLow, pHigh, qHigh);
}

bool IEC_IMAGE_CODE(n0sd0s, IECBusHandler::transmitDefenderPhases)(uint8_t pLow, uint8_t qLow,
                                                    uint8_t pHigh, uint8_t qHigh)
{
  writePinCLK(HIGH);
  writePinDATA(HIGH);

  while( true )
    {
      timer_reset();
      timer_start();
      while( !readPinCLK() || !readPinDATA() )
        {
          if( !isATNIdleFiltered() || !isResetPinIdle() ) return false;
#ifdef ESP_PLATFORM
          if( !timer_less_than(IWDT_FEED_TIME) )
            { interrupts(); noInterrupts(); timer_reset(); }
#endif
        }

      timer_reset();
      timer_start();
      bool held = true;
      while( timer_less_than(8) )
        {
          if( !readPinCLK() || !readPinDATA() ) { held = false; break; }
          if( !isATNIdleFiltered() || !isResetPinIdle() ) return false;
        }
      if( held ) break;
    }

  writePinCLK(!(pLow & 0x08));
  writePinDATA(!(pLow & 0x02));
  timer_wait_until(16);
  writePinCLK(!(qLow & 0x08));
  writePinDATA(!(qLow & 0x02));
  timer_wait_until(24);
  writePinCLK(!(pHigh & 0x08));
  writePinDATA(!(pHigh & 0x02));
  timer_wait_until(32);
  writePinCLK(!(qHigh & 0x08));
  writePinDATA(!(qHigh & 0x02));
  timer_wait_until(40);

  // The computer starts the next byte as soon as CLK is high. Leaving the
  // last phase on the pins lets it begin while the next sector is still
  // being read, and those samples are not the sector data. Hold CLK low
  // until the next byte is ready, the same idle state the other n0sd0s
  // sender uses.
  timer_wait_until(43);
  writePinCLK(LOW);
  writePinDATA(HIGH);
  return true;
}


static uint8_t defenderSectorsOnTrack(uint8_t track)
{
  if( track>=1 && track<=17 ) return 21;
  if( track<=24 ) return 19;
  if( track<=30 ) return 18;
  if( track<=35 ) return 17;
  return 0;
}

// Stage 1 of the Defender crack scans the disk and writes a track/sector
// table. Meatloaf does not execute that 6502, so the same walk is done here.
// The first sector of the container supplies the initial table bytes and the
// per-command start offsets. Returns the number of table entries.
uint8_t IECBusHandler::defenderBuildTables(uint8_t *page)
{
  IECDevice *dev = m_currentDevice;
  if( dev==nullptr || !dev->epyxReadSector(17, 0, page) )
    return 0;
  if( page[0]!=0x11 || page[1]!=0x0A )
    return 0;

  uint8_t tabSec[80];
  uint8_t tabTrk[80];
  for(uint8_t i=0; i<80; i++)
    {
      tabSec[i] = page[0x5A+i];
      tabTrk[i] = page[0xAD+i];
    }

  uint8_t track = 17, sector = 0;
  uint8_t count = 0, lo = 0, hi = 0;
  uint16_t steps = 0;
  uint8_t sectorBuf[256];

  while( track && steps<2000 )
    {
      steps++;
      uint8_t spt = defenderSectorsOnTrack(track);
      if( spt==0 ) return 0;

      uint8_t nextSec[21];
      uint8_t nextTrk[21];
      for(uint8_t s=0; s<spt; s++)
        {
          if( !dev->epyxReadSector(track, s, sectorBuf) )
            return 0;
          nextTrk[s] = sectorBuf[0];
          nextSec[s] = sectorBuf[1];
        }

      uint8_t x = sector;
      uint16_t inner = 0;
      while( inner<800 )
        {
          inner++;
          if( count<80 && lo==tabSec[count] && hi==tabTrk[count] )
            {
              tabSec[count] = x;
              tabTrk[count] = track;
              count++;
              continue;
            }
          lo++;
          if( lo==0 ) hi++;

          if( x>=spt ) return 0;
          uint8_t ns = nextSec[x];
          uint8_t nt = nextTrk[x];
          if( nt==0 )
            {
              for(uint8_t i=0; i<count; i++)
                {
                  page[0x5A+i] = tabSec[i];
                  page[0xAD+i] = tabTrk[i];
                }
              return count;
            }
          if( nt==track )
            {
              x = ns;
              continue;
            }
          track = nt;
          sector = ns;
          break;
        }
      if( inner>=800 ) return 0;
    }
  return 0;
}

bool IEC_IMAGE_CODE(n0sd0s, IECBusHandler::transmitN0SD0SByte)(uint8_t value, bool detectRequest)
{
  uint8_t pLow  = s_n0sd0sLineTable[value & 0x0F];
  uint8_t qLow  = (uint8_t)((pLow << 1) & 0x0F);
  uint8_t pHigh = s_n0sd0sLineTable[(value >> 4) & 0x0F];
  uint8_t qHigh = (uint8_t)((pHigh << 1) & 0x0F);

  // The computer waits for CLK high in L5694. Hold it low while we get ready,
  // then release it and wait for the computer's DATA low start pulse. For an
  // EOF header the caller holds CLK low while it closes the file; release it
  // here just before we start waiting, not earlier.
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
      if( !isATNIdleFiltered() || !isResetPinIdle() ) return false;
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
      // A receive start releases DATA by ~8.5 us; a new request holds DATA
      // low for ~18 us. Sample at 9 us: 8 us is still inside the receive pulse
      // and treats the next block header as a request.
      timer_wait_until(9);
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
// Not RAMFUNC: the timed codec is transmitN0SD0SByte. Leaving this loop in
// IRAM filled iram0_0_seg to 216 bytes free, and a leftover of 212-219 bytes
// makes tlsf_add_pool abort at boot.
bool IECBusHandler::sendN0SD0SBlock(uint8_t header,
                            const uint8_t *payload, uint8_t count, bool *aborted,
                            bool detectRequest)
{
  *aborted = false;

  if( !transmitN0SD0SByte(header, detectRequest) )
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
      if( !transmitN0SD0SByte(payload[i]) )
        {
          if( !isATNIdleFiltered() || !isResetPinIdle() ) *aborted = true;
          return false;
        }
    }

  return true;
}


bool IECBusHandler::runN0SD0SLoader(uint16_t address)
{
  bool atnInterruptWasEnabled = isATNInterruptEnabled();
  setATNInterruptEnabled(false);
  m_region.load(IECImage::N0SD0S);

  // Defender of the Crown's sender starts the 8-bit request immediately and
  // shifts least-significant bit first. The both-lines handshake below eats
  // that first bit, so the drive then waits for a bit the computer never
  // sends. Other n0sd0s loaders send a separate start pulse and most-
  // significant bit first.
  bool defender = address==0x07A0;
  uint8_t defenderPage[256];
  uint8_t defenderEntries = 0;
  if( defender )
    defenderEntries = defenderBuildTables(defenderPage);

  // Let the M-E command finish releasing the bus before looking for the
  // computer's L5720 start.
  writePinCLK(HIGH);
  writePinDATA(HIGH);
  delayMicrosecondsISafe(200);

  while( isATNIdleFiltered() )
    {
      if( !defender )
        {
          // The computer pulls a line low when it enters L5720, then waits for
          // both lines low. Pull both low briefly and release so it can send.
          while( readPinCLK() && readPinDATA() )
            {
              if( !isATNIdleFiltered() || !isResetPinIdle() ) goto leave;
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
              if( !isATNIdleFiltered() || !isResetPinIdle() ) goto leave;
              delayMicrosecondsISafe(5);
              settle++;
            }
        }

      uint8_t req;
      bool ok;
      noInterrupts();
      ok = receiveN0SD0SByte(req, defender);
      if( ok )
        {
          // C64 waits for CLK high before starting a byte. Hold CLK low
          // before interrupts or logging: receiveN0SD0SByte releases CLK
          // high, and the C64 starts its header receive at once. If CLK
          // stays high while we log/open, the C64 clocks in 0xFF as the
          // header, sets its limit to $FF, and stores 253 bytes with the
          // real header and data pushed down the buffer (file data at
          // $0502+N instead of $0502).
          writePinCLK(LOW);
          writePinDATA(HIGH);
        }
      interrupts();
      if( !ok ) break;

      Debug_printv("n0sd0s request[%02X] defender[%d]", req, defender ? 1 : 0);

      if( defender )
        {
          // The crack's stage 2 sends a sector chain, not an IFFL slice and
          // not an NN.GA file. Command $28 is START GAME: table entry $28
          // through the sector before entry $29.
          if( defenderEntries<2 || req>=defenderEntries-1 )
            {
              Debug_printv("n0sd0s defender no table for request[%02X] entries[%u]", req, defenderEntries);
              break;
            }

          uint8_t track = defenderPage[0xAD+req];
          uint8_t sector = defenderPage[0x5A+req];
          uint8_t stopTrack = defenderPage[0xAD+req+1];
          uint8_t stopSector = defenderPage[0x5A+req+1];
          uint8_t start = (uint8_t)(defenderPage[0x07+req] + 2);
          Debug_printv("n0sd0s defender cmd[%02X] start[%u/%u] stop[%u/%u] off[%02X]",
                       req, track, sector, stopTrack, stopSector, defenderPage[0x07+req]);

          bool aborted = false;
          bool firstSector = true;
          uint16_t sent = 0;
          uint8_t sectorBuf[256];
          while( !aborted )
            {
              if( !m_currentDevice->epyxReadSector(track, sector, sectorBuf) )
                {
                  aborted = true;
                  break;
                }

              // The 1541 sends the start index once, then that sector from the
              // index through byte 255. Every later sector is bytes 2..255.
              // The C64 reads the index as its store pointer and, on the next
              // page, starts at byte 2. Repeating the index on every sector
              // desynchronises the receiver after the first page.
              uint16_t from = firstSector ? start : 2;
              noInterrupts();
              if( firstSector )
                {
                  if( !transmitDefenderByte(start) )
                    aborted = true;
                  firstSector = false;
                }
              for( uint16_t i=from; !aborted && i<256; i++ )
                {
                  if( !transmitDefenderByte(sectorBuf[i]) )
                    aborted = true;
                }
              interrupts();
              if( aborted ) break;
              sent++;

              if( track==stopTrack && sector==stopSector )
                break;

              uint8_t nextTrack = sectorBuf[0];
              uint8_t nextSector = sectorBuf[1];
              if( nextTrack==0 ) break;
              track = nextTrack;
              sector = nextSector;
              if( sent>120 ) break;
            }

          Debug_printv("n0sd0s defender sent[%u] aborted[%d]", sent, aborted ? 1 : 0);
          writePinCLK(HIGH);
          writePinDATA(HIGH);
          if( aborted || !isATNIdleFiltered() ) break;
          // The C64 leaves DATA low until it sees CLK high, then releases the
          // bus and only afterwards pulls a line for the next request. Reading
          // that leftover DATA-low as a request bit pulls CLK back down, the
          // C64 never releases DATA, and both lines stay low.
          while( !readPinCLK() || !readPinDATA() )
            {
              if( !isATNIdleFiltered() || !isResetPinIdle() ) goto leave;
            }
          continue;
        }

      char name[9];
      uint8_t file = req & 0x7F;
      snprintf(name, sizeof(name), "%02X.GA*", file);

      uint8_t got = 0;
      iecDrive *drive = n0sd0sDrive(m_currentDevice);
      const char *container = drive!=nullptr ? drive->n0sd0sContainer() : nullptr;
      uint32_t offset = 0;
      bool iffl = container!=nullptr && container[0] && drive->n0sd0sFileOffset(file, offset);
      // IFFL files share one container. The $0800 receiver counts its own
      // length and stops when that count wraps, which can be a few dozen
      // bytes past the next table entry. Cutting the stream at the table
      // leaves the receiver short, and the bytes it still clocks are then
      // mistaken for the next file request. Keep sending until the computer
      // stops. The next request seeks to its own table offset.
      uint32_t remain = 0;
      bool shortFile = false;
      if( iffl )
        {
          uint32_t next = 0;
          if( file<0x7F && drive->n0sd0sFileOffset((uint8_t)(file+1), next) && next>offset )
            {
              remain = next - offset;
              shortFile = remain<254;
            }
        }

      // IFFL disks have no NN.GA files. A failed GA directory scan delays the
      // first payload byte long enough for the C64 receiver to give up, so
      // serve the container as soon as the intro's offset table is present.
      if( iffl && openN0SD0SFile(container) && skipN0SD0SBytes(offset) )
        {
          uint8_t want = 254;
          if( shortFile ) want = (uint8_t)remain;
          Debug_printv("n0sd0s iffl file[%02X] offset[%lu] size[%lu] name[%s]",
                       file, (unsigned long)offset, (unsigned long)remain, container);
          m_currentDevice->talk(0);
          m_inTask = false;
          got = want ? m_currentDevice->read(m_buffer, want) : 0;
          m_inTask = true;
        }

      if( got==0 )
        {
          if( iffl )
            {
              m_currentDevice->listen(0xE0);
              m_currentDevice->unlisten();
            }
          ok = openN0SD0SFile(name);
          m_currentDevice->talk(0);
          m_inTask = false;
          got = ok ? m_currentDevice->read(m_buffer, 254) : 0;
          m_inTask = true;
        }

      // A missing file and an empty file both end the transfer with 0x01.
      if( got==0 )
        {
          bool eofSent;
          noInterrupts();
          eofSent = transmitN0SD0SByte(0x01, true);
          interrupts();
          if( eofSent )
            {
              writePinCLK(HIGH);
              writePinDATA(HIGH);
            }
          m_currentDevice->listen(0xE0);
          m_currentDevice->unlisten();
          if( !isATNIdleFiltered() ) break;
          continue;
        }

      bool done = false;
      bool closed = false;
      bool firstBlock = true;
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
          // After the first block the computer may have read enough and
          // started the next file request. A receive start is an ~8 us DATA
          // pulse; a request holds DATA low. Stop this file when that happens
          // so the request is not mistaken for the next block header.
          ok = sendN0SD0SBlock(header, m_buffer, count, &aborted, !firstBlock);
          interrupts();
          firstBlock = false;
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
              // Keep CLK low while the file closes. The computer waits for
              // CLK high before it pulses DATA for the next header; if CLK
              // rises before the close, that pulse can arrive while the
              // close is still running and be missed. transmitN0SD0SByte
              // raises CLK immediately before it starts waiting.
              writePinCLK(LOW);
              writePinDATA(HIGH);
              m_currentDevice->listen(0xE0);
              m_currentDevice->unlisten();
              closed = true;

              bool eofSent;
              noInterrupts();
              eofSent = transmitN0SD0SByte(0x01, true);
              interrupts();
              if( eofSent )
                {
                  writePinCLK(HIGH);
                  writePinDATA(HIGH);
                }
              done = true;
              break;
            }

          // IFFL: the first header has been sent. The rest of the file is a
          // raw stream; another header would be consumed as payload.
          if( iffl )
            {
              bool streamDone = false;
              while( !streamDone )
                {
                  uint8_t want = 254;
                  m_currentDevice->talk(0);
                  m_inTask = false;
                  got = want ? m_currentDevice->read(m_buffer, want) : 0;
                  m_inTask = true;
                  if( got==0 )
                    {
                      streamDone = true;
                      break;
                    }

                  noInterrupts();
                  for( uint8_t i=0; i<got; i++ )
                    {
                      if( !isATNIdleFiltered() || !isResetPinIdle() )
                        {
                          aborted = true;
                          ok = false;
                          break;
                        }
                      if( !transmitN0SD0SByte(m_buffer[i]) )
                        {
                          if( !isATNIdleFiltered() || !isResetPinIdle() ) aborted = true;
                          ok = false;
                          break;
                        }
                    }
                  interrupts();
                  if( !ok )
                    {
                      if( aborted ) break;
                      done = true;
                      streamDone = true;
                      break;
                    }
                }

              if( aborted || done )
                break;

              // Keep CLK low while the file closes. The computer waits for
              // CLK high before it pulses DATA for the next header; if CLK
              // rises before the close, that pulse can arrive while the
              // close is still running and be missed. transmitN0SD0SByte
              // raises CLK immediately before it starts waiting.
              writePinCLK(LOW);
              writePinDATA(HIGH);
              m_currentDevice->listen(0xE0);
              m_currentDevice->unlisten();
              closed = true;
              bool eofSent;
              noInterrupts();
              eofSent = transmitN0SD0SByte(0x01, true);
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
          uint8_t want = 254;
          m_currentDevice->talk(0);
          m_inTask = false;
          got = want ? m_currentDevice->read(m_buffer, want) : 0;
          m_inTask = true;
          if( got==0 )
            {
              // Keep CLK low while the file closes. The computer waits for
              // CLK high before it pulses DATA for the next header; if CLK
              // rises before the close, that pulse can arrive while the
              // close is still running and be missed. transmitN0SD0SByte
              // raises CLK immediately before it starts waiting.
              writePinCLK(LOW);
              writePinDATA(HIGH);
              m_currentDevice->listen(0xE0);
              m_currentDevice->unlisten();
              closed = true;
              bool eofSent;
              noInterrupts();
              eofSent = transmitN0SD0SByte(0x01, true);
              interrupts();
              if( eofSent )
                {
                  writePinCLK(HIGH);
                  writePinDATA(HIGH);
                }
              done = true;
            }
        }

      // close the file -- N0SD0S sends no CLOSE of its own
      if( !closed )
        {
          m_currentDevice->listen(0xE0);
          m_currentDevice->unlisten();
        }

      if( !isATNIdleFiltered() ) break;
    }

leave:
  writePinCLK(HIGH);
  writePinDATA(HIGH);
  setATNInterruptEnabled(atnInterruptWasEnabled);

  if( !readPinATN() ) atnRequest();

  return true;
}

#endif
