// -----------------------------------------------------------------------------
// Copyright (C) 2024 David Hansel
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

#include "IECFileDevice.h"
#include "IECBusHandler.h"
#include "iec_protocol_files.h"

#if defined(ARDUINO)
#include <Arduino.h>
#elif defined(ESP_PLATFORM)
#include "../../../include/esp-idf-arduino.h"
#endif

// DEBUG==0 => debug data logging disabled
// DEBUG==1 => debug data logging enabled, default on, can be disabled by calling IECFileDevice::setLogging()
// DEBUG==2 => debug data logging enabled, default off, can be enabled by calling IECFileDevice::setLogging()
// DEBUG >2 => additional debug logging that may break some timing (be careful!), default on
#define DEBUG 0

#if DEBUG>0

static void print_hex(uint8_t data)
{
  static const PROGMEM char hex[16] = {'0', '1', '2', '3', '4', '5', '6', '7', '8', '9', 'A', 'B', 'C', 'D', 'E', 'F'};
  Serial.write(pgm_read_byte_near(hex+(data/16)));
  Serial.write(pgm_read_byte_near(hex+(data&15)));
}


static uint8_t dbgbuf[16], dbgnum = 0;
bool dbglogdata = (DEBUG==1) || (DEBUG>2);

static void dbg_print_data()
{
  if( dbgnum>0 )
    {
      for(uint8_t i=0; i<dbgnum; i++)
        {
          if( i==8 ) Serial.write(' ');
          print_hex(dbgbuf[i]);
          Serial.write(' ');
        }

      for(int i=0; i<(16-dbgnum)*3; i++) Serial.write(' ');
      if( dbgnum<8 ) Serial.write(' ');
      for(int i=0; i<dbgnum; i++)
        {
          if( (i&7)==0 ) Serial.write(' ');
          Serial.write(isprint(dbgbuf[i]) ? dbgbuf[i] : '.');
        }
      Serial.write('\r'); Serial.write('\n');
      dbgnum = 0;
    }
}

static void dbg_data(uint8_t data)
{
  if( dbglogdata )
    {
      dbgbuf[dbgnum++] = data;
      if( dbgnum==16 ) dbg_print_data();
    }
}

static void logStatus(uint8_t devnr, const char *data, uint8_t dataLen)
{
  dbg_print_data();
  Serial.print((dataLen==0) ? F("CLEARSTATUS ") : F("SETSTATUS "));
#if IEC_MAX_DEVICES>1
  Serial.write('#'); Serial.print(devnr); Serial.write(' ');
#endif
  if( dataLen>0 )
    {
      Serial.write(':'); Serial.write(' ');
      for(uint8_t i=0; i<dataLen; i++)
        {
          if( isprint(data[i]) )
            Serial.print(data[i]);
          else
            { Serial.print("["); print_hex(data[i]); Serial.print("]"); }
        }
    }
  Serial.println();
}

#endif


#define IFD_NONE  0
#define IFD_OPEN  1
#define IFD_CLOSE 2
#define IFD_EXEC  3
#define IFD_WRITE 4


struct MWSignature { uint16_t address; uint8_t len; uint8_t checksum; };

IECFileDevice::IECFileDevice(uint8_t devnr) : 
  IECDevice(devnr)
{
  m_cmd = IFD_NONE;
  m_opening = false;
}


void IECFileDevice::setLogging(bool enable)
{
#if DEBUG>0
  dbglogdata = enable;
#endif
}


void IECFileDevice::begin()
{
#if DEBUG>0
  /*if( !Serial )*/ Serial.begin(115200);
  for(int i=0; !Serial && i<5; i++) delay(1000);
  Serial.print(F("START:IECFileDevice, devnr=")); Serial.println(m_devnr); Serial.flush();
#endif
  
  bool ok;
#ifdef IEC_FP_JIFFY
  ok = IECDevice::enableFastLoader(IEC_FP_JIFFY, true);
#if DEBUG>0
  Serial.print(F("JiffyDos support ")); Serial.println(ok ? F("enabled") : F("disabled"));
#endif
#endif
#ifdef IEC_FP_DOLPHIN
  ok = IECDevice::enableFastLoader(IEC_FP_DOLPHIN, true);
#if DEBUG>0
  Serial.print(F("DolphinDos support ")); Serial.println(ok ? F("enabled") : F("disabled"));
#endif
#endif
#ifdef IEC_FP_SPEEDDOS
  ok = IECDevice::enableFastLoader(IEC_FP_SPEEDDOS, true);
#if DEBUG>0
  Serial.print(F("SpeedDos support ")); Serial.println(ok ? F("enabled") : F("disabled"));
#endif
#endif
#ifdef IEC_FP_EPYX
  ok = IECDevice::enableFastLoader(IEC_FP_EPYX, true);
#if DEBUG>0
  Serial.print(F("Epyx FastLoad support ")); Serial.println(ok ? F("enabled") : F("disabled"));
#endif
#endif
#ifdef IEC_FP_HYPRALOAD
  ok = IECDevice::enableFastLoader(IEC_FP_HYPRALOAD, true);
#if DEBUG>0
  Serial.print(F("Hypra-Load support ")); Serial.println(ok ? F("enabled") : F("disabled"));
#endif
#endif
#ifdef IEC_FP_FC3
  ok = IECDevice::enableFastLoader(IEC_FP_FC3, true);
#if DEBUG>0
  Serial.print(F("Final Cartridge 3 support ")); Serial.println(ok ? F("enabled") : F("disabled"));
#endif
#endif
#ifdef IEC_FP_AR6
  ok = IECDevice::enableFastLoader(IEC_FP_AR6, true);
#if DEBUG>0
  Serial.print(F("Action Replay 6 support ")); Serial.println(ok ? F("enabled") : F("disabled"));
  m_ar6detect = 0;
#endif
#endif

  // Software fast loaders. These are detected from the code the host uploads
  // (see fastload.h) rather than from a wiring signature, so there is nothing
  // to check for -- enabling them only decides whether a detected loader is
  // allowed to run.
#ifdef IEC_FP_TURBODISK
  IECDevice::enableFastLoader(IEC_FP_TURBODISK, true);
#endif
#ifdef IEC_FP_DREAMLOAD
  IECDevice::enableFastLoader(IEC_FP_DREAMLOAD, true);
#endif
#ifdef IEC_FP_ULOAD3
  IECDevice::enableFastLoader(IEC_FP_ULOAD3, true);
#endif
#ifdef IEC_FP_GIJOE
  IECDevice::enableFastLoader(IEC_FP_GIJOE, true);
#endif
#ifdef IEC_FP_GEOS
  IECDevice::enableFastLoader(IEC_FP_GEOS, true);
#endif
#ifdef IEC_FP_WHEELS
  IECDevice::enableFastLoader(IEC_FP_WHEELS, true);
#endif
#ifdef IEC_FP_NIPPON
  IECDevice::enableFastLoader(IEC_FP_NIPPON, true);
#endif
#ifdef IEC_FP_ELOAD1
  IECDevice::enableFastLoader(IEC_FP_ELOAD1, true);
#endif
#ifdef IEC_FP_MMZAK
  IECDevice::enableFastLoader(IEC_FP_MMZAK, true);
#endif
#ifdef IEC_FP_N0SD0S
  IECDevice::enableFastLoader(IEC_FP_N0SD0S, true);
#endif
#ifdef IEC_FP_SAMSJOURNEY
  IECDevice::enableFastLoader(IEC_FP_SAMSJOURNEY, true);
#endif
#ifdef IEC_FP_ULTRABOOT
  IECDevice::enableFastLoader(IEC_FP_ULTRABOOT, true);
#endif
#ifdef IEC_FP_KRILL
  IECDevice::enableFastLoader(IEC_FP_KRILL, true);
#endif
#ifdef IEC_FP_BOOZE
  IECDevice::enableFastLoader(IEC_FP_BOOZE, true);
#endif
#ifdef IEC_FP_SPINDLE
  IECDevice::enableFastLoader(IEC_FP_SPINDLE, true);
#endif
#ifdef IEC_FP_BITFIRE
  IECDevice::enableFastLoader(IEC_FP_BITFIRE, true);
#endif
#ifdef IEC_FP_SPARKLE
  IECDevice::enableFastLoader(IEC_FP_SPARKLE, true);
#endif
#ifdef IEC_FP_TRANSWARP
  IECDevice::enableFastLoader(IEC_FP_TRANSWARP, true);
#endif
#ifdef IEC_FP_BKSLOAD
  IECDevice::enableFastLoader(IEC_FP_BKSLOAD, true);
#endif
#ifdef IEC_FP_NECIFFL
  IECDevice::enableFastLoader(IEC_FP_NECIFFL, true);
#endif

  m_statusBufferPtr = 0;
  m_statusBufferLen = 0;
  m_writeBufferLen = 0;
  memset(m_readBufferLen, 0, 15);
  m_cmd = IFD_NONE;
  m_channel = 0xFF;
  m_opening = false;
  m_eoi = true;
  m_statusEoi = true;
  m_uploadCtr = 0;
#ifdef IEC_SUPPORT_SOFTLOAD
  m_fastload.reset();
#endif

  // calling fileTask() may result in significant time spent accessing the
  // disk during which we can not respond to ATN requests within the required
  // 1000us (interrupts are disabled during disk access). We have two options:
  // 1) call fileTask() from within the canWrite() and canRead() functions
  //    which are allowed to block indefinitely. Doing so has two downsides:
  //    - receiving a disk command via OPEN 1,x,15,"CMD" will NOT execute
  //      it right away because there is no call to canRead/canWrite after
  //      the "unlisten" call that finishes the transmission. The command will
  //      execute once the next operation (even just a status query) starts.
  //    - if the bus master pulls ATN low in the middle of a transmission
  //      (does not usually happen) we may not respond fast enough which may
  //      result in a "Device not present" error.
  // 2) add some minimal hardware that immediately pulls DATA low when ATN
  //    goes low (this is what the C1541 disk drive does). This will make
  //    the bus master wait until we release DATA when we are actually ready
  //    to communicate. In that case we can process fileTask() here which
  //    mitigates both issues with the first approach. The hardware needs
  //    one additional output pin (pinCTRL) used to enable/disable the
  //    override of the DATA line.
  //
  // if we have the extra hardware then m_pinCTRL!=0xFF 
  m_canServeATN = m_handler->canServeATN();

  IECDevice::begin();
}


uint8_t IECFileDevice::getStatusData(char *buffer, uint8_t bufferSize, bool *m_eoi)
{ 
  // call the getStatus() function that returns a null-terminated string
  // the string will be capped at IECFILEDEVICE_STATUS_BUFFER_SIZE characters
  m_statusBuffer[0] = 0;
  getStatus(m_statusBuffer, bufferSize);
  m_statusBuffer[bufferSize-1] = 0;
  if( m_eoi ) *m_eoi = true;
  return strlen(m_statusBuffer);
}


void IECFileDevice::executeData(const uint8_t *data, uint8_t len)
{
  if( data!=m_writeBuffer )
    {
      // in most cases executeData() will be called because it was not overloaded, so data==m_writeBuffer
      // but we have to account for the case where this could be called with some different data
      m_writeBufferLen = min(len, (uint8_t) (IECFILEDEVICE_WRITE_BUFFER_SIZE-1));
      memmove(m_writeBuffer, data, m_writeBufferLen);
    }

  while( m_writeBufferLen>0 && m_writeBuffer[m_writeBufferLen-1]==13 ) m_writeBufferLen--;
  m_writeBuffer[m_writeBufferLen]=0;
#if DEBUG>0
  Serial.print(F("EXECUTE: ")); Serial.println((const char *) m_writeBuffer);
#endif
  execute((const char *) m_writeBuffer);
}


int8_t IECFileDevice::canRead() 
{ 
#if DEBUG>3
  Serial.write('c');Serial.write('R');
#endif

  // see comment in IECFileDevice constructor
  if( !m_canServeATN )
    {
      // for IFD_OPEN, fileTask() resets the channel to 0xFF which is a problem when we call it from
      // here because we have already received the LISTEN after the UNLISTEN that
      // initiated the OPEN and so m_channel will not be set again => remember and restore it here
      if( m_cmd==IFD_OPEN )
        { uint8_t c = m_channel; fileTask(); m_channel = c; }
      else
        fileTask();
    }

  if( m_channel==15 )
    {
      if( m_statusBufferPtr==m_statusBufferLen )
        {
          // no more data in status buffer => get new data
          m_statusBufferLen = getStatusData(m_statusBuffer, IECFILEDEVICE_STATUS_BUFFER_SIZE, &m_statusEoi);
          m_statusBufferPtr = 0;
#if DEBUG>0
          logStatus(m_devnr, m_statusBuffer, m_statusBufferLen);
#endif
        }
      else if( (m_statusBufferPtr+1)==m_statusBufferLen && !m_statusEoi )
        {
          // only one byte left and previous call to getStatusData did NOT set EOI
          // => get the next chunk of data
          m_statusBuffer[0] = m_statusBuffer[m_statusBufferPtr];
          m_statusBufferLen = getStatusData(m_statusBuffer+1, IECFILEDEVICE_STATUS_BUFFER_SIZE-1, &m_statusEoi) + 1;
          m_statusBufferPtr = 0;
#if DEBUG>0
          logStatus(m_devnr, m_statusBuffer+1, m_statusBufferLen-1);
#endif
        }
      
#if DEBUG>3
      print_hex(min(m_statusBufferLen-m_statusBufferPtr, 2));
#endif
      return min(m_statusBufferLen-m_statusBufferPtr, 2);
    }
  else if( m_channel > 15 || m_readBufferLen[m_channel]==-128 )
    {
      return 0; // invalid channel or OPEN failed for channel
    }
  else
    {
      // we have already signaled EOI => reset EOI flag so fillReadBuffer will
      // call read() again to see if there is more data
      if( m_eoi && m_readBufferLen[m_channel]==0 ) m_eoi = false;

      fillReadBuffer();
#if DEBUG>3
      print_hex(m_readBufferLen[m_channel]);
#endif
      return m_readBufferLen[m_channel];
    }
}


uint8_t IECFileDevice::peek() 
{
  uint8_t data = 0;

  if( m_channel==15 )
    data = m_statusBuffer[m_statusBufferPtr];
  else if( m_channel < 15 )
    data = m_readBuffer[m_channel][0];

#if DEBUG>2
  Serial.write('P'); print_hex(data);
#endif

  return data;
}


uint8_t IECFileDevice::read() 
{ 
  uint8_t data = 0;

  if( m_channel==15 )
    data = m_statusBuffer[m_statusBufferPtr++];
  else if( m_channel<15 )
    {
      data = m_readBuffer[m_channel][0];
      if( m_readBufferLen[m_channel]==2 )
        {
          m_readBuffer[m_channel][0] = m_readBuffer[m_channel][1];
          m_readBufferLen[m_channel] = 1;
        }
      else
        m_readBufferLen[m_channel] = 0;
    }

#if DEBUG>2
  Serial.write('R'); print_hex(data);
#endif

  return data;
}


uint8_t IECFileDevice::read(uint8_t *buffer, uint8_t bufferSize)
{
  processPending();

  // a failed open leaves the channel marked with -128; reading it would
  // only reach the drive's "unopened channel" path
  if( m_channel>=15 || m_readBufferLen[m_channel]==-128 )
    {
      m_eoi = true;
      return 0;
    }

  uint8_t res = 0;

  // get data from our own 2-byte buffer (if any)
  // properly deal with the case where bufferSize==1
  while( m_readBufferLen[m_channel]>0 && res<bufferSize )
    {
      buffer[res++] = m_readBuffer[m_channel][0];
      m_readBuffer[m_channel][0] = m_readBuffer[m_channel][1];
      m_readBufferLen[m_channel]--;
    }

  // get data from higher class
  while( res<bufferSize && !m_eoi )
    {
      uint8_t n = read(m_channel, buffer+res, bufferSize-res, &m_eoi);
      if( n==0 ) m_eoi = true;
#if DEBUG>0
      for(uint8_t i=0; i<n; i++) dbg_data(buffer[res+i]);
#endif
      res += n;
    }

  return res;
}


int8_t IECFileDevice::canWrite() 
{
#if DEBUG>3
  Serial.write('c');Serial.write('W');
#endif

  // see comment in IECFileDevice constructor
  processPending();

  if( m_channel == 15 || m_opening )
    {
      return 1; // command channel or opening file
    }
  else if( m_channel > 15 || m_readBufferLen[m_channel]==-128 )
    {
      return 0; // invalid channel or OPEN failed
    }
  else
    {
      // if write buffer is full then send it on now
      if( m_writeBufferLen==IECFILEDEVICE_WRITE_BUFFER_SIZE-1 )
        emptyWriteBuffer();
      
      return (m_writeBufferLen<IECFILEDEVICE_WRITE_BUFFER_SIZE-1) ? 1 : 0;
    }
}


void IECFileDevice::write(uint8_t data, bool eoi) 
{
  // this function must return withitn 1 millisecond
  // => do not add Serial.print or function call that may take longer!
  // (at 115200 baud we can send 10 characters in less than 1 ms)

  m_eoi |= eoi;
  if( m_writeBufferLen<IECFILEDEVICE_WRITE_BUFFER_SIZE-1 )
    m_writeBuffer[m_writeBufferLen++] = data;
 
#if DEBUG>2
  Serial.write('W'); print_hex(data);
#endif
}


uint8_t IECFileDevice::write(uint8_t *buffer, uint8_t bufferSize, bool eoi)
{
  if( m_channel < 15 )
    {
      // first pass on data that has been buffered (if any), if that is not
      // possible then return indicating that nothing of the new data has been sent
      emptyWriteBuffer();
      if( m_writeBufferLen>0 ) return 0;

      // now pass on new data
      m_eoi |= eoi;
      uint8_t nn = write(m_channel, buffer, bufferSize, m_eoi);
#if DEBUG>0
      for(uint8_t i=0; i<nn; i++) dbg_data(buffer[i]);
#endif
      return nn;
    }
  else
    return 0;
}


void IECFileDevice::talk(uint8_t secondary)   
{
#if DEBUG>2
  Serial.write('T'); print_hex(secondary);
#endif

  m_channel = secondary & 0x0F;
  m_eoi = false;

  // Final Cartridge 3 sends TALK->CLOSE->UNLISTEN when
  // interrupting a DOS"$" command
  if( m_channel!=15 && (secondary & 0xF0) == 0xE0 )
    m_cmd = IFD_CLOSE;
}


void IECFileDevice::untalk() 
{
#if DEBUG>2
  Serial.write('t');
#endif

  // no current channel
  m_channel = 0xFF; 
}


void IECFileDevice::listen(uint8_t secondary) 
{
#if DEBUG>2
  Serial.write('L'); print_hex(secondary);
#endif
  m_channel = secondary & 0x0F;
  m_eoi = false;

  if( m_channel==15 )
    m_writeBufferLen = 0;
  else if( (secondary & 0xF0) == 0xF0 )
    {
      m_opening = true;
      m_writeBufferLen = 0;
    }
  else if( (secondary & 0xF0) == 0xE0 )
    {
      m_cmd = IFD_CLOSE;
    }
}


void IECFileDevice::unlisten() 
{
#if DEBUG>2
  Serial.write('l'); Serial.write('0'+m_channel);
#endif

  if( m_channel==15 )
    {
      if( m_writeBufferLen>0 ) m_cmd = IFD_EXEC;
      m_channel = 0xFF;
    }
  else if( m_opening )
    {
      m_opening = false;
      m_writeBuffer[m_writeBufferLen] = 0;
      m_cmd = IFD_OPEN;
      // m_channel gets set to 0xFF after IFD_OPEN is processed
    }
  else if( m_writeBufferLen>0 )
    {
      m_cmd = IFD_WRITE;
      // m_channel gets set to 0xFF after IFD_WRITE is processed
    }
}


#ifdef IEC_SUPPORT_SECTOROPS
bool IECFileDevice::epyxReadSector(uint8_t track, uint8_t sector, uint8_t *buffer)
{
#if DEBUG>0
  dbg_print_data();
  Serial.print("Read track "); Serial.print(track); Serial.print(" sector "); Serial.println(sector);
  for(int i=0; i<256; i++) dbg_data(buffer[i]);
  dbg_print_data();
  Serial.flush();
  return true;
#else
  return false;
#endif
}


bool IECFileDevice::epyxWriteSector(uint8_t track, uint8_t sector, uint8_t *buffer)
{
#if DEBUG>0
  dbg_print_data();
  Serial.print("Write track "); Serial.print(track); Serial.print(" sector "); Serial.println(sector); Serial.flush();
  for(int i=0; i<256; i++) dbg_data(buffer[i]);
  dbg_print_data();
  return true;
#else
  return false;
#endif
}


#ifdef IEC_IMPL_SOFTLOAD
uint8_t IECFileDevice::sectorsPerTrack(uint8_t track)
{
  (void) track;
  return 0;
}


uint8_t IECFileDevice::imageType()
{
  return IEC_IMG_NONE;
}


uint32_t IECFileDevice::mediaGeneration()
{
  return 0;
}
#endif
#endif


void IECFileDevice::fillReadBuffer()
{
  while( m_readBufferLen[m_channel]<2 && !m_eoi )
    {
      uint8_t n = 2-m_readBufferLen[m_channel];
      n = read(m_channel, m_readBuffer[m_channel]+m_readBufferLen[m_channel], n, &m_eoi);
      if( n==0 ) m_eoi = true;
#if DEBUG==1
      for(uint8_t i=0; i<n; i++) dbg_data(m_readBuffer[m_channel][m_readBufferLen[m_channel]+i]);
#endif
      m_readBufferLen[m_channel] += n;
    }
}


void IECFileDevice::emptyWriteBuffer()
{
  if( m_writeBufferLen>0 )
    {
      uint8_t n = write(m_channel, m_writeBuffer, m_writeBufferLen, m_eoi);
#if DEBUG==1
      for(uint8_t i=0; i<n; i++) dbg_data(m_writeBuffer[i]);
#endif
      if( n<m_writeBufferLen ) 
        {
          memmove(m_writeBuffer, m_writeBuffer+n, m_writeBufferLen-n);
          m_writeBufferLen -= n;
        }
      else
        m_writeBufferLen = 0;
    }
}


void IECFileDevice::clearReadBuffer(uint8_t channel)
{
  if( channel<16 ) m_readBufferLen[channel] = 0;
}


// Run a command queued by listen()/unlisten() (OPEN, CLOSE, WRITE, EXEC).
//
// The bus loop normally runs fileTask() from task() and canWrite()/canRead().
// A session loader owns the bus and calls listen()/write()/unlisten()/talk()/
// read() directly, so the bus loop does not run while it works and a queued
// OPEN never reaches the drive: the following read then answers "attempt to
// read from unopened channel". Run the queued command here instead, keeping
// the channel the caller has selected because fileTask() clears m_channel.
void IECFileDevice::processPending()
{
  // IFD_EXEC is the command that started this session: the bus task is still
  // inside fileTask() for it, so running it again here would recurse.
  if( m_cmd==IFD_NONE || m_cmd==IFD_EXEC ) return;

  uint8_t c = m_channel;
  fileTask();
  m_channel = c;
}


void IECFileDevice::fileTask()
{
#ifdef IEC_FP_AR6
  if( m_cmd!=IFD_NONE )
    {
      // Unfortunately when writing a file, Action Replay 6 sends two extra bytes (0x00 and 0x01)
      // via the regular protocol BEFORE switching to the fast-save protocol. At that point we
      // don't know whether this will become an actual AR6 fast-save operation. 
      // But we can't wait whether maybe the actual fast-save sequence (M-W,M-E) will arrive later
      // because doing so could mess with regular "save" operations.
      // So we assume this is an AR6 fast-save if we detect the following sequence:
      // - memory read at 0xFFFE (we answer with "3" - identifying as 1581 drive)
      // - open file with channel number>0 (i.e. not loading)
      // - send exactly 0x00 and 0x01 in one LISTEN/UNLISTEN transaction as the first data for the file.
      // If this sequence is detected, we discard those extra bytes.
      if( m_ar6detect==0 && m_cmd==IFD_EXEC && strncmp_P((const char *) m_writeBuffer, PSTR("M-R\xfe\xff\x01"), 6)==0 )
        m_ar6detect = 1;
      else if( m_ar6detect==1 && m_cmd==IFD_OPEN && m_channel>0 )
        m_ar6detect = 2;
      else if( m_ar6detect==2 && m_cmd==IFD_WRITE && m_writeBufferLen==2 && m_writeBuffer[0]==0 && m_writeBuffer[1]==1 )
        {
          m_writeBufferLen = 0;
          m_cmd = IFD_NONE;
          m_ar6detect = 0;
        }
      else if( m_ar6detect!=0 )
        m_ar6detect = 0;
    }
#endif

  switch( m_cmd )
    {
    case IFD_OPEN:
      {
#if DEBUG>0
        for(uint8_t i=0; i<m_writeBufferLen; i++) dbg_data(m_writeBuffer[i]);
        dbg_print_data();
        Serial.print(F("OPEN #")); 
#if IEC_MAX_DEVICES>1
        Serial.print(m_devnr); Serial.write('#');
#endif
        Serial.print(m_channel); Serial.print(F(": ")); Serial.println((const char *) m_writeBuffer);
#endif
        bool ok = open(m_channel, (const char *) m_writeBuffer, m_writeBufferLen);
        m_rawFilenameOpen = false;
        m_readBufferLen[m_channel] = ok ? 0 : -128;
        m_writeBufferLen = 0;
        m_channel = 0xFF; 
        break;
      }
      
    case IFD_CLOSE: 
      {
#if DEBUG>0
        dbg_print_data();
        Serial.print(F("CLOSE #")); 
#if IEC_MAX_DEVICES>1
        Serial.print(m_devnr); Serial.write('#');
#endif
        Serial.println(m_channel);
#endif
        // note: any data that cannot be sent on at this point is lost!
        emptyWriteBuffer();
        m_writeBufferLen = 0;

        close(m_channel); 
        m_readBufferLen[m_channel] = 0;
        m_channel = 0xFF;
        break;
      }
      
    case IFD_WRITE:
      {
        // note: any data that cannot be sent on at this point is lost!
        emptyWriteBuffer();
        m_writeBufferLen = 0;
        m_channel = 0xFF;
        break;
      }

    case IFD_EXEC:  
      {
        const char *cmd = (const char *) m_writeBuffer;

#if DEBUG>0
#ifdef IEC_FP_DOLPHIN
        // Printing debug output here may delay our response to DolphinDos
        // 'XQ' and 'XZ' commands (burst mode request) too long and cause
        // the C64 to time out, causing the transmission to hang
        if( cmd[0]!='X' || (cmd[1]!='Q' && cmd[1]!='Z') )
#endif
          {
            for(uint8_t i=0; i<m_writeBufferLen; i++) dbg_data(m_writeBuffer[i]);
            dbg_print_data();
            Serial.print(F("EXECUTE: "));
            for(uint8_t i=0; i<m_writeBufferLen; i++) { print_hex(m_writeBuffer[i]); Serial.print(' '); }
            Serial.println();
          }
#endif

        // first check whether this command is part of a supported fast loader request,
        // if NOT then let the execute() function handle it
        if( !isFastLoaderRequest(cmd) )
          executeData(m_writeBuffer, m_writeBufferLen);

        m_writeBufferLen = 0;
        break;
      }
    }

  m_cmd = IFD_NONE;
}



bool IECFileDevice::isFastLoaderRequest(const char *cmd)
{
#ifdef IEC_FP_HYPRALOAD
  uint8_t hypraRxtx = IEC_FLRX_NONE;
#endif
#ifdef IEC_SUPPORT_SOFTLOAD
  // ------------------- software fast loader detection --------------------
  //
  // Both halves run BEFORE the signature matchers below get a chance to
  // consume the command. For M-W that is so a loader they do not know still
  // accumulates a usable CRC; for M-E it is so the detector's state is rolled
  // even when a matcher claims the command -- otherwise the CRC of a loader
  // they handled keeps accumulating into the next one's upload.
  //
  // The signature matchers stay in charge of the loaders they already
  // recognise: they are hardware-proven, and they also set up m_channel and
  // m_eoi, which detection alone does not.
  bool     flIsExec  = false;
  bool     flMatched = false;
  uint8_t  flVariant = IEC_FLV_NONE;
  uint8_t  flParam   = 0;
  uint8_t  flRxtx    = IEC_FLRX_NONE;
  uint16_t flAddress = 0;
  uint16_t flCrc     = 0;
  uint8_t  flDisabled = IEC_FLV_NONE;
#ifdef IEC_PROTOCOL_FILES
  int      fileRow = -1;
#endif

  if( m_writeBufferLen>=6 && strncmp_P(cmd, PSTR("M-W"), 3)==0 )
    {
      uint8_t len = m_writeBuffer[5];
      if( len > m_writeBufferLen-6 ) len = m_writeBufferLen-6;
      m_fastload.memWrite(m_writeBuffer[3] | (m_writeBuffer[4]<<8), m_writeBuffer+6, len);
    }
  else
    {
      // M-E and U3..U8/UC..UH both run the handler lookup at an address. The
      // CRC is read before memExec() rolls the state -- an exec that resolves
      // to no loader is the interesting case for adding a new one, and its
      // CRC is the only evidence of which loader it was.
      auto runLoaderAt = [&](uint16_t address, bool catchAll)
      {
        flIsExec  = true;
        flAddress = address;
        flCrc     = m_fastload.crc();
        flRxtx    = m_fastload.rxtx();
        flVariant = m_fastload.memExec(address, &flParam, &flMatched, catchAll);
#if defined(IEC_FP_HYPRALOAD)
        if( flVariant==IEC_FLV_HYPRALOAD ) hypraRxtx = flRxtx;
#endif

#if defined(IEC_FP_NECIFFL) && defined(IEC_SUPPORT_SECTOROPS)
        // NEC IFFL uploads nothing, so there is no CRC to know it by: its first
        // stage is in the BAM, which "I" has just put at $0700, and the BAM
        // carries its name. The byte after the address is the file number.
        if( flVariant==IEC_FLV_NONE && !flMatched && flAddress==0x07C0 )
          {
            uint8_t bam[256];
            if( epyxReadSector(18, 0, bam) && memcmp(bam+0xF0, "NEC IFFL V1.1", 13)==0 )
              {
                flVariant = IEC_FLV_NEC_IFFL;
                flParam   = m_writeBufferLen>5 ? m_writeBuffer[5] : 0;
                flMatched = true;
              }
          }
#endif

        // a loader the user has turned off is reported but not started
        if( flVariant!=IEC_FLV_NONE && !isFastLoaderEnabled(iecFastLoadFamily(flVariant)) )
          { flDisabled = flVariant; flVariant = IEC_FLV_NONE; flMatched = false; }

#ifdef IEC_PROTOCOL_FILES
        // A protocol file comes before the loader in the firmware. As below, the
        // computer may look at the lines at once. It has one line held already
        // when the file turns out to be missing or changed.
        fileRow = m_handler!=NULL && flDisabled==IEC_FLV_NONE ? m_fastload.fileRow(address) : -1;
        const IECProtocolFiles::Entry *file = fileRow>=0 ? IECProtocolFiles::entryOfRow(fileRow) : NULL;
        if( file ) m_handler->holdLines(file->header.hold);
#endif

#if defined(IEC_FP_N0SD0S) && defined(IEC_IMPL_SOFTLOAD)
        // its computer is about to look at DATA: before anything else, even the
        // log, say that the drive is busy
        if( flVariant==IEC_FLV_NOSTALGIA && m_handler!=NULL ) m_handler->holdDATA();
#endif
      };

      if( m_writeBufferLen>=5 && strncmp_P(cmd, PSTR("M-E"), 3)==0 )
        runLoaderAt(m_writeBuffer[3] | (m_writeBuffer[4]<<8), true);
      else
        {
          uint16_t uaddr = iecFastLoadUserAddress(m_writeBuffer, m_writeBufferLen);
          // U3..U8 / UC..UH jump to $0500+3*n in drive RAM (Maniac Mansion
          // starts its loader with U3). Only a loader this upload identified
          // can match; the $0500 catch-all rows must not claim the jump.
          if( uaddr!=0 ) runLoaderAt(uaddr, false);
        }
    }

#ifdef IEC_PROTOCOL_FILES
  if( fileRow>=0 && runProtocolFile(fileRow, flVariant==IEC_FLV_NOSTALGIA) )
    { m_uploadCtr = 0; return true; }
#endif
#endif

  // --------------------------- EPYX FastLoad ----------------------------

#ifdef IEC_FP_EPYX
  static const struct MWSignature epyxV1sig[2] PROGMEM =
    { {0x0180, 0x20, 0x2E}, {0x01A0, 0x20, 0xA5} };
  static const struct MWSignature epyxV2V3sig[3] PROGMEM =
    { {0x0180, 0x19, 0x53}, {0x0199, 0x19, 0xA6}, {0x01B2, 0x19, 0x8F} };

  if( !isFastLoaderEnabled(IEC_FP_EPYX) )
    { /* Epyx FastLoad is disabled */ }
  else if( checkMWcmds(epyxV1sig, 2, 10) || checkMWcmds(epyxV2V3sig, 3, 20) )
    return true;
  else if( m_uploadCtr==12 && strncmp_P(cmd, PSTR("M-E\xa2\x01"), 5)==0 )
    m_uploadCtr = 99;
  else if( m_uploadCtr==23 && strncmp_P(cmd, PSTR("M-E\xa9\x01"), 5)==0 )
    m_uploadCtr = 99;

  if( m_uploadCtr==99 )
    {
#if DEBUG>0
      Serial.println(F("EPYX FASTLOAD DETECTED"));
#endif
      fastLoadRequest(IEC_FP_EPYX, IEC_FL_PROT_HEADER);
      m_uploadCtr = 0;
      return true;
    }
#endif

  // --------------------------- Action Replay 6 ----------------------------

#ifdef IEC_FP_AR6
  static const struct MWSignature ar6LoadSig[9] PROGMEM =
    { {0x500,0x23,0x8c}, {0x523,0x23,0xa8}, {0x546,0x23,0x93}, {0x569,0x23,0x0f},
      {0x58c,0x23,0xea}, {0x5af,0x23,0x94}, {0x5d2,0x23,0x6a}, {0x5f5,0x23,0xb2},
      {0x618,0x23,0xbc} };

  static const struct MWSignature ar6SaveSig[12] PROGMEM =
    { {0x59b,0x23,0xe3}, {0x5be,0x23,0x35}, {0x5e1,0x23,0x3c}, {0x604,0x23,0x2c},
      {0x627,0x23,0xe0}, {0x64a,0x23,0x0e}, {0x66d,0x23,0xd7}, {0x690,0x23,0x03},
      {0x6b3,0x23,0xb8}, {0x6d6,0x23,0xad}, {0x6f9,0x23,0x38}, {0x71c,0x23,0x8c} };

  static const struct MWSignature ar3ImageLoaderSig[6] PROGMEM =
    { {0x500,0x20,0xf1}, {0x520,0x20,0x32}, {0x540,0x20,0x7a}, {0x560,0x20,0x99},
      {0x580,0x20,0xcd}, {0x5a0,0x20,0x9b} };

  // Action Replay 6 reads $FFFE to determine drive type. We return 3 which identifies
  // us as a 1581 drive. The 1581 fastloader is very much more suited for our needs.
  // The 1541 fastloader transfers the whole directory track (18) to the C64 and then
  // the C64 finds the file to load, i.e. it never actually transmits the name of the
  // file to load to the drive, which obviously can't work for us here.
  if( !isFastLoaderEnabled(IEC_FP_AR6) )
    { /* Action Replay 6 is disabled */ }
  else if( strncmp_P(cmd, PSTR("M-R\xfe\xff\x01"), 6)==0 )
    {
      // returning 0x03 when reading $FFFE identifies this as a 1581 drive
      char data = 0x03;
      setStatus(&data, 1);
      return true;
    }
  else if( checkMWcmds(ar6LoadSig, 9, 180) )
    return true;
  else if( checkMWcmds(ar6SaveSig, 12, 190) )
    return true;
  else if( m_uploadCtr==189 && strncmp_P(cmd, PSTR("M-E\x00\x05"), 5)==0 )
    {
#if DEBUG>0
      Serial.println(F("ACTION REPLAY 6 FASTLOAD DETECTED"));
#endif
      return claimFastLoader(IEC_FP_AR6, IEC_FL_PROT_LOAD, 0);
    }
  else if( m_uploadCtr==202 && strncmp_P(cmd, PSTR("M-E\xf4\x05"), 5)==0 )
    {
#if DEBUG>0
      Serial.println(F("ACTION REPLAY 6 FASTSAVE DETECTED"));
#endif
      return claimFastLoader(IEC_FP_AR6, IEC_FL_PROT_SAVE, 1);
    }
  else if( checkMWcmds(ar3ImageLoaderSig, 6, 210) )
    return true;
  else if( m_uploadCtr==216 && strncmp_P(cmd, PSTR("M-W\xc0\x05\x20"), 6)==0 )
    { m_uploadCtr++; return true; } // data is random after 16th byte
  else if( m_uploadCtr==217 && strncmp_P(cmd, PSTR("M-W\xe0\x05\x20"), 6)==0 )
    { m_uploadCtr++; return true; } // data is random
  else if( m_uploadCtr==218 && strncmp_P(cmd, PSTR("M-E\x00\x05"), 5)==0 )
    {
#if DEBUG>0
      Serial.println(F("ACTION REPLAY 3 IMAGE LOADER DETECTED"));
#endif
      return claimFastLoader(IEC_FP_AR6, IEC_FL_PROT_LOADIMG, 0);
    }
#endif

  // --------------------------- Final Cartridge 3 ----------------------------

#ifdef IEC_FP_FC3
  static const struct MWSignature fc3LoadSig[16] PROGMEM =
    { {0x400,0x20,0xb0}, {0x420,0x20,0x6a}, {0x440,0x20,0x51}, {0x460,0x20,0x0a},
      {0x480,0x20,0x61}, {0x4a0,0x20,0x9b}, {0x4c0,0x20,0x18}, {0x4e0,0x20,0x0b},
      {0x500,0x20,0xb7}, {0x520,0x20,0xb7}, {0x540,0x20,0xf7}, {0x560,0x20,0x8f},
      {0x580,0x20,0x6b}, {0x5a0,0x20,0x5d}, {0x5c0,0x20,0x7b}, {0x5e0,0x20,0x52} };

  static const struct MWSignature fc3LoadImageSig[16] PROGMEM =
    { {0x400,0x20,0x23}, {0x420,0x20,0xfc}, {0x440,0x20,0x25}, {0x460,0x20,0xcd},
      {0x480,0x20,0x4d}, {0x4a0,0x20,0xc2}, {0x4c0,0x20,0x9e}, {0x4e0,0x20,0x5a},
      {0x500,0x20,0xc9}, {0x520,0x20,0xb2}, {0x540,0x20,0x5c}, {0x560,0x20,0x8a},
      {0x580,0x20,0xc5}, {0x5a0,0x20,0x02}, {0x5c0,0x20,0xae}, {0x5e0,0x20,0x2d} };

  static const struct MWSignature fc3SaveSig[16] PROGMEM =
    { {0x500,0x20,0x16}, {0x520,0x20,0x7e}, {0x540,0x20,0xe1}, {0x560,0x20,0xd8},
      {0x580,0x20,0xf2}, {0x5a0,0x20,0xe2}, {0x5c0,0x20,0xa3}, {0x5e0,0x20,0x2e},
      {0x600,0x20,0x27}, {0x620,0x20,0x09}, {0x640,0x20,0xfc}, {0x660,0x20,0x8e},
      {0x680,0x20,0xaf}, {0x6a0,0x20,0xe0}, {0x6c0,0x20,0xc9}, {0x6e0,0x20,0xa4} };

  if( !isFastLoaderEnabled(IEC_FP_FC3) )
    { /* Final Cartridge 3 is disabled */ }
  else if( checkMWcmds(fc3LoadSig, 16, 120) )
    return true;
  else if( checkMWcmds(fc3LoadImageSig, 16, 140) )
    return true;
  else if( checkMWcmds(fc3SaveSig, 16, 160) )
    return true;
  else if( m_uploadCtr==136 && strncmp_P(cmd, PSTR("M-E\x9a\x05"), 5)==0 )
    {
#if DEBUG>0
      Serial.println(F("FINAL CARTRIDGE 3 FASTLOAD DETECTED"));
#endif
      return claimFastLoader(IEC_FP_FC3, IEC_FL_PROT_LOAD, 0);
    }
  else if( m_uploadCtr==156 && strncmp_P(cmd, PSTR("M-E\x03\x04"), 5)==0 )
    {
#if DEBUG>0
      Serial.println(F("FINAL CARTRIDGE 3 SNAPSHOT FASTLOAD DETECTED"));
#endif
      return claimFastLoader(IEC_FP_FC3, IEC_FL_PROT_LOADIMG, 0);
    }
  else if( m_uploadCtr==176 && (strncmp_P(cmd, PSTR("M-E\x9c\x05"), 5)==0 || strncmp_P(cmd, PSTR("M-E\xaf\x05"), 5)==0) )
    {
      // 059c entry address for PAL, 05af for NTSC (slightly different timing)
#if DEBUG>0
      Serial.println(F("FINAL CARTRIDGE 3 FASTSAVE DETECTED"));
#endif
      return claimFastLoader(IEC_FP_FC3, IEC_FL_PROT_SAVE, 1);
    }
#endif

  // --------------------------- Hypra-Load ----------------------------

#ifdef IEC_FP_HYPRALOAD
  static const struct MWSignature hypraLoadSig[19] PROGMEM =
    { {0x300,0x1e,0x6d}, {0x31e,0x1e,0xbc}, {0x33c,0x1e,0x4a}, {0x35a,0x1e,0xbf},
      {0x378,0x1e,0xe3}, {0x396,0x1e,0x4c}, {0x3b4,0x1e,0x38}, {0x3d2,0x1e,0x82},
      {0x3f0,0x1e,0x43}, {0x40e,0x1e,0x31}, {0x42c,0x1e,0x34}, {0x44a,0x1e,0xc1},
      {0x468,0x1e,0x46}, {0x486,0x1e,0x5b}, {0x4a4,0x1e,0x78}, {0x4c2,0x1e,0xa4},
      {0x4e0,0x1e,0xb4}, {0x4fe,0x1e,0x68}, {0x51c,0x1e,0x7f} };

  if( !isFastLoaderEnabled(IEC_FP_HYPRALOAD) )
    { /* Hypra-Load is disabled */ }
  else if( checkMWcmds(hypraLoadSig, 19, 220) )
    return true;
  else if( (m_uploadCtr==237 || m_uploadCtr==238) && strncmp_P(cmd, PSTR("M-W"), 3)==0 )
    {
      // variations of HypraLoad uploads differ in final two segments
      m_uploadCtr++;
      return true;
    }
  else if( m_uploadCtr==239 && strncmp_P(cmd, PSTR("M-E\x8b\x04"), 5)==0 )
    {
      if( m_handler!=NULL )
        m_handler->claimBusExclusive(this, IEC_FLV_HYPRALOAD, hypraRxtx);
#if DEBUG>0
      Serial.println(F("HYPRALOAD FASTLOAD DETECTED"));
#endif
      return claimFastLoader(IEC_FP_HYPRALOAD, IEC_FL_PROT_LOAD, 0);
    }
#endif

  // --------------------------- Speed DOS ----------------------------

#ifdef IEC_FP_SPEEDDOS
  static const struct MWSignature speedDosLoadSig[18] PROGMEM =
    { {0x300,0x1e,0xc9}, {0x31e,0x1e,0xe9}, {0x33c,0x1e,0xb9}, {0x35a,0x1e,0x4d},
      {0x378,0x1e,0x5c}, {0x396,0x1e,0x96}, {0x3b4,0x1e,0x39}, {0x3d2,0x1e,0xde},
      {0x3f0,0x1e,0x0d}, {0x40e,0x1e,0xaf}, {0x42c,0x1e,0x1e}, {0x44a,0x1e,0xf6},
      {0x468,0x1e,0xd2}, {0x486,0x1e,0x1b}, {0x4a4,0x1e,0x5f}, {0x4c2,0x1e,0x96},
      {0x4e0,0x1e,0x53}, {0x4fe,0x1e,0x16} };

  if( !isFastLoaderEnabled(IEC_FP_SPEEDDOS) )
    { /* SpeedDos is disabled */ }
  else if( checkMWcmds(speedDosLoadSig, 18, 100) )
    return true;
  else if( m_uploadCtr==118 && strncmp_P(cmd, PSTR("M-E\x03\x03"), 5)==0 )
    {
#if DEBUG>0
      Serial.println(F("SPEEDDOS FASTLOAD DETECTED"));
#endif
      return claimFastLoader(IEC_FP_SPEEDDOS, IEC_FL_PROT_LOAD, 0);
    }
#endif

  // --------------------------- Dolphin DOS ----------------------------

#ifdef IEC_FP_DOLPHIN
  if( !isFastLoaderEnabled(IEC_FP_DOLPHIN) )
    { /* DolphinDos is disabled */ }
  else if( m_writeBufferLen==2 && strncmp_P(cmd, PSTR("XQ"), 2)==0 )
    {
      fastLoadRequest(IEC_FP_DOLPHIN, IEC_FL_PROT_LOAD);
      m_channel = 0;
      m_eoi = false;
      return true;
    }
  else if( m_writeBufferLen==2 && strncmp_P(cmd, PSTR("XZ"), 2)==0 )
    {
      fastLoadRequest(IEC_FP_DOLPHIN, IEC_FL_PROT_SAVE);
      m_channel = 1;
      m_eoi = false;
      return true;
    }
  else if( m_writeBufferLen==3 && strncmp_P(cmd, PSTR("XF+"), 3)==0 )
    {
      enableDolphinBurstMode(true);
      setStatus(NULL, 0);
      return true;
    }
  else if( m_writeBufferLen==3 && strncmp_P(cmd, PSTR("XF-"), 3)==0 )
    {
      enableDolphinBurstMode(false);
      setStatus(NULL, 0);
      return true;
    }
#endif

#ifdef IEC_SUPPORT_SOFTLOAD
  // ------------------- software fast loader dispatch ---------------------
  //
  // Reached only when none of the signature matchers above claimed this
  // command, so an M-E here either belongs to a loader identified by CRC or
  // to no loader at all. Both are passed on -- see startFastLoader.
  if( flIsExec && (flMatched || flVariant!=IEC_FLV_NONE)
      && startFastLoader(flVariant, flParam, flRxtx, m_writeBuffer, m_writeBufferLen, flCrc) )
    {
      m_uploadCtr = 0;
      return true;
    }

  if( flIsExec && flDisabled!=IEC_FLV_NONE )
    fastLoaderDisabled(flDisabled, flAddress);
  else if( flIsExec && !flMatched && flVariant==IEC_FLV_NONE )
    fastLoaderNotMatched(flAddress, flCrc);
#endif

  m_uploadCtr = 0;
  return false;
}


#ifdef IEC_PROTOCOL_FILES
// False if the file cannot be used: the loader in the firmware is next, if there is
// one. "keepHeld": that one needs the lines held, too.
bool __attribute__((noinline)) IECFileDevice::runProtocolFile(int row, bool keepHeld)
{
  const IECProtocolFiles::Entry *file = IECProtocolFiles::entryOfRow(row);
  if( !file ) return false;

  const char *problem = m_handler->runProtocolFile(this, row, file->header.rows[row % IEC_PROTOCOL_ROWS].param,
                                                   m_writeBuffer, m_writeBufferLen);
  if( problem && !keepHeld ) m_handler->releaseLines();
  printf("IEC protocol file %s: %s\n", file->path, problem ? problem : "has run");
  return problem==NULL;
}
#endif


__attribute__((noinline)) bool IECFileDevice::claimFastLoader(uint8_t family, uint8_t protocol, uint8_t channel)
{
  fastLoadRequest(family, protocol);
  m_uploadCtr = 0;
  m_eoi = false;
  m_channel = channel;
  return true;
}


bool IECFileDevice::armResidentFastLoader(uint8_t variant, uint8_t rxtx)
{
#if defined(IEC_SUPPORT_SOFTLOAD) && defined(IEC_IMPL_SOFTLOAD)
  if( !isFastLoaderEnabled(iecFastLoadFamily(variant)) ) return false;
  m_fastload.setResident(variant, rxtx);
  return true;
#else
  (void) variant; (void) rxtx;
  return false;
#endif
}


#ifdef IEC_SUPPORT_SOFTLOAD
bool IECFileDevice::startFastLoader(uint8_t variant, uint8_t param, uint8_t rxtx, const uint8_t *cmd, uint8_t cmdLen, uint16_t crc)
{
  (void) crc;
  if( m_handler==NULL ) return false;

#ifndef IEC_IMPL_SOFTLOAD
  // Detection only on this board: nothing can be dispatched to, so the routing
  // below is not compiled. The M-E still reaches the drive's override, which
  // logs the loader name and the CRC, and then falls through to the standard
  // protocol.
  (void) variant; (void) param; (void) rxtx; (void) cmd; (void) cmdLen;
  return false;
#else

  // A loader that needs the bus to itself takes it for the drive that detected
  // it; setBusExclusive() deactivates every other device until the C64 resets.
  m_handler->claimBusExclusive(this, variant, rxtx);

  // Three of sd2iec's loaders are protocols IECBusHandler already speaks, at
  // the very same M-E addresses the signature matchers above watch for. Route
  // them to the existing request path rather than reimplementing them: the CRC
  // then acts as a backstop, catching an upload variation whose byte sequence
  // the matcher does not recognise.
  //
  // These are handled HERE rather than in runFastLoader() because they need
  // m_channel and m_eoi set up, which the bus handler cannot reach.
  switch( variant )
    {
#ifdef IEC_FP_EPYX
    case IEC_FLV_EPYXCART:
      // sd2iec's load_epyxcart receives a 256-byte stage 2 and then a file
      // name, which is exactly what receiveEpyxHeader() does.
      fastLoadRequest(IEC_FP_EPYX, IEC_FL_PROT_HEADER);
      return true;
#endif

#ifdef IEC_FP_HYPRALOAD
    case IEC_FLV_HYPRALOAD:
      // The signature matcher above already recognises Hypra-Load; this is the
      // CRC catching an upload variation whose byte sequence it does not know.
      m_eoi = false;
      m_channel = 0;
      fastLoadRequest(IEC_FP_HYPRALOAD, IEC_FL_PROT_LOAD);
      return true;
#endif

#ifdef IEC_FP_AR6
    case IEC_FLV_AR6_1581_LOAD:
      m_eoi = false;
      m_channel = 0;
      fastLoadRequest(IEC_FP_AR6, IEC_FL_PROT_LOAD);
      return true;

    case IEC_FLV_AR6_1581_SAVE:
      m_eoi = false;
      m_channel = 1;
      fastLoadRequest(IEC_FP_AR6, IEC_FL_PROT_SAVE);
      return true;
#endif

    default:
      break;
    }

  // Everything else goes to the bus handler, which owns the pin timing every
  // transfer needs. A loader with no implementation there returns false, which
  // lets the M-E through so the host falls back to the standard protocol
  // instead of waiting for a transfer that will never start.
  return m_handler->runFastLoader(this, variant, param, rxtx, cmd, cmdLen, m_fastload.capturedData());
#endif
}
#endif


bool IECFileDevice::checkMWcmds(const struct MWSignature *sig, uint8_t sigLen, uint8_t offset)
{
  if( m_uploadCtr==0 && 
      checkMWcmd(pgm_read_word_near(&(sig[0].address)),
                 pgm_read_byte_near(&(sig[0].len)),
                 pgm_read_byte_near(&(sig[0].checksum))) )
    {
      m_uploadCtr = offset+1;
      return true;
    }
  else if( m_uploadCtr >= offset && m_uploadCtr < offset+sigLen && 
           checkMWcmd(pgm_read_word_near(&(sig[m_uploadCtr-offset].address)),
                      pgm_read_byte_near(&(sig[m_uploadCtr-offset].len)),
                      pgm_read_byte_near(&(sig[m_uploadCtr-offset].checksum))) )
    {
      m_uploadCtr++;
      return true;
    }
  else
    return false;
}


bool IECFileDevice::checkMWcmd(uint16_t addr, uint8_t len, uint8_t checksum) const
{
  // check buffer length and M-W command
  if( m_writeBufferLen<len+6 || strncmp_P((const char *) m_writeBuffer, PSTR("M-W"), 3)!=0 )
    return false;

  // check data length and destination address
  if( m_writeBuffer[3]!=(addr&0xFF) || m_writeBuffer[4]!=((addr>>8)&0xFF) || m_writeBuffer[5]!=len )
    return false;

  // check checksum
  uint8_t c = 0;
  for(uint8_t i=0; i<len; i++) c += m_writeBuffer[6+i];

  return c==checksum;
}


void IECFileDevice::setStatus(const char *data, uint8_t dataLen)
{
#if DEBUG>0
  logStatus(m_devnr, data, dataLen);
#endif
  m_statusBufferPtr = 0;
  m_statusBufferLen = min((uint8_t) IECFILEDEVICE_STATUS_BUFFER_SIZE, dataLen);
  memcpy(m_statusBuffer, data, m_statusBufferLen);
  m_statusEoi = true;
}


void IECFileDevice::clearStatus()
{
  setStatus(NULL, 0);
}


uint8_t IECFileDevice::peekStatus(char *buffer, uint8_t bufferSize)
{
  if( m_statusBufferPtr >= m_statusBufferLen )
    return 0;

  uint8_t len = min((uint8_t) (m_statusBufferLen - m_statusBufferPtr), bufferSize);
  memcpy(buffer, m_statusBuffer + m_statusBufferPtr, len);
  return len;
}


void IECFileDevice::reset()
{
#if DEBUG>0
#if IEC_MAX_DEVICES>1
  Serial.write('#'); Serial.print(m_devnr); Serial.write(' ');
#endif
  Serial.println(F("RESET"));
#endif

  m_statusBufferPtr = 0;
  m_statusBufferLen = 0;
  m_writeBufferLen = 0;
  memset(m_readBufferLen, 0, 15);
  m_channel = 0xFF;
  m_cmd = IFD_NONE;
  m_opening = false;
  m_uploadCtr = 0;
  m_eoi = true;
  m_statusEoi = true;
  m_rawFilenameOpen = false;
#ifdef IEC_SUPPORT_SOFTLOAD
  // a half-finished upload and a resident-loader arm are both gone after a
  // RESET: the computer starts over, and GEOS re-sends "GEOS" when it boots
  m_fastload.reset();
#endif

  IECDevice::reset();
}


void IECFileDevice::task()
{
  // see comment in IECFileDevice constructor
  if( m_canServeATN ) fileTask();
}
