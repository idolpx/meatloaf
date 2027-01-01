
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

#if defined(BUILD_IEC)

#include "drive.h"
#include "drive_filename.h"
#include "drive/dos/cbm_dos.h"
#include "drive/dos/cmd_dos.h"
#include "drive/dos/ide64_dos.h"
#include "drive/dos/open_spec.h"
#include "drive/dos/open_raw.h"

#include <algorithm>
#include <new>
#include <cstring>
#include <ctime>
#include <sstream>
#include <unordered_map>

#include "make_unique.h"

#include "meatloaf.h"
#include "meat_session.h"
#include "network/http.h"
#include "mlConfig.h"
#include "fuji.h"
#include "fnFsSD.h"
#include "fnWiFi.h"
#include "fnSystem.h"
#include "led.h"
#include "utils.h"
#include "time_converter.h"

#include "meat_media.h"
#include "media/hd/partition_select.h"
#include "media/file/p00.h"
#ifndef DISABLE_TAPE   // MEATLOAF-GATE
#include "media/tape/tap.h"
#endif
#include "qrmanager.h"
#include "../../www/ws/activity.h"

#include "../../../include/global_defines.h"
#include "../../../include/debug.h"
//#include "../../../include/version.h"
#include "../../../include/cbm_defines.h"
#include "Esp.h"
#include "../../bus/iec/iec.h"
#include "GOCartLink.h"
#ifdef PIN_GOCART_CS
#include <driver/gpio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#endif

// Buffering data when reading/writing streams because during regular (non-fastloader)
// transmissions, the read/write functions are called for each single byte at a time and
// reading/writing MStream one byte at a time can be time consuming.
// To be safe, BUFFER_SIZE should always be >=256
#define BUFFER_SIZE 512

static inline void *psram_malloc(size_t sz) {
    void *p = heap_caps_malloc(sz, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : malloc(sz);
}


#if 1
static const char *getCStringLog(std::string s)
{
    size_t i, len = s.length();
    for(i=0; i<len && isprint(s[i]); i++);

    if( i==len )
        return s.c_str();
    else
        {
        static const char* digits = "0123456789ABCDEF";
        static std::string ss;
        ss.clear();
        for(i=0; i<len; i++)
            {
            if( isprint(s[i]) ) 
                ss += s[i];
            else
                {
                uint8_t d = (uint8_t) s[i];
                ss += "[";
                ss += digits[d/16];
                ss += digits[d&15];
                ss += "]";
                }
            }
        
        return ss.c_str();
    }
}
#else
#define getCStringLog(s) (s).c_str()
#endif



#ifdef MEATLOAF_CARD_DETECT_HOTPLUG
static bool isSdPath(const std::string &url)
{
    return url == "sd:" || mstr::startsWith(url, "sd:/") ||
           url == "/sd" || mstr::startsWith(url, "/sd/");
}

static bool isSdBacked(const MFile *file)
{
    // A media file can be several containers deep. The physical SD source is
    // therefore not necessarily the outer object's own URL.
    for (int depth = 0; file != nullptr && depth < 16; depth++)
    {
        if (file->scheme == "sd" || isSdPath(file->url))
            return true;

        if (file->sourceFile == file)
            break;
        file = file->sourceFile;
    }
    return false;
}
#endif


// -------------------------------------------------------------------------------------------------


iecChannelHandler::iecChannelHandler(iecDrive *drive)
{ 
    m_drive = drive;
    m_data = (uint8_t*)psram_malloc(BUFFER_SIZE);
    m_len = 0;
    m_ptr = 0;
}


iecChannelHandler::~iecChannelHandler()
{ 
    free(m_data);
}


uint8_t iecChannelHandler::read(uint8_t *data, uint8_t n)
{
    // if buffer is empty then re-fill it
    if( m_ptr >= m_len )
    {
        // stream already confirmed exhausted — don't call readBufferData again
        if( m_eos ) return 0;

        m_ptr = 0;
        m_len = 0;
        m_wouldBlock = false;

        uint8_t st = readBufferData();
        if( st!=ST_OK )
        {
            m_drive->setStatusCode(st);
            return 0;
        }
        // If readBufferData filled nothing, stream is exhausted — latch EOS here
        // rather than relying on m_stream->eos() which can be transiently inconsistent
        // (e.g. HTTP complete() flag racing with the ESP-IDF event loop).
        // Non-blocking streams that returned _MEAT_NO_DATA_AVAIL set m_wouldBlock so
        // an empty poll yields 0 bytes without permanently closing the channel.
        if( m_len == 0 )
        {
            if( !m_wouldBlock )
            {
                //Debug_printv("EOS latched: m_ptr[%d] m_len[%d]", m_ptr, m_len);
                m_eos = true;
            }
            return 0;
        }
    }

    // read data from buffer
    if( m_ptr < m_len )
    {
        if( n==1 )
        {
            // common case during regular (non-fastloader) load
            data[0] = m_data[m_ptr++];
            m_position++;
            return 1;
        }
        else
        {
            // copy as much data as possible
            n = std::min((size_t) n, (size_t) (m_len - m_ptr));
            memcpy(data, m_data + m_ptr, n);
            m_ptr += n;
            m_position += n;
            return n;
        }
    }
    else
    {
        return 0;
    }
}


uint8_t iecChannelHandler::write(uint8_t *data, uint8_t n)
{
    // if buffer is full then empty it
    if( m_len+n > BUFFER_SIZE )
    {
        uint8_t st = writeBufferData();
        if( st!=ST_OK )
        {
            m_drive->setStatusCode(st);
            return 0;
        }

        m_ptr = 0;
        m_len = 0;
    }

    // write data to buffer
    if( n==1 )
    {
        // common case during regular (non-fastloader) save
        m_data[m_len++] = data[0];
    }
    else
    {
        // copy data
        memcpy(m_data + m_len, data, n);
        m_len += n;
    }

    m_position += n;
    return n;
}


// -------------------------------------------------------------------------------------------------


iecChannelHandlerFile::iecChannelHandlerFile(iecDrive *drive, std::shared_ptr<MStream> stream, int fixLoadAddress) : iecChannelHandler(drive)
{
    m_stream = stream;
    m_fixLoadAddress = fixLoadAddress;
    m_timeStart = esp_timer_get_time();
    m_byteCount = 0;
    m_transportTimeUS = 0;
}


iecChannelHandlerFile::~iecChannelHandlerFile()
{
    double seconds = (esp_timer_get_time()-m_timeStart) / 1000000.0;

    if( m_stream->mode == std::ios_base::out && m_len>0 )
        writeBufferData();

    m_stream->close();
    Debug_printv("Stream closed.");

    // Media image writes report errors (e.g. DISK FULL) at close time, when
    // the final block and directory entry are committed.
    if( m_stream->mode == std::ios_base::out && m_stream->error() )
        m_drive->setStatusCode(writeErrorStatus(m_stream->error()));

    // If a .config file was just saved, drop the cached lookups so its
    // base_url redirect takes effect immediately instead of after the TTL.
    if( m_stream->mode == std::ios_base::out && mstr::endsWith(m_stream->url, ".config") )
        MFSOwner::invalidateConfigCache();

    double cps = m_byteCount / seconds;
    const char *dir = (m_stream->mode == std::ios_base::in) ? "Sent"
                    : (m_stream->mode == std::ios_base::out) ? "Received"
                    : "Transferred";
    Debug_printv("%s %lu bytes in %0.2f seconds @ %0.2f B/s", dir, m_byteCount, seconds, cps);

    // "Sent" (mode == in) is a LOAD from the C64's perspective.
    if( m_stream->mode == std::ios_base::in && m_byteCount > 0 )
    {
        std::string basename = m_stream->url;
        size_t slash = basename.find_last_of('/');
        if (slash != std::string::npos)
            basename = basename.substr(slash + 1);

        char loadMsg[160];
        snprintf(loadMsg, sizeof(loadMsg), "%s (%lu bytes @ %.0f B/s)", basename.c_str(), m_byteCount, cps);
        notify_activity(m_drive->activitySource(), "load", loadMsg);
    }

    double tseconds = m_transportTimeUS / 1000000.0;
    cps = m_byteCount / (seconds-tseconds);
    Debug_printv("Transport (network/sd) took %0.3f seconds, pure IEC transfers @ %0.2f B/s", tseconds, cps);

    m_drive->getDisplay()->idle();
    //Debug_printv("Stop Activity");

  //delete m_stream;
}

// For network streams (read-write mode), forward writes directly to the
// stream instead of buffering in the shared m_data[] read buffer.
// This is critical for full-mode HTTP: PRINT# commands must reach
// HTTPMStream::write() before the C64 can GET# back the response.
// ALSO: after forwarding a command, reset the IEC buffer so the next
// readBufferData() call (from the subsequent GET# or read) fills from
// the stream's freshly-positioned cursor.  Without this, m_eos locks
// the buffer permanently and mode-switch commands (r-h, r-b, status)
// can never re-fill from a different region of the response.
uint8_t iecChannelHandlerFile::write(uint8_t *data, uint8_t n) {
    if (m_stream && (m_stream->mode & std::ios_base::out)) {
        uint64_t t = esp_timer_get_time();
        size_t written = m_stream->write(data, n);
        m_transportTimeUS += (esp_timer_get_time() - t);
        // Guard against streams returning (uint32_t)-1 on failure: clamping to 0
        // avoids corrupting counters or truncating -1 to 255 on return.
        if (written > n) {
            written = 0;
        }
        m_byteCount += written;
        // This path returns without reaching iecChannelHandler::write(), so
        // the channel position has to be advanced here too.
        m_position += written;
        if (written < n || m_stream->error()) {
            Debug_printv("Error: direct write failed: written[%u] < n[%u] err[%u]",
                         (unsigned)written, (unsigned)n, (unsigned)m_stream->error());
            m_drive->setStatusCode(ST_WRITE_VERIFY);
            return (uint8_t)written;
        }
        // Clear EOS and reset the IEC buffer so the next readBufferData()
        // refills from the stream's freshly-positioned cursor.
        // Mode-switch commands (r-h, r-b, status) reposition the stream's
        // internal _responseBufPos — stale m_data bytes must be discarded.
        // A stream whose read side is a separate flow of messages (ws://)
        // or raw bidirectional socket (tcp://) opts out: what is buffered is
        // data the server already sent, and dropping it would lose bytes
        // (see discardsReadAheadOnWrite).
        if (m_stream->discardsReadAheadOnWrite())
        {
            m_ptr = 0;
            m_len = 0;
            m_eos = false;
            // Zero the buffer so stale "Co" bytes from a prior response
            // can't leak into the next readBufferData refill.
            memset(m_data, 0, BUFFER_SIZE);
        }
        return (uint8_t)written;
    }
    return iecChannelHandler::write(data, n);
}


uint8_t iecChannelHandlerFile::writeBufferData()
{
    /*
    // if m_stream is within a disk image then m_stream->mode does not get initialized properly!
    if( m_stream->mode != std::ios_base::out )
        return ST_FILE_TYPE_MISMATCH;
    else
    */
    {
        Debug_printv("bufferSize[%d]", m_len);
        uint64_t t = esp_timer_get_time();
        size_t n = m_stream->write(m_data, m_len);
        m_transportTimeUS += (esp_timer_get_time()-t);
        if (n > m_len)
            n = 0;
        m_byteCount += n;
        if( n<m_len || m_stream->error() )
        {
            Debug_printv("Error: write failed: n[%d] < m_len[%d]", n, m_len);
            return ST_WRITE_VERIFY;
        }
    }

    return ST_OK;
}


uint8_t iecChannelHandlerFile::readBufferData()
{
    /*
    // if m_stream is within a disk image then m_stream->mode does not get initialized properly!
    if( m_stream->mode != std::ios_base::in )
        return ST_FILE_TYPE_MISMATCH;
    else
    */
    {
        //Debug_printv("size[%lu] avail[%lu] pos[%lu] eos[%d] error[%d] m_len=%d m_eos=%d", m_stream->size(), m_stream->available(), m_stream->position(), m_stream->eos(), m_stream->error(), m_len, m_eos);
        Debug_printv("size[%lu] avail[%lu] pos[%lu]", m_stream->size(), m_stream->available(), m_stream->position());
        // if (m_stream->size() == 0)
        //     return ST_FILE_NOT_FOUND;

        if ( m_stream->size() > 0)
        {
            // send progress percentage
            uint8_t percent = (static_cast<uint64_t>(m_stream->position()) * 100) / m_stream->size();
            m_drive->getDisplay()->progress(percent);
        }
        else
        {
            // we don't know the size of the stream, so just show activity without progress
            m_drive->getDisplay()->activity();
        }
        fnLedManager.toggle(eLed::LED_BUS);

        // try to fill buffer
        m_len = 0;
        m_wouldBlock = false;
        do 
        {
            uint64_t t = esp_timer_get_time();
            uint32_t got = m_stream->read(m_data+m_len, BUFFER_SIZE-m_len);
            m_transportTimeUS += (esp_timer_get_time()-t);

            if (got == _MEAT_NO_DATA_AVAIL) {
                // Non-blocking stream has no bytes ready right now. Deliver
                // whatever already arrived; if nothing did, leave m_eos unset
                // so the next read polls again.
                if (m_len == 0)
                    m_wouldBlock = true;
                break;
            }
            if (got == 0) {
                // Network streams in full-mode HTTP may return 0 when a
                // mode region is exhausted (headers done, body waiting), and
                // raw sockets return 0 on peer close or transport error.
                break;
            }
            if (got > BUFFER_SIZE - m_len) {
                Debug_printv("Error: read returned invalid count: got[%lu]", (unsigned long)got);
                m_eos = true;
                return ST_DRIVE_NOT_READY;
            }
            m_len += got;

            // if m_fixLoadAddress is set, adjust the first two bytes
            if( m_fixLoadAddress>=0 && m_stream->position()==0 && m_len>=2 )
            {
                m_data[0] = (m_fixLoadAddress & 0x00FF);
                m_data[1] = (m_fixLoadAddress & 0xFF00) >> 8;
                m_fixLoadAddress = -1;
            }

            if (m_stream->error()) {
                Debug_printv("Error: read failed: got[%lu]", (unsigned long)got);
                return ST_DRIVE_NOT_READY;
            }
        } while( m_len<BUFFER_SIZE && (!m_stream->eos() || m_stream->sizeIsEstimate()) );

        m_byteCount += m_len;

        // If nothing was buffered and the stream recorded a transport error,
        // surface it on channel 15 and latch EOS. (If bytes were already
        // buffered before the error, deliver them first; the next refill sees
        // m_len == 0 with m_stream->error() still set.)
        if (m_len == 0 && m_stream->error()) {
            m_eos = true;
            Debug_printv("Error: read failed: err[%u]", (unsigned)m_stream->error());
            return ST_DRIVE_NOT_READY;
        }

        // If we filled nothing and weren't merely waiting for non-blocking
        // data, latch EOS without re-querying m_stream->eos() — HTTP complete()
        // can be transiently false.
        if( m_len == 0 && !m_wouldBlock )
            m_eos = true;
    }

    //Debug_printv("bufferSize[%d]", m_len);
    return ST_OK;
}

// -------------------------------------------------------------------------------------------------


iecChannelHandlerBlock::iecChannelHandlerBlock(iecDrive *drive, std::shared_ptr<MStream> stream, uint32_t full_size)
  : iecChannelHandlerFile(drive, stream)
{
    // A fresh buffer reads as zeros; VICE allocates it zeroed too.
    memset(m_buf, 0, sizeof(m_buf));
    m_full_size = full_size;
}


uint8_t iecChannelHandlerBlock::read(uint8_t *data, uint8_t n)
{
    if( !m_buffer_mode )
        return iecChannelHandlerFile::read(data, n);

    // vdrive_iec_read(), BUFFER_MEMORY_BUFFER: the byte at length-1 carries
    // EOI and the pointer wraps to 1. Stop at that byte so the EOI lands on it.
    //
    // After that byte every read answers 0 until the buffer is positioned
    // again (B-P, U1/B-R, U2/B-W, or a write). IECFileDevice reads ahead and
    // its talk() clears the EOI flag; BASIC does every GET# as its own TALK,
    // and the bus handler asks for the next byte BEFORE the C64's UNTALK. A
    // single 0 was consumed inside the previous transaction and the next TALK
    // forgot the EOI, so the C64 read X Y Z X Y Z... with ST 0. A 0 that
    // lasts is what a file's end gives, and what IECFileDevice turns back
    // into EOI every time. (VICE wraps to byte 1 here; reading past EOI on a
    // "#" channel is the one place this differs.)
    if( m_at_end )
    {
        m_eoi = true;
        return 0;
    }
    m_eoi = false;
    uint8_t count = 0;
    while( count < n )
    {
        if( m_bufptr >= m_buflen )
            m_bufptr = 1;
        data[count++] = m_buf[m_bufptr++];
        if( m_bufptr >= m_buflen )
        {
            m_bufptr = 1;
            m_eoi = true;
            m_at_end = true;
            break;
        }
    }
    m_position += count;
    return count;
}


uint8_t iecChannelHandlerBlock::write(uint8_t *data, uint8_t n)
{
    if( !m_buffer_mode )
        return iecChannelHandlerFile::write(data, n);

    // vdrive_iec_write(), BUFFER_MEMORY_BUFFER: wraps to 0, not 1.
    m_at_end = false;
    for( uint8_t i = 0; i < n; i++ )
    {
        if( m_bufptr >= m_buflen )
            m_bufptr = 0;
        m_buf[m_bufptr++] = data[i];
        if( m_bufptr >= m_buflen )
            m_bufptr = 0;
    }
    m_position += n;
    return n;
}


uint8_t iecChannelHandlerBlock::readBlock(uint32_t offset, bool cbm)
{
    // Back to buffer mode whatever F-P left; the stream's size bounds reads
    // and must cover the whole container for the block read below.
    m_buffer_mode = true;
    m_eoi = false;
    m_at_end = false;
    repositioned(0);
    if( m_full_size > 0 )
        m_stream->setSize(m_full_size);

    uint32_t got = 0;
    if( m_stream->position(offset) )
    {
        while( got < sizeof(m_buf) )
        {
            uint32_t r = m_stream->read(m_buf + got, sizeof(m_buf) - got);
            if( r == 0 ) break;
            got += r;
        }
    }

    if( got < sizeof(m_buf) )
    {
        // vdrive_command_u1a2b: after a failed read the pointer is 1.
        m_bufptr = 1;
        m_buflen = 256;
        return ST_READ_NO_DATA;
    }

    if( cbm )
    {
        // B-R: byte 0 is the count of valid bytes; the readable part is
        // bytes 1..count, i.e. length = count+1, pointer 1.
        m_buflen = (uint16_t) m_buf[0] + 1;
        m_bufptr = 1;
    }
    else
    {
        m_buflen = 256;
        m_bufptr = 0;
    }
    return ST_OK;
}


uint8_t iecChannelHandlerBlock::writeBlock(uint32_t offset, bool cbm)
{
    m_buffer_mode = true;
    m_eoi = false;
    m_at_end = false;
    repositioned(0);
    if( m_full_size > 0 )
        m_stream->setSize(m_full_size);

    if( cbm )
    {
        // vdrive_command_block 'W': byte 0 is set from the pointer.
        int l = (int) m_bufptr - 1;
        m_buf[0] = (uint8_t) (l < 1 ? 1 : l);
    }

    if( !m_stream->position(offset) )
        return ST_WRITE_VERIFY;
    if( m_stream->write(m_buf, sizeof(m_buf)) != sizeof(m_buf) )
        return ST_WRITE_VERIFY;

    // after a B-W the pointer is 1; a U2 leaves it alone
    if( cbm )
        m_bufptr = 1;
    return ST_OK;
}


bool iecChannelHandlerBlock::enterStreamMode(uint32_t pos)
{
    if( m_full_size > 0 )
        m_stream->setSize(m_full_size);
    if( !m_stream->position(pos) )
        return false;
    m_buffer_mode = false;
    m_eos = false;
    return true;
}


iecChannelHandlerRel::iecChannelHandlerRel(iecDrive *drive, std::shared_ptr<RELMStream> rel) : iecChannelHandler(drive)
{
    m_rel = rel;
}


iecChannelHandlerRel::~iecChannelHandlerRel()
{
    // pads a record left part-written, as vdrive_rel_close does
    m_rel->close();
}


// One record, never more: the drive's read() raises EOI when it has been
// handed out (atEOI()). Past the last record this is a single CR with 50
// RECORD NOT PRESENT, which is still data - returning the status as an error
// would make the base read() swallow the CR.
uint8_t iecChannelHandlerRel::readBufferData()
{
    m_len = m_rel->readRecord(m_data, BUFFER_SIZE);
    if( m_rel->status() != ST_OK )
        m_drive->setStatusCode(m_rel->status());
    return ST_OK;
}


// Unused: write() passes everything straight through.
uint8_t iecChannelHandlerRel::writeBufferData()
{
    return ST_OK;
}


// Straight through: a record is written in place, and the buffered path would
// hold bytes back past the EOI that ends the record.
uint8_t iecChannelHandlerRel::write(uint8_t *data, uint8_t n)
{
    uint32_t written = m_rel->write(data, n);
    m_position += written;
    // whatever was read ahead of the write is no longer where the record is
    m_ptr = 0;
    m_len = 0;
    m_eos = false;
    if( m_rel->status() != ST_OK )
    {
        // Consume the bytes, as a 1541 does, and leave the error for channel
        // 15: returning fewer makes IECFileDevice keep them and call write()
        // again on every flush, re-running a failing grow (a BAM write per
        // block on a full disk) on the IEC task until the bus stalls.
        m_drive->setStatusCode(m_rel->status());
        return n;
    }
    return (uint8_t) written;
}


// The EOI of a PRINT# ends the record: pad it and move to the next one. A
// record nothing was written to is left alone, as vdrive_rel_listen only
// advances when WRITTEN_RECORD is set.
void iecChannelHandlerRel::endOfWrite()
{
    if( m_rel->recordWritten() )
        m_rel->endRecord();
    m_ptr = 0;
    m_len = 0;
    m_eos = false;
}

// -------------------------------------------------------------------------------------------------


// settings.directory.x00_header_names: list and look up .p00/.s00/.u00/.r00 on a plain
// filesystem by the CBM name in their P00 header. Read once per OPEN or listing,
// before any header is read, so the default (off) costs one config lookup.
// settings.directory.nfo_header (default 1): Meatloaf's [PATH]/[IMAGE]/[DIR]
// NFO lines at the top of a listing. Programs that read a listing as files -
// C64 OS among them - need it off; a CBM drive never sends such lines.
static bool nfoHeaderEnabled()
{
    const psram_json &settings = mlConfig["settings"];
    const psram_json &dir = (settings.is_object() && settings.contains("directory"))
                                ? settings.at("directory") : mlConfig["_"];
    return json_int(dir, "nfo_header", 1) != 0;
}

// settings.directory.extension_types (default 1): a host file's listing type
// is its own extension (D64, TXT, ...). Off, only the CBM types are shown: a
// host extension that names one (del/seq/prg/usr/rel/cbm/dir/???) is kept, anything else
// lists as DIR or PRG. Media entries already carry a CBM type.
static bool extensionTypesEnabled()
{
    const psram_json &settings = mlConfig["settings"];
    const psram_json &dir = (settings.is_object() && settings.contains("directory"))
                                ? settings.at("directory") : mlConfig["_"];
    return json_int(dir, "extension_types", 1) != 0;
}

static bool isCbmTypeName(const std::string &ext)
{
    if ( ext.size() != 3 )
        return false;
    std::string e = ext;
    for ( auto &c : e ) c = tolower((unsigned char) c);
    return e == "del" || e == "seq" || e == "prg" || e == "usr" || e == "rel" || e == "cbm" || e == "dir" || e == "???";
}

static bool x00HeaderNamesEnabled()
{
    // const-safe: a missing or non-object node falls through to the static null
    const psram_json &settings = mlConfig["settings"];
    const psram_json &dir = (settings.is_object() && settings.contains("directory"))
                                ? settings.at("directory") : mlConfig["_"];
    return json_int(dir, "x00_header_names", 0) != 0;
}

// Header name (UTF-8) and type letter of a plain x00 entry; false for anything
// else (other extension, container, network, unreadable or no signature).
static bool x00ReadHeader(MFile *entry, std::string &name, char &letter)
{
    if( entry == nullptr || !entry->pathInStream.empty() )
        return false;
    letter = x00TypeLetter(entry->name);
    if( letter == 0 )
        return false;
    // Resolved normally, so the scheme dispatches (SD, flash and network
    // alike) and the P00 decoder parses the 26-byte header.
    std::unique_ptr<MFile> x( MFSOwner::File(entry->url) );
    if( x == nullptr )
        return false;
    std::shared_ptr<MStream> s = x->getSourceStream(std::ios_base::in);
    if( s == nullptr || !s->isOpen() )
        return false;
    return s->x00Header(name);
}

// First x00 file in f's directory whose header name matches f->name (wildcards
// honoured). Caller owns the result; null when none matches.
static MFile *x00FindByHeader(MFile *f)
{
    if( !f->pathInStream.empty() )
        return nullptr;
    std::string dir = f->base();
    if( !dir.empty() && dir.back() == '/' )
        dir.pop_back();
    std::unique_ptr<MFile> d( MFSOwner::File(dir) );
    if( d == nullptr || !d->rewindDirectory() )
        return nullptr;
    std::string want = f->name;
    bool wildcard = mstr::contains(want, "*") || mstr::contains(want, "?");
    while( MFile *e = d->getNextFileInDir() )
    {
        std::string hname;
        char letter;
        if( x00ReadHeader(e, hname, letter) && mstr::compareFilename(hname, want, wildcard) )
        {
            // Re-resolve: a directory-listing entry is a bare host file, so
            // opening it would serve the 26-byte header as data. Resolved by
            // URL it gets the P00 decoder, as x00ReadHeader() does.
            MFile *hit = MFSOwner::File(e->url);
            delete e;
            return hit;
        }
        delete e;
    }
    return nullptr;
}

iecChannelHandlerDir::iecChannelHandlerDir(iecDrive *drive, MFile *dir) : iecChannelHandler(drive)
{
    m_dir = dir;
    m_headerLine = 1;
    m_x00_names = x00HeaderNamesEnabled();   // once per listing
    m_ext_types = extensionTypesEnabled();   // once per listing
    
    std::string scheme = m_dir->scheme;
    std::string url = m_dir->host;
    std::string path = m_dir->path;
    std::string archive = m_dir->media_archive;
    std::string image = m_dir->media_image;
    // Where we are INSIDE the image. `path` above is the container's path and
    // never shows it, so a listing of os/temporary looked identical to one of
    // the image root.
    std::string inImage = m_dir->pathInStream;
    if (archive.size() > 0) {
        mstr::replaceAll(path, archive, "");
        mstr::drop(path, 1);
    }
    if (image.size() > 0) {
        mstr::replaceAll(path, image, "");
        mstr::drop(path, 1);
    }
    mstr::replaceAll(path, "//", "/");

    if ( !m_drive->utf8Mode() )
    {
        scheme = mstr::toPETSCII2(scheme);
        url = mstr::toPETSCII2(url);
        path = mstr::toPETSCII2(path);
        archive = mstr::toPETSCII2(archive);
        image = mstr::toPETSCII2(image);
        inImage = mstr::toPETSCII2(inImage);
    }

    m_headers.clear();
    if( nfoHeaderEnabled() )
    {
        if( url.size()>0 )     addExtraInfo(scheme, url);
        if( path.size()>1 )    addExtraInfo("PATH", path);
        if( archive.size()>1 ) addExtraInfo("ARCHIVE", archive);
        if( image.size()>0 )   addExtraInfo("IMAGE", image);
        if( inImage.size()>0 ) addExtraInfo("DIR", inImage);
        if( m_headers.size()>0 ) m_headers.push_back("NFO ----------------");
    }

    // If SD Card is available and we are at the root path show it as a directory at the top
    if(m_dir->url.size() < 2 ) {
        if( fnSDFAT.running() )
            m_headers.push_back("DIR SD");

#ifndef MIN_CONFIG
        // This will be used to browse the network
        m_headers.push_back("DIR NETWORK");
#endif
    }
}


void iecChannelHandlerDir::setPattern(const std::string &pattern, char type)
{
    m_pattern = pattern;
    m_type = type;
    // A filtered listing has no room for the synthetic SD/NETWORK entries -
    // they are not files that matched. The NFO lines follow nfo_header.
    // "$*" matches everything, so it is not a filter.
    if ( m_pattern == "*" && !m_type )
        m_pattern.clear();
    if ( !m_pattern.empty() || m_type )
    {
        std::vector<std::string> keep;
        for ( auto &h : m_headers )
            if ( mstr::startsWith(h, "NFO") )
                keep.push_back(h);
        m_headers.swap(keep);
    }
}

iecChannelHandlerDir::~iecChannelHandlerDir()
{
    delete m_dir;

    m_drive->getDisplay()->idle();
    Debug_printv("Stop Activity");
}


void iecChannelHandlerDir::addExtraInfo(const std::string& title, const std::string& text)
{
    m_headers.emplace_back();
    std::string &h = m_headers.back();
    h.reserve(6 + title.size());
    h = "NFO ["; h += title; h += ']';
    for( size_t pos = 0; pos < text.size(); )
    {
        size_t n = std::min<size_t>(16, text.size() - pos);
        m_headers.emplace_back();
        std::string &line = m_headers.back();
        line.reserve(4 + n);
        line = "NFO ";
        line.append(text, pos, n);
        pos += n;
    }
}


uint8_t iecChannelHandlerDir::writeBufferData()
{
    return ST_FILE_TYPE_MISMATCH;
}


uint8_t iecChannelHandlerDir::readBufferData()
{
    m_drive->getDisplay()->activity();
    fnLedManager.toggle(eLed::LED_BUS);

    if( m_headerLine==1 )
    {
        // main header line
        m_data[0] = 0x01;   // Load Address low byte
        m_data[1] = 0x08;   // Load Address high byte
        m_data[2] = 1;      // BASIC line pointer low byte
        m_data[3] = 1;      // BASIC line pointer high byte
        m_data[4] = m_dir->media_partition;      // Partition number low byte
        m_data[5] = 0;      // Partition number high byte
        m_data[6] = 18;     // REVERSE ON
        m_data[7] = '"';
        Debug_printv("header[%s] id[%s]", m_dir->media_header.c_str(), m_dir->media_id.c_str());
        // media_header/media_id are UTF-8, like every other name in Meatloaf,
        // and are converted here for the same reasons the entry names below
        // are. Literals assigned to them are therefore written LOWERCASE, so
        // toPETSCII2 lands in the unshifted range the C64 draws as capitals.
        // Not PRODUCT_ID: that is uppercase because the status channel and the
        // serial banner take it raw, and this path converts.
        std::string name = m_dir->media_header.size() ? m_dir->media_header : "meatloaf cbm";
        if ( !m_drive->utf8Mode() )
        {
            if ( !m_dir->isCBM )
                name = U8Char::encodeACE(name);
            name = mstr::toPETSCII2( name );
        }
        size_t n = std::min(16, (int) name.size());
        memcpy(m_data+8, name.data(), n);
        while( n<16 ) { m_data[8+n] = ' '; n++; }
        m_data[24] = '"';
        m_data[25] = ' ';
        std::string id;
        if ( m_dir->media_id.size() )
        {
            mstr::replaceAll(m_dir->media_id, "{{id}}", mstr::format("%02i", m_drive->id()));
            id = m_drive->utf8Mode() ? m_dir->media_id : mstr::toPETSCII2( m_dir->media_id );
        }
        else
        {
            // Drive # as ID in browser mode. Lowercase for the same reason.
            std::string driveId = mstr::format("%02i 2a", m_drive->id());
            id = m_drive->utf8Mode() ? driveId : mstr::toPETSCII2( driveId );
        }
        // Exactly 5 chars ("ID" + DOS version) to keep the browser line aligned
        if ( id.size() > 5 )
            id.resize(5);
        else if ( id.size() < 5 )
            id.append(5 - id.size(), ' ');
        memcpy(m_data+26, id.data(), 5);
        m_data[31] = 0;
        m_len = 32;
        m_headerLine++;
    }
    else if( m_headerLine-2 < m_headers.size() )
    {
        // Send Extra INFO
        m_data[0] = 1;  // BASIC line pointer low byte
        m_data[1] = 1;  // BASIC line pointer high byte
        m_data[2] = 0;  // Block count low byte
        m_data[3] = 0;  // Block count high byte

        const std::string &header = m_headers[m_headerLine-2];
        size_t n = header.size() > 4 ? std::min<size_t>(16, header.size() - 4) : 0;
        memset(m_data + 4, ' ', 27);
        m_data[7] = '"';
        memcpy(m_data + 8, header.data() + 4, n);
        m_data[8 + n] = '"';
        memcpy(m_data + 26, header.data(), 3);
        m_data[31] = 0;
        m_len = 32;
        m_headerLine++;
    }
    else if( m_headerLine < 0xFF )
    {
        // file entries
        std::unique_ptr<MFile> entry;
        bool skip = false;
        // headers are only read when settings.directory.x00_header_names is on
        std::string x00_name;
        char x00_letter = 0;
        do 
        { 
            skip = false;
            x00_letter = 0;
            entry = std::unique_ptr<MFile>( m_dir->getNextFileInDir() ); 
            if( entry!=nullptr )
            {
                Debug_printv("[%s][%s]", entry->name.c_str(), entry->pathInStream.c_str());

                // filter directory listing here
                // by name pattern
                // by type (DIR/PRG/SEQ/USR/DEL)
                // by size
                // by date

                if ( entry->is_hidden )
                    skip = true;
                else if ( mstr::isJunk(entry->name) )
                    skip = true;
                else
                {
                    if ( m_x00_names && !x00ReadHeader(entry.get(), x00_name, x00_letter) )
                        x00_letter = 0;

                    // "$:NAME" / "$*=P": match what is LISTED - the x00 header
                    // name and type when that is what the listing shows.
                    if ( !m_pattern.empty() )
                    {
                        // compareFilename() overwrites its pattern argument
                        // with the name it matched: always hand it a copy.
                        std::string n = x00_letter ? x00_name : entry->name;
                        std::string pat = m_pattern;
                        bool wild = pat.find_first_of("*?") != std::string::npos;
                        if ( !mstr::compareFilename(n, pat, wild, false) )
                            skip = true;
                    }
                    if ( !skip && m_type )
                    {
                        // The type as the listing shows it: the x00 type, else
                        // the first letter of the type field (" PRG", "*SEQ<"
                        // or a host extension), else DIR or PRG as below.
                        char t = x00_letter;
                        if ( !t && (m_dir->isCBM || m_ext_types || isCbmTypeName(entry->extension)) )
                            for ( char c : entry->extension )
                                if ( isalpha((unsigned char) c) ) { t = c; break; }
                        if ( !t )
                            t = entry->isDirectory() ? 'D' : 'P';
                        if ( tolower((unsigned char) t) != tolower((unsigned char) m_type) )
                            skip = true;
                    }
                }

                //Debug_printv("name[%s] skip[%d]", entry->name.c_str(), skip);
            }
        }
        while( entry!=nullptr && skip == true );

        if( entry != nullptr )
        {
            //Debug_printv( ANSI_WHITE_BOLD "blocks[%lu] name[%s] ext[%s]", entry->blocks(), entry->name.c_str(), entry->extension.c_str());

            // directory entry
            uint16_t blocks = entry->blocks();
            if( x00_letter && entry->size >= P00MStream::HEADER_SIZE )
            {
                // Listed under its CBM name, so count the CBM file, not the
                // host file: leave out the 26-byte PC64 header. Same
                // arithmetic as MFile::blocks().
                uint32_t sz = entry->size - P00MStream::HEADER_SIZE;
                uint32_t bs = entry->media_block_size ? entry->media_block_size : 256;
                blocks = (sz > 0 && sz < bs) ? 1 : sz / bs;
            }
            m_data[m_len++] = 1;  // BASIC line pointer low byte
            m_data[m_len++] = 1;  // BASIC line pointer high byte
            m_data[m_len++] = blocks&255;  // Block count low byte
            m_data[m_len++] = blocks/256;  // Block count high byte
            if( blocks<10 )    m_data[m_len++] = ' ';
            if( blocks<100 )   m_data[m_len++] = ' ';
            if( blocks<1000 )  m_data[m_len++] = ' ';
            m_data[m_len++] = '"';

            // File name
            std::string name;
            if ( x00_letter )
            {
                // listed by the CBM name in its P00 header, with its CBM type
                name = x00_name;
            }
            else if ( !entry->pathInStream.empty() && !mstr::contains(entry->pathInStream, entry->name.c_str()) )
                name = entry->pathInStream;
            else
                name = entry->name;
            std::string ext = x00_letter ? x00TypeName(x00_letter) : entry->extension;
            if ( ext[0] == '_' )
                ext.clear();
            // A cast:// entry's type is the kind of player (roku, sonos...), not a host file
            // extension, so the extension_types setting does not hide it: programs pick
            // commands by it.
            if ( !m_dir->isCBM && !x00_letter && !m_ext_types && !isCbmTypeName(ext) && m_dir->scheme != "cast" )
                ext.clear();   // DIR or PRG below

            // Set the extension, then convert to PETSCII. Only the EXTENSION
            // handling depends on where the entry came from - the name is
            // UTF-8 either way and is converted unconditionally, below.
            if ( !m_dir->isCBM )
            {
                Debug_printv("original name[%s] ext[%s]", name.c_str(), ext.c_str());
                if ( !m_drive->utf8Mode() )
                {
                    // A host filename can hold characters PETSCII has no code for;
                    // ACE keeps them typable. Never do this to a CBM name - see
                    // the isCBM comment in meatloaf.h.
                    // (a header name is already a CBM name: round-trips, no ACE)
                    if ( !x00_letter )
                        name = U8Char::encodeACE(name);

                    ext  = U8Char::encodeACE(ext);
                    ext  = mstr::toPETSCII2( ext );
                }
                if( ext.size() )  // Enhanced directory entries with real file extension
                {
                    if( ext.size() >= 3 )
                        ext.resize(3);
                    else
                        ext.append(3 - ext.size(), ' ');
                }
                else if( entry->isDirectory() )
                {
                    ext = "DIR";
                }
                else
                {
                    ext = "PRG";
                }
                ext.insert(0, 1, ' '); // Clear closed and locked status display
                ext.push_back(' ');
            }
            else
            {
                // unescape slashes
                mstr::replaceAll(name, "\\", "/");

                // Normalize the extension to exactly 5 chars ("* + ext + <"
                // status field). decodeType() returns a 4-char value like
                // " PRG", but the fixed 5-byte memcpy below would then copy the
                // std::string NUL terminator into the middle of the directory
                // line, corrupting the C64 BASIC listing (truncates on relink).
                if( ext.size() < 5 )
                    ext.append(5 - ext.size(), ' ');
                else if( ext.size() > 5 )
                    ext.resize(5);
            }

            // The IEC boundary: everything upstream of here is UTF-8. A CBM
            // name round-trips exactly (toUTF8 at the producer, toPETSCII2
            // here); a host name has been ACE-encoded above so it is plain
            // ASCII by now. Note UTF-8 LOWERCASE maps to the unshifted PETSCII
            // range the C64 renders as capitals - which is why literal strings
            // destined for a listing are written in lowercase.
            if ( !m_drive->utf8Mode() )
                name = mstr::toPETSCII2( name );
            // Debug_printv("converted name[%s] ext[%s]", name.c_str(), ext.c_str());

#if 0
            // C64 compatibale filename (16+3 chars)
            {
                size_t n = std::min(16, (int) name.size());
                memcpy(m_data+m_len, name.data(), n);
                m_len += n;
                m_data[m_len++] = '"';

                // Extension gap
                n = 17-n;
                while(n-->0) m_data[m_len++] = ' ';

                // Extension
                memcpy(m_data+m_len, ext.data(), 3);
                m_len+=3;
                while( m_len<31 ) m_data[m_len++] = ' ';
                m_data[31] = 0;
                m_len = 32;
            }
#else
            // Full long filename (up to 30 chars)
            {
                size_t n = (int) name.size();
                memcpy(m_data+m_len, name.data(), n);

                m_len += n;
                m_data[m_len++] = '"';

                // Extension gap
                if (n<16)
                {
                    n = 16-n;
                    while(n-->0) m_data[m_len++] = ' ';
                }
                // else
                //     m_data[m_len++] = ' ';

                // C64 Media includes closed and locked status in extension
                // * + Extension + <
                memcpy(m_data+m_len, ext.data(), 5);
                m_len+=5;
                m_data[m_len++] = ' ';
                m_data[m_len++] = 0;

                //Debug_printv("data[%s] name[%s] ext[%s]", m_data, name.c_str(), ext.c_str());
            }
#endif
        }
        else
        {
            if (m_dir->media_partition != 0xFF) // Only show BLOCKS FREE footer if a partition is selected
            {
                // no more entries => footer
#ifdef IEC_FP_DOLPHIN
                // DolphinDos' MultiDubTwo copy program needs the "BLOCKS FREE" footer line, otherwise it aborts when reading source
                uint32_t free = m_dir->media_image.size() ? m_dir->media_blocks_free : std::min((int) m_dir->getAvailableSpace()/254, 65535);
                m_data[0] = 1;          // BASIC line pointer low byte
                m_data[1] = 1;          // BASIC line pointer high byte
                m_data[2] = free&255;   // Block count low byte
                m_data[3] = free/256;   // Block count high byte
                strcpy((char *) m_data+4, "BLOCKS FREE.");
#else
                uint32_t free = m_dir->media_image.size() ? m_dir->media_blocks_free : 0;
                m_data[0] = 1;          // BASIC line pointer low byte
                m_data[1] = 1;          // BASIC line pointer high byte
                m_data[2] = free&255;   // Block count low byte
                m_data[3] = free/256;   // Block count high byte
                if( m_dir->media_image.size() )
                    strcpy((char *) m_data+4, "BLOCKS FREE.");
                else
                    sprintf((char *) m_data+4, CBM_DELETE CBM_DELETE "%sBYTES FREE.", mstr::formatBytes(m_dir->getAvailableSpace()).c_str());
#endif
                int n = 4+strlen((char *) m_data+4);
                while( n<29 ) m_data[n++]=' ';

                // no more entries => end of program
                m_data[29] = 0;  // Terminate footer line
                m_data[30] = 0;  // End of program
                m_data[31] = 0;  // End of program
                m_len = 32;
            }
            else
            {
                // No footer line. m_data still holds the LAST directory entry,
                // so only zeroing the tail would send that line a second time
                // (a single partition listed twice under $=P). Send just the
                // end-of-program link.
                m_data[0] = 0;
                m_data[1] = 0;
                m_len = 2;
            }

            m_headerLine = 0xFF;
        }
    }

    return ST_OK;
}


// -------------------------------------------------------------------------------------------------


iecDrive::iecDrive(uint8_t devnum) : SystemFileDevice(devnum)
{
  //Debug_printv("id[%d]", devnum);
}


iecDrive::~iecDrive()
{
    for(int i=0; i<16; i++)
        if( m_channels[i]!=nullptr )
            close(i);
}

void iecDrive::begin()
{
    SystemFileDevice::begin();

    //Debug_printv("id[%d]", id());
    m_host = nullptr;

    set_cwd("/");
    m_memory.setROM("dos1541"); // Default to 1541 ROM

    m_vdrive = NULL;

    setStatusCode(ST_DOSVERSION);
    m_numOpenChannels = 0;
    for(int i=0; i<16; i++)
        m_channels[i] = nullptr;
#ifdef MEATLOAF_CARD_DETECT_HOTPLUG
    m_sdMediaGeneration = fnSDFAT.media_generation();
#endif

    // NOTE: reloadConfig() is NOT called here. begin() runs during bus attach
    // (main_setup() -> SYSTEM_BUS.setup()), which happens before fnWiFi.start().
    // A persisted network URL (fsp://, http://, ...) would call set_cwd() ->
    // getaddrinfo() before the LWIP tcpip task exists, aborting with
    // "assert failed: tcpip_send_msg_wait_sem ... Invalid mbox". Callers must
    // invoke reloadConfig() explicitly once WiFi is up (see main.cpp).
}

#ifdef PIN_GOCART_CS
// LOAD of a CRT file with a GOCart.64 cartridge connected: the file is sent to
// the cartridge, that starts it from its PSRAM (or stores it on its SD card and
// starts it, without PSRAM). The C64 waits in the LOAD until the
// cartridge resets it.
// Always true: error is empty if the cartridge is starting. Without an answer
// from the cartridge the LOAD fails ("GOCART NOT FOUND"): a CRT file loaded in
// the memory of the C64 is of no use, and it overwrites all of it (programs
// that copy the file read it on another channel)
static bool gocartLoad(MFile *f, const std::string &path, std::string &error)
{
    GOCartLink link;
    if( !link.begin() )
    {
        Debug_printv("GOCart.64: %s", link.error().c_str());
        error = link.error();
        for( auto &c : error ) c = toupper((unsigned char) c);
        return true;
    }
    if( !link.present() )
    {
        Debug_printv("GOCart.64: %s", link.error().c_str());
        error = "GOCART NOT FOUND";
        return true;
    }

    auto stream = f->getSourceStream(std::ios_base::in);
    if( stream==nullptr || !stream->isOpen() )
    {
        error = "CANNOT READ FILE";
        return true;
    }

    std::string name = GOCartLink::nameFromPath(path);
    Debug_printv("GOCart.64: sending [%s] size[%lu]", name.c_str(), (unsigned long) stream->size());

    // Stop at STARTING: this task must be back on the bus to see the RESET
    stream->setSequentialAccess(true);
    bool ok = link.send(name, stream->size(), true,
        [&](uint8_t *buf, uint32_t n) { return stream->read(buf, n); }, nullptr, false);
    stream->setSequentialAccess(false);
    stream->close();

    Debug_printv("GOCart.64: %s%s, %lu transactions, %lu without answer", ok ? "starting" : link.error().c_str(),
                 ok && (link.lastFlags() & GOCartLink::FLAG_IN_PSRAM) ? " from the PSRAM" : "",
                 (unsigned long) link.transactions(), (unsigned long) link.lost());
    if( !ok )
    {
        error = link.error();
        for( auto &c : error ) c = toupper((unsigned char) c);
        return true;
    }

#if defined(IEC_HAS_RESET) && !defined(IEC_SPLIT_RESET)
    // Keep the C64 waiting until the RESET (some ms), or it would print an error
    // before. IECBusHandler::task() handles the RESET as soon as open() returns
    for( int i=0; i<100 && gpio_get_level(PIN_IEC_RESET)!=0; i++ )
        vTaskDelay(1);
#endif
    return true;
}
#endif

bool iecDrive::open(uint8_t channel, const char *cname, uint8_t nameLen)
{
    Debug_printv("iecDrive::open(#%d, %d, \"%s\")", m_devnr, channel, cname);

    const bool rawFilenameOpen = m_rawFilenameOpen;

    // A fresh OPEN after a card change must never reuse the previous card's
    // D64/VDrive or directory channel. Continue the OPEN from root after the
    // stale state has been discarded.
#ifdef MEATLOAF_CARD_DETECT_HOTPLUG
    synchronizeSdMedia();
#endif

    // The DOS is never swapped while it is executing; this is one of the two
    // points where a pending change of media kind is applied.
    applyResetCwd();
    ensureDos();

    m_display->activity();
    fnLedManager.toggle(eLed::LED_BUS);

//#ifdef USE_VDRIVE
    if( Meatloaf.use_vdrive )
    {
        if (m_vdrive!=nullptr && (strncmp(cname, "//", 2)==0 || strncmp(cname, "ML:", 3)==0 || strstr(cname, "://")!=NULL) )
        {
            Debug_printv("Closing VDrive");
            delete m_vdrive;
            m_vdrive = NULL;
        }
        if( m_vdrive!=nullptr )
        {
            bool ok = m_vdrive->openFile(channel, cname, nameLen, false, rawFilenameOpen);
            Debug_printv("File opened on VDrive");
            setStatusCode(ok ? ST_OK : ST_VDRIVE);
            m_timeStart = esp_timer_get_time();
            m_byteCount = 0;
            return ok;
        }
    }

//#endif
    {
        // determine file name, mode (read/write) and overwrite flag
        OpenRequest req = parseOpenSpec(channel, std::string_view(cname), rawFilenameOpen);
        std::string name = std::move(req.name);
        const std::ios_base::openmode mode = req.mode;
        const bool overwrite = req.overwrite;

        if ( m_cwd == nullptr )
        {
            Debug_printv("opening channel[%d] m_cwd[NULL] name[%s] mode[%s]", channel, name.c_str(), 
                    mode==std::ios_base::out ? (overwrite ? "replace" : "write") : "read");
        }
        else
        {
            Debug_printv("opening channel[%d] m_cwd[%s] name[%s] mode[%s]", channel, m_cwd->url.c_str(), name.c_str(), 
                    mode==std::ios_base::out ? (overwrite ? "replace" : "write") : "read");
        }

        if( name.length()==0 )
        {
            Debug_printv("Error: empty file name");
            setStatusCode(ST_SYNTAX_BAD_NAME);
        }
        else
        {
            if( m_channels[channel] )
            {
                Debug_printv("channel[%d] is already in use, closing it before re-opening", channel);
                close(channel);
            }

            // "#" is DIRECT ACCESS: the channel gets the CONTAINER's own byte
            // stream instead of a file inside it, so B-P and B-R can roam the
            // whole image. A real drive takes a buffer number ("#3"); there is
            // one stream per channel here, so a trailing number is accepted
            // and ignored. Anything else after the '#' is a filename.
            if( req.direct_access )
            {
                if( m_cwd == nullptr )
                {
                    setStatusCode(ST_DRIVE_NOT_READY);
                    return false;
                }

                // A "#" channel is read/write on a CBM drive whatever the OPEN
                // said (programs never pass ",W"), so the container is opened
                // in|out when it can be written, read-only otherwise -- U2/B-W
                // then answer 26. NEVER plain out: opening a container for
                // write TRUNCATES the image. FTP and FSP refuse in|out, hence
                // the read-only fallback.
                //
                // A fresh MFile on the cwd's own url carries no pathInStream,
                // so getSourceStream() selects no entry: seekCalled stays false
                // and reads pipe raw container bytes through readContainer(),
                // which is exactly the direct-access view. getSourceStream()
                // also builds a FRESH stream per open, so this cannot disturb
                // the ImageBroker instance a directory listing is using.
                std::unique_ptr<MFile> image(MFSOwner::File(m_cwd->url));
                std::shared_ptr<MStream> stream = nullptr;
                if( image && image->isWritable && !m_writeProtected )
                    stream = image->getSourceStream(std::ios_base::in | std::ios_base::out);
                if( (stream == nullptr || !stream->isOpen()) && image )
                {
                    image.reset(MFSOwner::File(m_cwd->url));
                    stream = image ? image->getSourceStream(std::ios_base::in) : nullptr;
                }
                if( stream == nullptr || !stream->isOpen() )
                {
                    Debug_printv("Error: no container stream for direct access [%s]",
                                 m_cwd->url.c_str());
                    setStatusCode(ST_DRIVE_NOT_READY);
                    return false;
                }

                // The container's length bounds the stream view F-P switches
                // to, and nothing sets _size for the no-entry view. Taken off
                // the raw file: MFSOwner::File(url, true) forces defaultFS,
                // the established "give me the bytes" primitive, so the name
                // is not extension-sniffed back into another D64MFile.
                uint32_t full_size = 0;
                {
                    std::unique_ptr<MFile> raw(MFSOwner::File(m_cwd->url, true));
                    auto raw_stream = raw ? raw->getSourceStream() : nullptr;
                    if( raw_stream != nullptr )
                        full_size = raw_stream->size();
                }
                if( full_size > 0 )
                    stream->setSize(full_size);

                m_channels[channel] = new iecChannelHandlerBlock(this, stream, full_size);
                m_channels[channel]->setName(m_cwd->url + " (direct)");

                m_numOpenChannels++;
                setStatusCode(ST_OK);
                Debug_printv("Direct access channel[%d] on [%s] block size[%lu]",
                             channel, m_cwd->url.c_str(), (unsigned long) stream->block_size);
                return true;
            }

            if ( m_writeProtected && (mode & std::ios_base::out) )
            {
                Debug_printv("Error: drive write protected [%s]", name.c_str());
                setStatusCode(ST_WRITE_PROTECT_ON);
                return false;
            }

            // "0:" and "1:" select a drive inside a Commodore DOS device;
            // they are not part of the directory pattern and must not be
            // confused with CMD's alphanumeric filters.
            iecNormalizeDirectoryDrivePrefix(name);

            // Handle CMD-style directory filters by preserving them in URL
            bool wasDirListing = false;
            std::string dirPattern, dirPath;
            char dirType = 0;
            // A path and/or name pattern on local media ("$:NAME", "$0:NAME*",
            // "$//OS/:*", "$*=P") is resolved and filtered here; a network
            // listing still hands it to its server below.
            if ( name[0] == '$' && m_cwd->scheme.empty() && parseDirectoryRequest(name, dirPath, dirPattern, dirType) ) {
                if ( !m_utf8Mode )
                    dirPattern = mstr::toUTF8(dirPattern);
                name = cmdPath(dirPath);       // "" lists the current directory
                wasDirListing = true;
            }
            else if ( name[0] == '$' ) {
                // Check if this is a CMD-style filter (e.g., $=P, $GAME*, $=P:GAME*)
                // Local media got here only for "$", "$0" (a plain listing) or
                // "$=..." (the partition list "$=P", resolved by the media);
                // a network listing keeps any filter for its server.
                bool keep = name.length() > 1 &&
                            ( name[1] == '=' || (!m_cwd->scheme.empty() && isalnum(name[1])) );
                if (keep) {
                    // This looks like a CMD filter - preserve it for the server
                    Debug_printv("CMD filter detected: [%s]", name.c_str());
                    // Don't clear the name - let the server handle CMD filtering
                } else {
                    // Plain "$" - traditional directory listing
                    name.clear();
                    wasDirListing = true;
                }
            }

            // get file
            Debug_printv( ANSI_MAGENTA_BOLD_HIGH_INTENSITY "Changing directory to [%s][%s] hex[%s]", m_cwd->url.c_str(), name.c_str(), mstr::toHex(name).c_str());
            if ( !m_utf8Mode )
            {
                name = mstr::toUTF8(name);
                name = U8Char::decodeACE(name);
            }
            MFile *f = iecResolveOpenFilename(m_cwd.get(), name, rawFilenameOpen);
            if (f == nullptr)
            {
                Debug_printv("Error: could not find file system for URL [%s]", name.c_str());
                setStatusCode(ST_FILE_NOT_FOUND);
            }
            else
            {
                bool is_dir = f->isDirectory();
                Debug_printv("isdir[%d] url[%s][%s]", is_dir, f->url.c_str(), f->pathInStream.c_str());

                if (is_dir)
                {
                    if( mode == std::ios_base::in )
                    {
                        // // reading directory
                        // bool isProperDir = false;
                        // std::unique_ptr<MFile> entry(f->getNextFileInDir());
                        // Debug_printv("First entry in directory [%s] is [%s] cwd[%s]", f->url.c_str(), entry==nullptr ? "NULL" : entry->name.c_str(), m_cwd->url.c_str());
                        // if( entry==nullptr )
                        // {
                        //     // if we can't open the file stream then assume this is an empty directory
                        //     std::shared_ptr<MStream> s = f->getSourceStream(mode);
                        //     //if( s==nullptr || !s->isOpen() ) isProperDir = true;
                        //     Debug_printv("stream for directory [%s] is [%s]", f->url.c_str(), s==nullptr ? "NULL" : (s->isOpen() ? "OPEN" : "CLOSED"));
                        //     if( s!=nullptr)
                        //     {
                        //         if( s->isOpen() )
                        //             isProperDir = true;
                        //     }
                        //     //delete s;
                        // }
                        // else
                        // {
                        //     Debug_printv("Directory [%s] first entry is [%s]", f->url.c_str(), entry->name.c_str());
                        //     delete entry;
                        //     isProperDir = true;
                        // }

                        // Debug_printv("isProperDir[%d]", isProperDir);
                        // if( isProperDir )
                        {
                            Debug_printv("Opening directory for reading [%s]", f->url.c_str());
                            // regular directory
                            if (!f->rewindDirectory())
                            //if (!f->rewindDirectory(filter, sort))
                            {
                                Debug_printv("Error: could not set current working directory to [%s]. Permission denied.", f->url.c_str());
                                setStatusCode(ST_PERMISSION_DENIED);
                            }
                            else
                            {
                                MFile* normalized = MFSOwner::File(f->url);
                                if (!mstr::startsWith(f->url, normalized->url.c_str()))
                                {
                                    delete f;
                                    f = normalized;
                                }
                                else
                                {
                                    delete normalized;
                                }

                                {
                                    auto *dh = new iecChannelHandlerDir(this, f);
                                    dh->setPattern(dirPattern, dirType);
                                    m_channels[channel] = dh;
                                }
                                m_channels[channel]->setName(f->fullUrl());
                                m_numOpenChannels++;
                                Debug_printv( ANSI_MAGENTA_BOLD_HIGH_INTENSITY "Change Directory Here! channel[%d] numChannels[%d] dir[%s]", channel, m_numOpenChannels, f->url.c_str());
                                //m_cwd.reset(MFSOwner::File(f->url));
                                // "$path:pattern" lists that directory and stays
                                // where it is, as a CBM drive does.
                                // fullUrl(), not url: inside an image url is the
                                // CONTAINER, so LOAD"OS",8 listed the directory and
                                // left the drive at the image root.
                                if ( dirPath.empty() )
                                    set_cwd(f->fullUrl(), true);
                                Debug_printv( ANSI_MAGENTA_BOLD_HIGH_INTENSITY "f.url[%s] m_cwd[%s]", f->url.c_str(), m_cwd->url.c_str());
                                Debug_printv("Reading directory [%s]", f->url.c_str());
                                setStatusCode(ST_OK);
                            }
                            f = nullptr; // f will be deleted in iecChannelHandlerDir destructor
                        }
                        // else
                        // {
                        //     // can't read file entries => treat directory as file
                        //     Debug_printv( ANSI_MAGENTA_BOLD_HIGH_INTENSITY "Treating directory as file [%s]", f->url.c_str());
                        //     m_cwd.reset(MFSOwner::File(f->url));
                        //     Debug_printv("Treating directory as file [%s]", f->url.c_str());
                        // }
                    }
                    else
                    {
                        // cannot write to directory
                        Debug_printv("Error: attempt to write to directory [%s]", f->url.c_str());
                        setStatusCode(ST_WRITE_PROTECT_ON);
                        delete f;
                        f = nullptr;
                    }
                }

                if( f != nullptr )
                {
                    // opening a file
                    // x00_header_names: after a plain lookup misses, try the CBM
                    // names inside .p00/.s00/.u00/.r00 headers. A .r00 goes to the
                    // REL path below; the others replace f and open as ordinary files.
                    MFile *x00_rel = nullptr;
                    if( (mode == std::ios_base::in) && x00HeaderNamesEnabled() && !f->exists() )
                    {
                        MFile *hit = x00FindByHeader(f);
                        if( hit != nullptr )
                        {
                            if( x00TypeLetter(hit->name) == 'r' )
                                x00_rel = hit;
                            else
                            {
                                delete f;
                                f = hit;
                            }
                        }
                    }
                    if( (mode == std::ios_base::in) && !f->exists() )
                    {
                        // A REL file on a plain filesystem is a .r00 under a
                        // host name; ,L with a length creates one. Either way
                        // the status is set, 62 when it is neither.
                        if( !openMissingRel(channel, f, req.type == DosFileType::Rel, req.record_length, x00_rel) )
                            Debug_printv("Error: file doesn't exist [%s]", f->url.c_str());
                    }
                    else if( (mode == std::ios_base::out) && f->media_image.size()>0 && (!f->isWritable || f->pathInStream.empty()) )
                    {
                        // Files INSIDE writable disk media (D64 etc. on flash/SD) can be
                        // written; overwriting the image itself or media on read-only
                        // sources is still refused.
                        Debug_printv("Error: media not writable [%s]", f->url.c_str());
                        setStatusCode(ST_WRITE_PROTECT_ON);
                    }
                    else if( (mode == std::ios_base::out) && f->exists() && !overwrite && f->type != MFILE_OTHER )
                    {
                        // MFILE_OTHER (QR://, HASH://, …) are written in place to update
                        // their generated data, so the "already exists" guard (which
                        // would need @ to overwrite a real file) does not apply.
                        Debug_printv("Error: file exists [%s]", f->url.c_str());
                        setStatusCode(ST_FILE_EXISTS);
                    }
                    else
                    {
                        // VDrive needs full path including pathInStream
                        std::string full_path = f->url;
                        if ( f->pathInStream.size() ) {
                            full_path += '/'; full_path += f->pathInStream;
                        }

#ifdef PIN_GOCART_CS
                        // Channel 0 only (LOAD): copy programs still read the file
                        if( channel==0 && mode==std::ios_base::in && mstr::endsWith(full_path, ".crt", false) )
                        {
                            std::string error;
                            if( gocartLoad(f, full_path, error) )
                            {
                                if( !error.empty() )
                                    setStatusCode(ST_DRIVE_NOT_READY, error);
                                delete f;
                                return false;
                            }
                        }
#endif

                        //Debug_printv( ANSI_RED_BOLD_HIGH_INTENSITY "VDrive Opening file [%s] mode[%s]", full_path.c_str(), mode==std::ios_base::in ? "read" : "write");
                        if( Meatloaf.use_vdrive && !is_dir && (m_vdrive=VDrive::create(getConfiguredDeviceNumber()-8, full_path.c_str()))!=nullptr )
                        {
                            Debug_printv("Created VDrive for URL %s. Loading directory.", full_path.c_str());
                            delete f;
                            // no status follows here to end the activity
                            m_display->idle();
                            return m_vdrive->openFile(channel, "$");
                        }

                        // Clear first so a reason left by an earlier request
                        // can't be attached to this failure.
                        http_clear_tls_error();
                        // A REL channel reads and writes whatever the OPEN said,
                        // so ,L opens read-write from the start - unless the
                        // media cannot be written, where it opens read-only and
                        // a write answers 26, as on a write-protected disk.
                        const bool rel_rw = req.type == DosFileType::Rel && f->isWritable;
                        std::shared_ptr<MStream> new_stream = f->getSourceStream(
                            rel_rw ? (std::ios_base::in | std::ios_base::out) : mode);
                        if( rel_rw && (new_stream == nullptr || !new_stream->isOpen()) )
                            new_stream = f->getSourceStream(mode);

                        if( new_stream==nullptr )
                        {
                            Debug_printv("Error: could not get stream for file [%s]", f->url.c_str());
                            if( http_had_tls_error() )
                                setStatusCode(ST_DRIVE_NOT_READY, http_last_tls_status());
                            else
                                setStatusCode(ST_DRIVE_NOT_READY);
                        }
                        // else if( (mode == std::ios_base::in) && new_stream->size()==0 && !is_dir )
                        // {
                        //     Debug_printv("Error: file length is zero [%s]", f->url.c_str());
                        //     //delete new_stream;
                        //     setStatusCode(ST_FILE_NOT_FOUND);
                        // }
                        else if( !new_stream->isOpen() )
                        {
                            Debug_printv("Error: could not open file stream [%s]", f->url.c_str());
                            //delete new_stream;
                            if( http_had_tls_error() )
                                setStatusCode(ST_DRIVE_NOT_READY, http_last_tls_status());
                            else
                                setStatusCode(ST_DRIVE_NOT_READY);
                        }
                        else if( new_stream->relRecordLength() != 0 || req.type == DosFileType::Rel )
                        {
                            openExistingRel(channel, f, new_stream, req.record_length);
                        }
                        else
                        {
                            Debug_printv("Stream created for file [%s] pathInStream[%s]", f->url.c_str(), f->pathInStream.c_str());
                            new_stream->setUtf8Mode(m_utf8Mode);
                            // new_stream will be deleted in iecChannelHandlerFile destructor
                            m_channels[channel] = new iecChannelHandlerFile(this, new_stream, is_dir ? 0x0801 : -1); // 0x0801 = overrides load address to start of basic for C64
                            // A file created in a disk image takes the type the OPEN
                            // named; with none, PRG on the LOAD/SAVE channels and
                            // SEQ on a data channel, as the 1541 ROM does.
                            if( mode & std::ios_base::out )
                            {
                                uint8_t cbm_type = channel < 2 ? 2 : 1;
                                switch( req.type )
                                {
                                    case DosFileType::Prg: cbm_type = 2; break;
                                    case DosFileType::Seq: cbm_type = 1; break;
                                    case DosFileType::Usr: cbm_type = 3; break;
                                    case DosFileType::Del: cbm_type = 0; break;
                                    default: break;
                                }
                                new_stream->setWriteFileType(cbm_type);
                            }
                            // fullUrl(), not url: for a file inside a container url
                            // names the CONTAINER, and the entry is in pathInStream.
                            m_channels[channel]->setName(f->fullUrl());
                            m_numOpenChannels++;
                            setStatusCode(ST_OK);
#if defined(IEC_SUPPORT_SECTOROPS) && defined(IEC_IMPL_SOFTLOAD)
                            if( mode == std::ios_base::in && !new_stream->startBlock(m_lastFileTrack, m_lastFileSector) )
                                m_lastFileTrack = 0;
#endif

                            // N0SD0S IFFL disks keep every packed file in the
                            // container the intro opened by name. Remember that
                            // name so the file-read loader can serve file N
                            // from it when NN.GA is absent.
                            if( !is_dir && cname!=nullptr && cname[0]!='$' && cname[0]!='#' && cname[0]!='*' )
                            {
                                size_t n = strlen(cname);
                                bool ga = n>=5 && (cname[n-1]=='*' ? n>=6 : true);
                                if( ga )
                                {
                                    const char *p = cname[n-1]=='*' ? cname+n-4 : cname+n-3;
                                    ga = (p[0]=='.' && (p[1]=='G' || p[1]=='g') && (p[2]=='A' || p[2]=='a'));
                                }
                                if( !ga )
                                    m_n0sd0sContainer = cname;
                            }

                            Debug_printv("isDir[%d] isRandomAccess[%d] isBrowsable[%d]", is_dir, new_stream->isRandomAccess(), new_stream->isBrowsable());
                            if ( f->type == MFILE_OTHER )
                            {
                                // QR://, HASH://, retropixels://, etc. are file-like
                                // resources, not locations — opening (or writing) one
                                // acts on it in place; never move the current directory.
                                Debug_printv( ANSI_MAGENTA_BOLD_HIGH_INTENSITY "MFILE_OTHER, leaving cwd unchanged [%s]", f->url.c_str() );
                            }
                            else if ( new_stream->isRandomAccess() || new_stream->isBrowsable() )
                            {
                                // This was a directory.  Set m_cwd to the directory
                                Debug_printv( ANSI_MAGENTA_BOLD_HIGH_INTENSITY "dir url[%s]", f->url.c_str() );
                                //m_cwd.reset(MFSOwner::File(f->url));
                                set_cwd(f->url, true);
                            }
                            else if (wasDirListing && f->url == m_cwd->url)
                            {
                                // A plain "$" listing degenerated into re-opening the file m_cwd
                                // already points at (cwd is parked directly on a file, not a
                                // directory) — just a look, not a navigation, so leave cwd alone.
                                Debug_printv( ANSI_MAGENTA_BOLD_HIGH_INTENSITY "dir listing on file, not changing cwd [%s]", f->url.c_str() );
                            }
                            else
                            {
                                // This was a file.  Set m_cwd to the directory containing it.
                                // If the file is inside a container (D64/D81/DNP etc.), pathInStream
                                // is non-empty and f->url is the container — stay there.
                                // Otherwise f->base() gives the parent directory on the filesystem.
                                if (f->pathInStream.size()) {
                                    Debug_printv( ANSI_MAGENTA_BOLD_HIGH_INTENSITY "file in container, staying at [%s]", f->url.c_str() );
                                    set_cwd(f->url, true);
                                } else {
                                    Debug_printv( ANSI_MAGENTA_BOLD_HIGH_INTENSITY "file base[%s]", f->base().c_str() );
                                    //m_cwd.reset(MFSOwner::File(f->base()));
                                    set_cwd(f->base(), true);
                                }
                            }

                            // {
                            //     // Debug_printv( "url[%s] pathInStream[%s]", f->url.c_str(), f->pathInStream.c_str() );
                            //     // if( new_stream->has_subdirs )
                            //     // {
                            //     //     Filesystem supports sub directories => set m_cwd to parent directory of file
                            //     //     Debug_printv( ANSI_MAGENTA_BOLD_HIGH_INTENSITY "Subdir Change Directory Here! stream[%s] > f[%s]", new_stream->url.c_str(), f->url.c_str() );
                            //     //     m_cwd.reset(MFSOwner::File(f->url));
                            //     // }
                            //     // else
                            //     // {
                            //     //     Handles media files that may have '/' as part of the filename
                            //     //     f = MFSOwner::File( new_stream->url );
                            //     //     Debug_printv( ANSI_MAGENTA_BOLD_HIGH_INTENSITY "Change Directory Here! stream[%s] > f[%s]", new_stream->url.c_str(), f->url.c_str() );
                            //     //     m_cwd.reset(MFSOwner::File(f->sourceFile));
                            //     // }
                            // }
                        }

                        if ( m_statusCode != ST_OK && m_statusCode != ST_DRIVE_NOT_READY && f->type != MFILE_OTHER )
                        {
                            // set_cwd() answers 00 when it moves (or is already
                            // there); the open's own error is what the C64 must read.
                            uint8_t err = m_statusCode, trk = m_statusTrk, sec = m_statusSec;
                            if (f->pathInStream.size()) {
                                Debug_printv( ANSI_MAGENTA_BOLD_HIGH_INTENSITY "file in container, staying at [%s]", f->url.c_str() );
                                set_cwd(f->url);
                            } else {
                                Debug_printv( ANSI_MAGENTA_BOLD_HIGH_INTENSITY "Change Directory Here! url[%s] > base[%s]", f->url.c_str(), f->base().c_str() );
                                set_cwd(f->base());
                            }
                            setStatusCode(err, trk, sec);
                        }
                        if ( f->type != MFILE_OTHER )
                            mlConfig.save();
                    }

#ifdef DEBUG
                    Debug_printv( ANSI_MAGENTA_BOLD_HIGH_INTENSITY "m_cwd[%s]", m_cwd==nullptr ? "NULL" : m_cwd->url.c_str());
                    m_cwd->dump();
#endif
                }
                
                delete f;
            }
        }

        return m_channels[channel]!=NULL;
    }
}


// The channel for a REL file. Stores the stream on the channel; status OK.
bool iecDrive::openRelChannel(uint8_t channel, std::shared_ptr<RELMStream> rel, const std::string &name)
{
    m_channels[channel] = new iecChannelHandlerRel(this, rel);
    m_channels[channel]->setName(name);
    m_numOpenChannels++;
    setStatusCode(ST_OK);
    Debug_printv("REL channel[%d] [%s] record length[%d] records[%lu]", channel, name.c_str(),
                 rel->recordLength(), (unsigned long) rel->recordCount());
    return true;
}


// An existing file, opened. vdrive-iec.c:701-719 and vdrive_rel_open: ,L on a
// REL file must name its record length or none (50 otherwise); a file that is
// not REL is 62 for a bare ,L, as VICE's typed directory lookup misses it.
// With a length VICE would make a second entry of the same name; createRel()
// refuses duplicates, so this answers 64 FILE TYPE MISMATCH as a 1541 does.
bool iecDrive::openExistingRel(uint8_t channel, MFile *f, std::shared_ptr<MStream> stream, uint8_t record_length)
{
    uint8_t len = stream->relRecordLength();
    if( len == 0 )
    {
        setStatusCode(record_length ? ST_FILE_TYPE_MISMATCH : ST_FILE_NOT_FOUND);
        return false;
    }
    if( record_length != 0 && record_length != len )
    {
        setStatusCode(ST_RECORD_MISSING);
        return false;
    }

    // Opened for reading only (no ,L): the records are written in place too,
    // and the storage refuses writes on a stream that is not read-write. Where
    // the media cannot be written the read-only stream is kept: the file still
    // opens and reads, and a write answers 26 WRITE PROTECT ON, as VICE does.
    if( !(stream->mode & std::ios_base::out) && f->isWritable )
    {
        auto rw = f->getSourceStream(std::ios_base::in | std::ios_base::out);
        if( rw != nullptr && rw->isOpen() && rw->relRecordLength() == len )
            stream = rw;
    }

    // The storage pins this per-open stream, never the ImageBroker's.
    auto storage = stream->relStorage();
    if( storage == nullptr )
    {
        setStatusCode(ST_DRIVE_NOT_READY);
        return false;
    }
    auto rel = std::make_shared<RELMStream>(std::move(storage), len);
    return openRelChannel(channel, rel, f->fullUrl());
}


// The OPEN named nothing that exists. On a plain filesystem a REL file is a
// .r00 under relHostFilename(); ,L with a record length creates one (in an
// image, an entry; on a plain filesystem, the .r00). Sets the status: 62 when
// there is nothing to open, as before.
bool iecDrive::openMissingRel(uint8_t channel, MFile *f, bool as_rel, uint8_t record_length, MFile *header_match)
{
    // VDrive owns images while it is active; leave those to it.
    bool in_image = !f->pathInStream.empty();
    if( Meatloaf.use_vdrive && in_image )
    {
        setStatusCode(ST_FILE_NOT_FOUND);
        return false;
    }

    std::unique_ptr<MFile> host;
    if( !in_image )
    {
        // base() of a file at the root is "//", so strip every trailing
        // slash: one left over makes "//name.r00", which the flash VFS
        // cannot open.
        std::string dir = f->base();
        while( !dir.empty() && dir.back() == '/' )
            dir.pop_back();
        if( header_match != nullptr )
            host.reset(header_match);   // found by its P00 header name
        else
            host.reset(MFSOwner::File(dir + "/" + relHostFilename(f->name)));
        // A .r00 must really be on disk. MFile::exists() falls back to
        // its source file, and for a file at the root that source is "/"
        // itself, so a .r00 that is not there read as present (and the
        // create then answered 64). The raw-bytes resolver has no source.
        // For the same reason the .r00's bytes are reached through that raw
        // file: P00MFile reads, writes and creates through its source file,
        // which at the root is the directory.
        // Network hosts too: there MFile::exists() answers the always-true
        // _exists of the container class, so a missing .r00 read as present
        // and the create answered 64.
        bool host_exists = false;
        if( host != nullptr )
        {
            MFile *raw = MFSOwner::File(host->url, true);
            if( raw != nullptr )
            {
                host_exists = raw->exists();
                if( header_match == nullptr )
                {
                    delete host->sourceFile;
                    host->sourceFile = raw;
                }
                else
                    delete raw;
            }
        }
        if( host_exists )
        {
            // read-write where the media allows; read-only otherwise, and a
            // write then answers 26. The attempt decides, not isWritable: a
            // network file (SMB) never sets that flag but can be written.
            std::shared_ptr<MStream> stream =
                host->getSourceStream(std::ios_base::in | std::ios_base::out);
            if( stream == nullptr || !stream->isOpen() )
                stream = host->getSourceStream(std::ios_base::in);
            if( stream == nullptr || !stream->isOpen() )
            {
                setStatusCode(ST_DRIVE_NOT_READY);
                return false;
            }
            return openExistingRel(channel, host.get(), stream, as_rel ? record_length : 0);
        }
    }

    // vdrive_rel_open: no file and no record length is 62.
    if( !as_rel || record_length == 0 )
    {
        setStatusCode(ST_FILE_NOT_FOUND);
        return false;
    }

    std::shared_ptr<MStream> created = f->createRelStream(record_length);
    MFile *made = f;
    if( created == nullptr && host != nullptr )
    {
        created = host->createRelStream(record_length);
        made = host.get();
    }
    if( created == nullptr )
    {
        // vdrive_rel_open / vdrive_rel_open_new: read-only media, else no room
        setStatusCode(f->isWritable ? ST_DISK_FULL : ST_WRITE_PROTECT_ON);
        return false;
    }
    // createRelStream() always answers with a RELMStream
    return openRelChannel(channel, std::static_pointer_cast<RELMStream>(created), made->fullUrl());
}


void iecDrive::close(uint8_t channel)
{
    //Debug_printv("iecDrive::close(#%d, %d)", m_devnr, channel);

//#ifdef USE_VDRIVE
    if( Meatloaf.use_vdrive &&  m_vdrive!=nullptr )
    {
        double seconds = (esp_timer_get_time()-m_timeStart) / 1000000.0;
        m_vdrive->closeFile(channel);
        Debug_printv("File closed on VDrive");
        double cps = m_byteCount / seconds;
        Debug_printv("Transferred %lu bytes in %0.2f seconds @ %0.2f B/s", m_byteCount, seconds, cps);
    }
    else 
//#endif
    if( m_channels[channel] != nullptr )
    {
        delete m_channels[channel];
        m_channels[channel] = nullptr;
        if( m_numOpenChannels>0 ) m_numOpenChannels--;
        //Debug_printv("Channel %d closed.", channel);
        ImageBroker::validate();
#ifdef DEBUG
        ImageBroker::dump();
        SessionBroker::dump();
        Debug_printv( ANSI_MAGENTA_BOLD_HIGH_INTENSITY "id[%d] cwd[%s]", m_devnr, m_cwd==nullptr ? "NULL" : m_cwd->url.c_str());
        m_cwd->dump();
        Debug_memory();
#endif
    }
}


uint8_t iecDrive::write(uint8_t channel, uint8_t *data, uint8_t dataLen, bool eoi)
{
#ifdef MEATLOAF_CARD_DETECT_HOTPLUG
    if (synchronizeSdMedia())
    {
        setStatusCode(ST_DRIVE_NOT_READY);
        return 0;
    }
#endif

    if ( m_writeProtected )
    {
        setStatusCode(ST_WRITE_PROTECT_ON);
        return 0;
    }

//#ifdef USE_VDRIVE
    if( Meatloaf.use_vdrive && m_vdrive!=nullptr )
    {
        size_t n = dataLen;
        if( !m_vdrive->write(channel, data, &n) )
            setStatusCode(ST_VDRIVE);
        else if( eoi )
            m_vdrive->endOfWrite(channel);

        if( (m_byteCount+n)/256 > m_byteCount/256 ) { Serial.printf("."); fflush(stdout); }
        m_byteCount += n;

        return n;
    }
    else
//#endif
    {
      iecChannelHandler *handler = m_channels[channel];
        if( handler==nullptr )
        {
            if( m_statusCode==ST_OK ) setStatusCode(ST_FILE_NOT_OPEN);
            return 0;
        }
        else
        {
            uint8_t n = handler->write(data, dataLen);
            // The last byte of a PRINT# carries EOI: that ends a REL record.
            if( eoi )
                handler->endOfWrite();
            // A read/write stream (full-mode network, cast://) answers a write
            // with fresh data, but IECFileDevice has already read up to two bytes
            // AHEAD of the old reply; left alone they head the next INPUT#.
            // REL and direct-access channels manage their own position.
            if( n > 0 && handler->relStream()==nullptr && handler->blockChannel()==nullptr )
            {
                std::shared_ptr<MStream> s = handler->getStream();
                const std::ios_base::openmode rw = std::ios_base::in | std::ios_base::out;
                if( s != nullptr && (s->mode & rw) == rw && s->discardsReadAheadOnWrite() )
                    clearReadBuffer(channel);
            }
            return n;
        }
    }
}


uint8_t iecDrive::read(uint8_t channel, uint8_t *data, uint8_t maxDataLen, bool *eoi)
{ 
#ifdef MEATLOAF_CARD_DETECT_HOTPLUG
    if (synchronizeSdMedia())
    {
        setStatusCode(ST_DRIVE_NOT_READY);
        return 0;
    }
#endif

    //Debug_printv("channel[%d] maxDataLen[%d]", channel, maxDataLen);
//#ifdef USE_VDRIVE
    if( Meatloaf.use_vdrive && m_vdrive!=nullptr )
    {
        size_t n = maxDataLen;
        if( !m_vdrive->read(channel, data, &n, eoi) )
            setStatusCode(ST_VDRIVE);

        if( (m_byteCount+n)/256 > m_byteCount/256 ) { Serial.printf("."); fflush(stdout); }
        m_byteCount += n;
    
        return n;
    }
    else
//#endif
    { 
        iecChannelHandler *handler = m_channels[channel];
        if( handler==nullptr )
        {
            Debug_printv("Error: attempt to read from unopened channel[%d]", channel);
            if( m_statusCode==ST_OK ) setStatusCode(ST_FILE_NOT_OPEN);
            return 0;
        }
        else
        {
            uint8_t bytes_read = handler->read(data, maxDataLen);
            // A REL channel ends each record with EOI on its last byte.
            if( bytes_read > 0 && eoi != nullptr && handler->atEOI() )
                *eoi = true;
            if( m_statusCode==ST_FILE_NOT_FOUND)
            {
                // base() is the container's PARENT directory for anything
                // hosted by an image - it knows nothing of pathInStream - so
                // backing out here would eject the drive from the image over a
                // file that was merely absent. C64 OS probes for an optional
                // /TEMPORARY/:UPDATER; that miss used to move the drive to the
                // image's directory on SD and every open after it failed.
                bool inContainer = m_cwd->sourceFile != nullptr &&
                                   !m_cwd->sourceFile->pathInStream.empty();
                if( !inContainer )
                {
                    Debug_printv( ANSI_MAGENTA_BOLD_HIGH_INTENSITY "Subdir Change Directory Here! stream[%s] > base[%s]", m_cwd->url.c_str(), m_cwd->base().c_str());
                    set_cwd(m_cwd->base());
                }
            }

            //Debug_printv("Read %d bytes from channel[%d]", bytes_read, channel);
            return bytes_read;
        }
        
    }
}

// B-P and F-P.
//
//   B-P (within_block)  the pointer into a direct-access channel's buffer,
//                       0-255. It is a BUFFER command, so on any other channel
//                       it answers 70 NO CHANNEL (vdrive_command_block).
//   F-P                 an absolute offset into the file or container. On a
//                       direct-access channel it leaves buffer mode for the
//                       stream view of the whole container (a Meatloaf
//                       extension); U1/B-R put it back.
bool iecDrive::positionChannel(uint32_t chan, uint32_t pos, bool within_block)
{
    if( chan > 15 )
    {
        setStatusCode(ST_SYNTAX_UNKNOWN);
        return false;
    }

    iecChannelHandler *channel = m_channels[chan];
    if( channel == nullptr )
    {
        setStatusCode(ST_FILE_NOT_OPEN);
        return false;
    }

    iecChannelHandlerBlock *block = channel->blockChannel();

    if( within_block )
    {
        if( block == nullptr )
        {
            setStatusCode(ST_NO_CHANNEL);
            return false;
        }

        // the pointer is a byte; a 1541 keeps only the low byte too
        block->setPointer((uint8_t) pos);
        clearReadBuffer(chan);
        setStatusCode(ST_OK);
        return true;
    }

    // A directory channel generates its listing and has no stream.
    auto stream = channel->getStream();
    if( stream == nullptr )
    {
        setStatusCode(ST_SYNTAX_INVALID);
        return false;
    }

    bool ok = block != nullptr ? block->enterStreamMode(pos) : stream->position(pos);
    if( !ok )
    {
        setStatusCode(ST_SYNTAX_UNKNOWN);
        return false;
    }

    channel->repositioned(pos);
    clearReadBuffer(chan);
    setStatusCode(ST_OK);
    return true;
}


// U1/U2 and B-R/B-W: move a block between the disk and a direct-access
// channel's buffer. Like vdrive_command_u1a2b()/vdrive_command_block(), only a
// "#" channel has a buffer, so any other channel answers 70.
//
// The seek also matters beyond the data: some fast loaders expect the drive's
// track/sector registers to be updated by a block command.
bool iecDrive::blockTransfer(uint8_t channel_num, uint8_t track, uint8_t sector,
                             bool for_write, bool cbm)
{
    // m_channels has 16 entries and the parsed channel is a full byte.
    if( channel_num > 15 )
    {
        setStatusCode(ST_NO_CHANNEL);
        return false;
    }

    iecChannelHandler *channel = m_channels[channel_num];
    if( channel == nullptr )
    {
        setStatusCode(ST_FILE_NOT_OPEN);
        return false;
    }

    iecChannelHandlerBlock *block = channel->blockChannel();
    if( block == nullptr )
    {
        setStatusCode(ST_NO_CHANNEL);
        return false;
    }

    auto stream = block->getStream();
    if( for_write && (m_writeProtected || !(stream->mode & std::ios_base::out)) )
    {
        // Protected drive, or opened read-only: OPEN <ch>,8,<sa>,"#,S,W" gets a writable one.
        setStatusCode(ST_WRITE_PROTECT_ON, track, sector);
        return false;
    }

    int32_t offset = stream->sectorByteOffset(track, sector);
    if( offset < 0 )
    {
        setStatusCode(ST_ILLEGAL_TS_COMMAND, track, sector);
        return false;
    }

    uint8_t st = for_write ? block->writeBlock((uint32_t) offset, cbm)
                           : block->readBlock((uint32_t) offset, cbm);

    // IECFileDevice holds up to two bytes read ahead for the bus; they come
    // from the old buffer contents and would be sent as the block's first two
    // bytes -- its track/sector link. The VDrive path clears them too.
    clearReadBuffer(channel_num);

    if( st != ST_OK )
    {
        setStatusCode(st, track, sector);
        return false;
    }

    setStatusCode(ST_OK);
    return true;
}


// may not work in the text-based "execute" function. Note that while commands handled here
// are all text-based, M-R and M-W commands passed on to the VDrive may contain binary data.
void iecDrive::executeData(const uint8_t *data, uint8_t dataLen)
{
    // Commands issued after a swap operate from root, never in the image that
    // belonged to the removed card.
#ifdef MEATLOAF_CARD_DETECT_HOTPLUG
    synchronizeSdMedia();
#endif

    m_display->activity();

    // create regular string from the data we were passed
    std::string command = std::string((const char *) data, dataLen);
    if( command.length()>0 && command.back()==0x0d ) command = command.substr(0, command.length()-1);

    Debug_printv("iecDrive::execute(#%d, \"%s\", %d)", m_devnr, getCStringLog(command), dataLen);

    // set status code to OK, failing commands below will set it to the appropriate error code
    IECFileDevice::clearStatus();
    setStatusCode(ST_OK);
    if ( dataLen == 0 )
        return;

    // Activate/Deactivate VDrive mode
    if( command=="VD+" || command=="VD-" )
    {
        Meatloaf.use_vdrive = (command[2]=='+');
        Serial.printf("VDrive %sctivated!\r\n", Meatloaf.use_vdrive ? "A" : "Dea");
        return;
    }

//#ifdef USE_VDRIVE
    // check whether we are currently operating in "virtual drive" mode
    if( Meatloaf.use_vdrive && m_vdrive!=nullptr && !isUtf8Command(command) && !isBurstCommand(data, dataLen) )
    {
        if( (command=="CD_" || command=="CD:_" || command=="CD.." || command=="CD:.." || command=="CD^" || command=="CD:^") || 
            (mstr::startsWith(command, "CD:") && (mstr::contains(command, "ML:") || mstr::contains(command, "://"))) )
        {
            // exit out of virtual drive
            Debug_printv("Closing VDrive");
            delete m_vdrive;
            m_vdrive = NULL;

            // if we're just going up one directory then we're done, otherwise continue
            if( command=="CD_" || command=="CD:_" || command=="CD.." || command=="CD:.." )
                return;
        }
        else if( m_vdrive->isCmdImage() && command.compare(0, 4, "GEOS")==0 &&
                 (command.size()==4 || (command.size()==5 && command[4]=='\0')) )
        {
            // CMD's resident GEOS turbo (see CmdHdDos::cmdGeos): VICE's DOS
            // does not know the command, and the session reads its blocks
            // through m_vdrive anyway
            setStatusCode(dosArmResidentFastLoader(IEC_FLV_GEOS_S23_1581, IEC_FLRX_GEOS_CMDHD) ? ST_OK : ST_SYNTAX_INVALID);
            return;
        }
        else
        {
            // execute command within virtual drive
            if( m_vdrive->execute((const char *) data, dataLen)==0 )
            {
                setStatusCode(ST_VDRIVE);
            }
            
            // when executing commands that read data into a buffer or reposition
            // the pointer we need to clear our read buffer of the channel for which
            // this command is issued, otherwise remaining characters in the buffer 
            // will be prefixed to the data from the new record or buffer location
            if( data[0]=='P' && dataLen>=2 )
                clearReadBuffer(data[1] & 0x0f);
            else if( memcmp(data, "U1", 2)==0 || memcmp(data, "B-P", 3)==0 || memcmp(data, "B-R", 3)==0 )
                {
                int i = data[0]=='U' ? 2 : 3;
                while( i<dataLen && !isdigit(data[i]) ) i++;
                if( i<dataLen )
                    {
                    uint8_t channel = data[i]-'0';
                    if( i+1<dataLen && isdigit(data[i+1]) )
                        channel = 10*channel + (data[i+1]-'0');

                    clearReadBuffer(channel);
                    }
                }
            
            return;
        }
    }
//#endif

    // Everything from here on is the DOS: CBM 2.6, SD2IEC and Meatloaf commands.
    applyResetCwd();
    ensureDos();
    if ( m_dos == nullptr )
        return;
    m_dos->execute(command, data, dataLen);

    // With VDrive on, a status read answers VICE's status, not that of a
    // command VICE never saw. A filled status buffer goes first.
    if ( m_vdrive != nullptr && isBurstCommand(data, dataLen) )
    {
        char status[64];
        getStatus(status, sizeof(status));
        setStatus(status, strlen(status));
    }
}


void iecDrive::setStatusCode(uint8_t code, const std::string &msg)
{
    setStatusCode(code);
    m_statusMessage = msg;   // set after: the call above clears it
}


void iecDrive::setStatusCode(uint8_t code, uint8_t trk, uint8_t sec)
{
    //Debug_printv("code[%d]", code);
    m_statusCode = code;
    m_statusTrk  = trk;
    m_statusSec  = sec;
    m_statusMessage.clear();

    // clear current status buffer to force a call to getStatus()
    clearStatus();

    m_display->status(code);

    char statusMsg[64];
    getStatus(statusMsg, sizeof(statusMsg));
    notify_activity(activitySource(), "status", statusMsg);
    Debug_printv("status: %s", getCStringLog(std::string(statusMsg)));
}


std::string iecDrive::consoleExecDos(const std::string &command, bool *isError)
{
    // executeData() is virtual: for device 30 this reaches iecMeatloaf, which
    // answers FujiNet commands by filling the status buffer directly.
    executeData((const uint8_t *) command.data(), (uint8_t) std::min<size_t>(command.size(), 255));

    return consoleStatus(isError);
}


std::string iecDrive::consoleStatus(bool *isError)
{
    // Sample the error state before consuming the status - getStatusData()
    // resets the code to OK, just as a channel-15 read does.
    if (isError != nullptr)
        *isError = hasError();

    // Read the status the way the bus master would: a reply already pushed
    // into the status buffer wins (iecMeatloaf answers FujiNet commands with
    // setStatus()), and only an empty buffer falls through to getStatusData().
    char buffer[IECFILEDEVICE_STATUS_BUFFER_SIZE];
    std::string status;
    uint8_t len = peekStatus(buffer, sizeof(buffer));
    if( len > 0 )
    {
        status.assign(buffer, len);
        clearStatus();   // consume it, as a channel-15 read would
    }
    else
    {
        bool eoi = false;
        len = getStatusData(buffer, sizeof(buffer), &eoi);
        status.assign(buffer, len);
    }

    while (!status.empty() && (status.back() == '\r' || status.back() == '\n'))
        status.pop_back();

    return status;
}


std::vector<iecDrive::ChannelInfo> iecDrive::consoleChannels()
{
    std::vector<ChannelInfo> open_channels;

    // VDrive keeps its own channel table and offers no per-channel query, so
    // there is nothing to walk in that mode.  The caller compares the row
    // count against getNumOpenChannels() so the gap is visible rather than
    // silently reported as "no channels open".
    if( Meatloaf.use_vdrive && m_vdrive!=nullptr )
        return open_channels;

    for(uint8_t channel = 0; channel <= 15; channel++)
    {
        iecChannelHandler *handler = m_channels[channel];
        if( handler==nullptr ) continue;

        ChannelInfo info;
        info.channel    = channel;
        info.name       = handler->name();
        info.has_stream = false;
        info.size       = 0;
        // Where the READER is, not where the stream is -- see
        // iecChannelHandler::position(). A directory channel has a real
        // position too, even though it has no stream to give a size.
        info.position   = handler->position();

        // A directory channel generates its listing rather than reading one,
        // so it has no stream and no size to report.
        auto stream = handler->getStream();
        if( stream != nullptr )
        {
            info.has_stream = true;
            info.size       = stream->size();
        }

        // A direct-access channel in buffer mode: report the buffer's length
        // and the pointer within it, which is what B-P speaks.
        iecChannelHandlerBlock *block = handler->blockChannel();
        if( block != nullptr && block->inBufferMode() )
        {
            info.has_stream = true;
            info.size       = block->length();
            info.position   = block->pointer();
        }

        open_channels.push_back(info);
    }

    return open_channels;
}


bool iecDrive::consoleOpen(uint8_t channel, const std::string &name)
{
    // open() is virtual, so device 30 reaches iecMeatloaf's override.  The
    // length is a uint8_t on the bus too, so a longer name is not a case the
    // drive could ever see from a C64.
    return open(channel, name.c_str(), (uint8_t) std::min<size_t>(name.size(), 255));
}


uint8_t iecDrive::consoleRead(uint8_t channel, uint8_t *buffer, uint8_t bufferSize, bool *eoi)
{
    // A file channel ends with a return of 0; a REL channel (and VDrive) ends
    // each record with EOI on its last byte instead, reported through *eoi.
    bool local = false;
    if( eoi == nullptr ) eoi = &local;
    *eoi = false;
    return read(channel, buffer, bufferSize, eoi);
}


uint8_t iecDrive::consoleWrite(uint8_t channel, const uint8_t *buffer, uint8_t bufferSize, bool eoi)
{
    // write() takes a non-const pointer because the bus handler hands it its
    // own receive buffer; nothing in the path modifies it.
    return write(channel, const_cast<uint8_t *>(buffer), bufferSize, eoi);
}


void iecDrive::consoleClose(uint8_t channel)
{
    // close() is a no-op for a channel that is not open, on both the VDrive
    // and the MStream path, so the console's "close everything" can simply
    // sweep 0-15 rather than needing a per-channel query VDrive does not have.
    close(channel);
}


bool iecDrive::hasError()
{
    return (m_statusCode>=20) && (m_statusCode!=ST_DOSVERSION);
}


bool iecDrive::hasMemExeError()
{
    return (m_statusCode==ST_VDRIVE) && (m_vdrive!=NULL) && (m_vdrive->getStatusCode()==99);
}


uint8_t iecDrive::getNumOpenChannels() 
{ 
//#ifdef USE_VDRIVE
    if ( Meatloaf.use_vdrive )
        return m_vdrive!=nullptr ? m_vdrive->getNumOpenChannels() : m_numOpenChannels;
//#else
    return m_numOpenChannels;
//#endif
}


uint8_t iecDrive::getStatusData(char *buffer, uint8_t bufferSize, bool *eoi)
{ 
    uint8_t res;
    Debug_printv("iecDrive::getStatus(#%d)", m_devnr);

    // if we have an active VDrive then just return its status
    if( m_vdrive!=NULL && m_statusMessage.empty() )
        {
        m_statusCode = ST_OK;
        res = m_vdrive->getStatusBuffer(buffer, bufferSize, eoi);
        }
    else
        {
        // IECFileDevice::getStatusData will in turn call iecDrive::getStatus()
        getStatus(buffer, bufferSize);
        res = strlen(buffer);
        *eoi = true;
        }

    m_statusCode = ST_OK;
    m_statusTrk  = 0;
    m_statusSec  = 0;
    
    m_display->status(ST_OK);

    Debug_printv("status: %s", getCStringLog(std::string(buffer, res)));
    return res;
}


void iecDrive::getStatus(char *buffer, uint8_t bufferSize)
{
    // A caller-supplied message wins - it carries detail the numeric code
    // cannot.  See setStatusCode(code, msg).
    if( !m_statusMessage.empty() )
    {
        snprintf(buffer, bufferSize, "%02d,%s,%02d,%02d\r",
                 m_statusCode, m_statusMessage.c_str(), m_statusTrk, m_statusSec);
        return;
    }

    const char *msg = NULL;
    std::string dosVersionMsg;  // must outlive the switch below - msg points into it
    switch( m_statusCode )
    {
        case ST_OK                  : msg = " OK"; break;
        case ST_SCRATCHED           : msg = "FILES SCRATCHED"; break;
        case ST_PARTITION_SELECTED  : msg = "PARTITION SELECTED"; break;
        case ST_PARTITION_ILLEGAL   : msg = "ILLEGAL PARTITION"; break;

        case ST_READ_NO_HEADER      :
        case ST_READ_NO_SYNC        :
        case ST_READ_NO_DATA        :
        case ST_READ_CHECKSUM       :
        case ST_READ_ERROR_GCR      : 
            msg = "READ ERROR"; break;

        case ST_WRITE_VERIFY        : msg = "WRITE ERROR"; break;
        case ST_WRITE_PROTECT_ON    : msg = "WRITE PROTECT"; break;
        // 30 became reachable when CP<n> started distinguishing "not a
        // partition number" from "no such partition"; without a case here it
        // fell through to "UNKNOWN ERROR".
        case ST_SYNTAX_UNKNOWN      : msg = "SYNTAX ERROR"; break;
        case ST_SYNTAX_INVALID      : msg = "INVALID COMMAND"; break;
        case ST_SYNTAX_BAD_NAME     : msg = "INVALID FILENAME"; break;
        case ST_FILE_NOT_FOUND      : msg = "FILE NOT FOUND"; break;
        case ST_FILE_NOT_OPEN       : msg = "FILE NOT OPEN"; break;
        case ST_FILE_EXISTS         : msg = "FILE EXISTS"; break;
        // 66 became reachable when the block commands started validating
        // track/sector; without a case here it printed "UNKNOWN ERROR", the
        // same gap code 30 had.
        case ST_ILLEGAL_TS_COMMAND  : msg = "ILLEGAL TRACK OR SECTOR"; break;
        case ST_LONGVERSION         :   // 09, the sd2iec X? reply
        case ST_DOSVERSION          :
            dosVersionMsg = std::string(PRODUCT_ID " ") + ESP.getFirmwareVersion().c_str();
            //dosVersionMsg = "CBM DOS V2.6 1541";
            msg = dosVersionMsg.c_str();
            break;
        case ST_NO_CHANNEL          : msg = "NO CHANNEL"; break;
        case ST_DIR_ERROR           : msg = "DIR ERROR"; break;
        case ST_DISK_FULL           : msg = "DISK FULL"; break;
        case ST_DRIVE_NOT_READY     : msg = "DRIVE NOT READY"; break;
        case ST_FILE_TYPE_MISMATCH  : msg = "FILE TYPE MISMATCH"; break;
        // The REL codes. Without these 50 printed "UNKNOWN ERROR".
        case ST_RECORD_MISSING      : msg = "RECORD NOT PRESENT"; break;
        case ST_RECORD_OVERFLOW     : msg = "OVERFLOW IN RECORD"; break;
        case ST_FILE_TOO_LARGE      : msg = "FILE TOO LARGE"; break;
        case ST_PERMISSION_DENIED   : msg = "PERMISSION DENIED"; break;
        // Reachable from the block, copy and validate commands.
        case ST_NO_BLOCK            : msg = "NO BLOCK"; break;
        case ST_SYNTAX_LONG_LINE    : msg = "LONG LINE"; break;
        case ST_SYNTAX_NO_NAME      : msg = "NO FILE GIVEN"; break;
        case ST_FILE_NOT_FOUND_39   : msg = "FILE NOT FOUND"; break;
        case ST_WRITE_FILE_OPEN     : msg = "WRITE FILE OPEN"; break;
        case ST_ILLEGAL_TS_LINK     : msg = "ILLEGAL TRACK OR SECTOR"; break;
        case ST_UNKNOWN_DRIVECODE   : msg = "NOT SUPPORTED"; break;
        default                     : msg = "UNKNOWN ERROR"; break;
    }

    snprintf(buffer, bufferSize, "%02d,%s,%02d,%02d\r", m_statusCode, msg, m_statusTrk, m_statusSec);
}


void iecDrive::reset()
{
    Debug_printv("iecDrive::reset(#%d)", m_devnr);
    m_utf8Mode = false;
    setStatusCode(ST_DOSVERSION);

    // A C64-side RESET restores the bus's own end()/sleep state (see
    // IECBusHandler::task()'s RESET handling); do the same for a device put
    // to sleep at runtime via `iec sleep <id>` — restore it to its persisted
    // enabled state (a config-disabled device correctly stays disabled).
    restoreActiveFromConfig();

    // Back to the image's root at the next open/command (applyResetCwd()).
    m_resetCwdPending = true;

    // close all open channels
    for(int i=0; i<16; i++)
        if( m_channels[i]!=nullptr )
        close(i);
    m_numOpenChannels = 0;
    m_memory.reset();
    if( m_fastSerialPaused )
        dosPauseFastSerial(false);

    //#ifdef USE_VDRIVE
    if( m_vdrive!=nullptr ) 
    {
        m_vdrive->closeAllChannels();
        m_vdrive->execute("UJ", 2, false);
    }

    //#endif

    SystemFileDevice::reset();

    // clear all image and session brokers
    ImageBroker::clear();
    SessionBroker::clear();

    m_display->idle();
    Debug_printv("Stop Activity");

    Debug_memory();
}


#ifndef DISABLE_TAPE   // MEATLOAF-GATE
// Path of the ".tap"/".dmp"/".htap" container within 'path', or "" if none
static std::string tape_container_of(const std::string &path)
{
    static const char *exts[] = { ".tap", ".dmp", ".htap" };
    std::string lower = path;
    for (auto &c : lower)
        c = tolower(c);

    for (auto ext : exts)
    {
        size_t elen = strlen(ext);
        size_t p = lower.find(ext);
        while (p != std::string::npos)
        {
            size_t end = p + elen;
            if (end == lower.size() || lower[end] == '/')
                return path.substr(0, end);
            p = lower.find(ext, p + 1);
        }
    }
    return "";
}

// Tape image commands: "T-C <ms|MMM:SS>" sets the tape counter (read
// position by time), "T-I" scans the tape and generates its .idx file
void iecDrive::tapeCommand(std::string command)
{
    std::string container = tape_container_of(m_cwd != nullptr ? m_cwd->url : "");
    if (container.empty())
    {
        Debug_printv("Not on a tape image [%s]", m_cwd != nullptr ? m_cwd->url.c_str() : "");
        setStatusCode(ST_SYNTAX_INVALID);
        return;
    }

    if (command[2] == 'C')
    {
        // Argument after "T-C", optionally separated by ':' or space
        std::string arg = command.substr(3);
        if (!arg.empty() && (arg[0] == ':' || arg[0] == ' '))
            arg = arg.substr(1);
        if ( !m_utf8Mode )
            arg = mstr::toUTF8(arg);
        mstr::trim(arg);

        auto image = ImageBroker::obtain<TAPMStream>("tap", container);
        if (image == nullptr)
        {
            setStatusCode(ST_DRIVE_NOT_READY);
            return;
        }
        setStatusCode(image->setCounter(arg) ? ST_OK : ST_SYNTAX_INVALID);
        return;
    }

    // T-I: build the .idx index file
    std::unique_ptr<MFile> f(MFSOwner::File(container));
    if (f == nullptr)
    {
        setStatusCode(ST_DRIVE_NOT_READY);
        return;
    }
    // tape extensions always resolve to a TAPMFile
    TAPMFile *tf = static_cast<TAPMFile *>(f.get());
    setStatusCode(tf->buildIndex() ? ST_OK : ST_WRITE_VERIFY);
}
#endif // !DISABLE_TAPE

// CMD "CP<n>" - change the selected partition of the mounted image. Works on
// a CMD HD/FD image (DHD, D1M/D2M/D4M) and on an IDE64 CFS image (.hdd); the
// per-format bound on which partitions actually EXIST lives in hdpart::select().
//
// Three failures, three codes. The split is by WHAT FAILED, not by how far out
// of range the number was:
//
//   31 INVALID COMMAND (ST_SYNTAX_INVALID)
//                    - there is no partition table here at all, so CP is not a
//                      command this image understands. Nothing to do with the
//                      number, which is never even looked at.
//   30 SYNTAX ERROR (ST_SYNTAX_UNKNOWN)
//                    - the argument is not a partition number: it did not
//                      parse, or it cannot fit the one-byte partition number a
//                      CBM drive uses (CP256 and up).
//   77 SELECTED PARTITION ILLEGAL
//                    - it IS a well-formed partition number (0-255) but this
//                      image has no such partition. That covers CP0, which is
//                      reserved for "the currently selected partition" and is
//                      therefore never a real one, and every unused number up
//                      to 255 - including 17-255 on a CFS image, whose table
//                      only ever holds 16.
//
// Note ST_SYNTAX_UNKNOWN is 30 and ST_SYNTAX_INVALID is 31 (include/
// cbm_defines.h) - the names do not read in that order, so check the value
// rather than the name when touching this.
void iecDrive::changePartition(int pnum)
{
    hdpart::Target t = hdpart::targetFor(m_cwd != nullptr ? m_cwd->url : "");
    Debug_printv("change partition pnum[%d] container[%s]", pnum, t.container.c_str());

    if (!t)
    {
        setStatusCode(ST_SYNTAX_INVALID);   // 31 - CP means nothing here
        return;
    }

    // Not a partition number: unparseable (the caller's -1 sentinel) or beyond
    // the one-byte range a partition number can occupy.
    if (pnum < 0 || pnum > 255)
    {
        setStatusCode(ST_SYNTAX_UNKNOWN);   // 30 - not a partition number
        return;
    }

    if (hdpart::select(t, pnum))
    {
        // The new partition's root becomes the working directory
        set_cwd(t.container, true);
        setStatusCode(ST_PARTITION_SELECTED, pnum);
    }
    else
    {
        setStatusCode(ST_PARTITION_ILLEGAL, pnum);
    }
}

// Records which DOS the working directory wants. Never swaps it: this runs
// from set_cwd(), which the DOS itself calls (CD, CP), so the swap is left to
// ensureDos() at the next point where no DOS code is on the stack.
void iecDrive::selectDos()
{
    m_dosKind = hdpart::targetFor(m_cwd != nullptr ? m_cwd->url : "").kind;
}

void iecDrive::applyResetCwd()
{
    if ( !m_resetCwdPending )
        return;
    m_resetCwdPending = false;
    if ( m_cwd == nullptr || m_cwd->pathInStream.empty() )
        return;   // not inside a container, or already at its root
    // m_cwd->url is the container itself; set_cwd() would answer "already
    // there" for it, so the move is made directly.
    MFile *root = MFSOwner::File(m_cwd->url);
    if ( root == nullptr )
        return;
    Debug_printv("reset: back to image root [%s]", root->url.c_str());
    m_cwd.reset(root);
    selectDos();
    persistConfig();       // as set_cwd() does: a reboot comes back here too
    notify_activity(activitySource(), "path", m_cwd->url);
}

// The only place m_dos is created or replaced. Called at the top of open() and
// in executeData() before the DOS runs.
void iecDrive::ensureDos()
{
    if ( m_dos != nullptr && m_dos->kind() == m_dosKind )
        return;

    CbmDos *dos = nullptr;
    switch ( m_dosKind )
    {
        case hdpart::Kind::CMD: dos = new (std::nothrow) CmdHdDos(*this); break;
        case hdpart::Kind::CFS: dos = new (std::nothrow) Ide64Dos(*this); break;
        default:                dos = new (std::nothrow) CbmDos(*this);   break;
    }
    if ( dos == nullptr )
    {
        Debug_printv("Error: could not allocate DOS");
        return;   // keep the current one, if any
    }
    m_dos.reset(dos);
}

void iecDrive::dosSetStatus(uint8_t code, uint8_t trk, uint8_t sec) { setStatusCode(code, trk, sec); }
void iecDrive::dosSetStatusMessage(uint8_t code, const std::string &msg) { setStatusCode(code, msg); }
void iecDrive::dosSetStatusData(const char *data, uint8_t len) { SystemFileDevice::setStatus(data, len); }
uint8_t iecDrive::dosStatusCode() { return m_statusCode; }
MFile *iecDrive::dosCwd() { return m_cwd.get(); }
// Inside a container image a single leading '/' is CMD DOS's "descend from
// the current directory" (CD/OS/, CD/OS/SETTINGS/, $/DIR/:* - C64 OS does this
// on every boot); only '//' is the image root and "/" alone is "here".
// MFile::cd() reads a single '/' on a local URL as an absolute host path, and
// mount and reloadConfig resolve from "/" (set_cwd()'s fromRoot) so they get
// that reading wherever the drive is; the CBM meaning is applied at the DOS
// boundary only. A leading ':' or
// space (CD:/OS/) is dropped first, as set_cwd() would.
bool iecDrive::cwdInContainer() const
{
    return m_cwd != nullptr &&
           (!m_cwd->pathInStream.empty() ||
            (m_cwd->sourceFile != nullptr && !m_cwd->sourceFile->pathInStream.empty()));
}

std::string iecDrive::cmdPath(const std::string &raw) const
{
    std::string path = raw;
    if ( !path.empty() && (path[0] == ':' || path[0] == ' ') )
        path.erase(0, 1);
    if ( cwdInContainer() && !path.empty() && path[0] == '/' && (path.size() == 1 || path[1] != '/') )
        path.erase(0, 1);
    return path;
}

// The DOS's CD. Outside an image a C64 still reaches CD/sd/games as a host
// path; inside one, a relative path that is not found falls back to that host
// reading, so CD/sd/games works from inside an image too.
void iecDrive::dosSetCwd(const std::string &raw)
{
    std::string path = cmdPath(raw);
    if ( path.empty() )
    {
        setStatusCode(ST_OK);          // "CD/" - the current directory
        return;
    }
    std::string asked = raw;
    if ( !asked.empty() && (asked[0] == ':' || asked[0] == ' ') )
        asked.erase(0, 1);
    set_cwd(path);
    if ( path != asked && m_statusCode == ST_FILE_NOT_FOUND )
        set_cwd(asked);
}
iecChannelHandler *iecDrive::dosChannel(uint32_t n) { return n < 16 ? m_channels[n] : nullptr; }
void iecDrive::dosClearReadBuffer(uint8_t channel) { clearReadBuffer(channel); }
bool iecDrive::dosPositionChannel(uint32_t ch, uint32_t pos, bool within_block) { return positionChannel(ch, pos, within_block); }
bool iecDrive::dosBlockTransfer(uint8_t ch, uint8_t t, uint8_t s, bool for_write, bool cbm) { return blockTransfer(ch, t, s, for_write, cbm); }
const uint8_t *iecDrive::dosBlockData(uint8_t ch)
{
    if ( ch > 15 || m_channels[ch] == nullptr ) return nullptr;
    iecChannelHandlerBlock *block = m_channels[ch]->blockChannel();
    return block ? block->blockData() : nullptr;
}
void iecDrive::dosChangePartition(int pnum) { changePartition(pnum); }
#ifndef DISABLE_TAPE   // MEATLOAF-GATE
void iecDrive::dosTapeCommand(const std::string &command) { tapeCommand(command); }
#else
void iecDrive::dosTapeCommand(const std::string &command) { (void) command; }
#endif
driveMemory &iecDrive::dosMemory() { return m_memory; }

bool iecDrive::n0sd0sFileOffset(uint8_t file, uint32_t &offset)
{
    uint8_t first = 0, lo = 0, hi = 0, sec = 0;
    if( m_memory.read(0x0400, &first, 1)!=1 || first!=0 )
        return false;
    if( m_memory.read(0x0400+file, &lo, 1)!=1
        || m_memory.read(0x0480+file, &hi, 1)!=1
        || m_memory.read(0x0780+file, &sec, 1)!=1 )
        return false;
    offset = ((uint32_t)hi<<16) | ((uint32_t)lo<<8) | sec;
    return file==0 || offset>0;
}
bool iecDrive::dosEnableFastLoader(uint8_t family, bool enable)
{
#ifdef IEC_FP_FAST_SERIAL
    if( family==IEC_FP_FAST_SERIAL )
        m_fastSerialPaused = false;     // ES+ and ES- replace U0>B0
#endif
    return enableFastLoader(family, enable);
}
bool iecDrive::dosPauseFastSerial(bool pause)
{
#ifdef IEC_FP_FAST_SERIAL
    if( pause )
    {
        if( isFastLoaderEnabled(IEC_FP_FAST_SERIAL) )
        {
            m_fastSerialPaused = true;
            enableFastLoader(IEC_FP_FAST_SERIAL, false);
        }
        return true;
    }
    if( m_fastSerialPaused )
    {
        m_fastSerialPaused = false;
        enableFastLoader(IEC_FP_FAST_SERIAL, true);
    }
    return isFastLoaderEnabled(IEC_FP_FAST_SERIAL);
#else
    return pause;
#endif
}
bool iecDrive::dosArmResidentFastLoader(uint8_t variant, uint8_t rxtx)
{
    bool armed = armResidentFastLoader(variant, rxtx);
    Debug_printv("resident fast loader %s: %s", armed ? "armed" : "unavailable (not built or disabled)", iecFastLoadName(variant));
    return armed;
}
// A DOS command reset (I, UJ, U<shift-J>) is not a bus RESET: the drive stays
// where it is. Only a bus RESET returns it to the image root.
void iecDrive::dosReset() { reset(); m_resetCwdPending = false; }
uint8_t iecDrive::dosDeviceNumber() { return m_devnr; }
bool iecDrive::dosChangeDeviceNumber(uint8_t devnr) { return IEC.changeDeviceNumber(this, devnr); }
bool iecDrive::dosWriteProtected() { return m_writeProtected; }
void iecDrive::dosSetWriteProtected(bool enable) { m_writeProtected = enable; }

void iecDrive::dosSleepDevice(uint8_t devnr)
{
    if (devnr == 0 || devnr == m_devnr)
    {
        setActive(false);
        return;
    }
    IECDevice *dev = IEC.findDevice(devnr, true);
    if (dev != nullptr)
        dev->setActive(false);
}

void iecDrive::dosWakeDevice(uint8_t devnr)
{
    if (devnr == 0 || devnr == m_devnr)
    {
        setActive(true);
        return;
    }
    IECDevice *dev = IEC.findDevice(devnr, true);
    if (dev != nullptr)
        dev->setActive(true);
}

bool iecDrive::dosUseVDrive() { return Meatloaf.use_vdrive; }
bool iecDrive::dosCreateDiskImage(const std::string &url, const std::string &diskname) { return VDrive::createDiskImage(url.c_str(), NULL, diskname.c_str(), false); }
bool iecDrive::dosUtf8Mode() const { return m_utf8Mode; }
void iecDrive::dosSetUtf8Mode(bool enable) { m_utf8Mode = enable; }

void iecDrive::set_cwd(std::string path, bool verified, bool fromRoot)
{
#ifdef MEATLOAF_CARD_DETECT_HOTPLUG
    synchronizeSdMedia();
#endif

    // Any move of the working directory supersedes a pending reset-to-root
    // (a console cd between a RESET and the next open must stand).
    m_resetCwdPending = false;

    // Isolate path
    if ( mstr::startsWith(path, ":") || mstr::startsWith(path, " ") )
        path = mstr::drop(path, 1);

    if ( !path.size() )
        path = "/";

    Debug_printv("path[%s]", path.c_str());

    if (m_cwd == nullptr) {
        Debug_printv("m_cwd is null, resetting to root");
        m_cwd.reset(MFSOwner::File("/", true));
    }

    std::string old_url = m_cwd->url;

    Debug_printv( ANSI_MAGENTA_BOLD_HIGH_INTENSITY "Changing directory to [%s][%s]", m_cwd ? m_cwd->url.c_str() : "<null>", path.c_str());
    if ( m_cwd->url == path)
    {
        // Re-selecting the same path is still an explicit request to look at
        // the medium again (a file replaced on the SD card, for example).
#ifdef IEC_SUPPORT_SECTOROPS
        releaseSectorStream();
#endif
        Debug_printv("Already in directory [%s]", path.c_str());
        setStatusCode(ST_OK);
        return;
    }

    // When verified=true, the caller already checked that the path is valid.
    // Skip expensive verification (isDirectory, exists, getSourceStream) that
    // creates redundant HTTP connections for network URLs.
    if (verified) {
        MFile *n = MFSOwner::File(path);
        if (n != nullptr) {
            m_cwd.reset(n);
            selectDos();
            setStatusCode(ST_OK);
#ifdef IEC_SUPPORT_SECTOROPS
            // Announce the new medium only now that the working directory
            // points at it: a loader waiting for a disk swap must read the new
            // image, never the one that was mounted when the change began.
            releaseSectorStream();
#endif
            persistConfig();
            notify_activity(activitySource(), "path", m_cwd->url);
        } else {
            setStatusCode(ST_FILE_NOT_FOUND);
        }
        return;
    }

    std::unique_ptr<MFile> root(fromRoot ? MFSOwner::File("/", true) : nullptr);
    MFile *from = fromRoot ? root.get() : m_cwd.get();
    MFile *n = from ? from->cd( path ) : nullptr;
    bool mediumChanged = false;
    if( n != nullptr )
    {
        // bug in HTTPMFile: must call isDirectory() before getSourceStream(), otherwise
        // getSourceStream() call will hang for several seconds for HTTP files
        bool isDirectory = n->isDirectory();

        // Only create a stream for non-directory files (needed for VDrive check).
        // For directories, isDirectory alone is sufficient for the conditions below,
        // and creating a stream is expensive (extracts data from archives, etc.)
        bool haveStream = false;
        if ( !isDirectory && n->exists() ) {
            std::shared_ptr<MStream> s = n->getSourceStream();
            haveStream = (s != nullptr);
        }

        Debug_printv("url[%s] isDirectory[%i] haveStream[%i]", n->url.c_str(), isDirectory, haveStream);

//#ifdef USE_VDRIVE
        if( Meatloaf.use_vdrive )
        {
            // Build the full path for VDrive: for entries inside containers (e.g. a D81 inside a
            // ZIP), n->url is the container URL and n->pathInStream is the entry path.
            // VDrive uses MFSOwner::File() internally, so the combined URL resolves correctly.
            std::string vdrive_url = n->url;
            if (!n->pathInStream.empty()) {
                vdrive_url += '/'; vdrive_url += n->pathInStream;
            }

            if( n->exists() && !isDirectory && haveStream &&
                (m_vdrive=VDrive::create(getConfiguredDeviceNumber()-8, vdrive_url.c_str()))!=nullptr )
            {
                // we were able to creata a VDrive => this is a valid disk image
                Debug_printv("Created VDrive for URL %s", vdrive_url.c_str());
                setStatusCode(ST_OK);
                releaseSectorStream();
                delete n;
            }
            else if( n->exists() && (isDirectory || haveStream) )
            {
                m_cwd.reset( n );
                mediumChanged = true;
                setStatusCode(ST_OK);
            }
            else
            {
                Debug_printv("Could not create VDrive for URL %s", n->url.c_str());
                setStatusCode(ST_FILE_NOT_FOUND);
                delete n;
            }
        }
        else if( n->exists() && (isDirectory || haveStream) )
        {
            m_cwd.reset( n );
            mediumChanged = true;
            setStatusCode(ST_OK);
        }
        else
        {
            Debug_printv("invalid directory");
            setStatusCode(ST_FILE_NOT_FOUND);
            delete n;
        }
    }
    else
        setStatusCode(ST_SYNTAX_INVALID);

#ifdef IEC_SUPPORT_SECTOROPS
    // A loader waiting for a disk swap wakes on this counter. Bump it only after
    // the working directory points at the new medium, so the wake never reads
    // the image or directory that was current when the change began.
    if ( mediumChanged )
        releaseSectorStream();
#endif

    // Don't persist if new working directory is OTHER
    // QR://, HASH://, etc. are not persistent across reboots
    if (m_cwd->type != MFILE_OTHER)
        persistConfig();

    if (m_cwd->url != old_url)
        notify_activity(activitySource(), "path", m_cwd->url);

    selectDos();
}


#ifdef MEATLOAF_CARD_DETECT_HOTPLUG
bool iecDrive::synchronizeSdMedia()
{
    const uint32_t currentGeneration = fnSDFAT.media_generation();

    // Generation zero is used by boards without generation-aware Card Detect.
    // Keeping this path inert preserves their existing behaviour.
    if (currentGeneration == 0)
        return false;

    if (m_sdMediaGeneration == currentGeneration)
        return false;

    m_sdMediaGeneration = currentGeneration;
    const bool sdDirectory = isSdBacked(m_cwd.get());

    // Absolute SD paths can be opened while the drive is in another directory.
    // Close those channels too, while preserving channels on other media.
    for (auto &channel : m_channels)
    {
        if (channel == nullptr || !isSdPath(channel->name()))
            continue;

        delete channel;
        channel = nullptr;
        if (m_numOpenChannels > 0)
            --m_numOpenChannels;
    }

    if (!sdDirectory)
        return false;

    Debug_printf("SD medium changed: discarding drive #%d context [%s]\r\n",
                 m_devnr, m_cwd->url.c_str());

    if (m_vdrive != nullptr)
    {
        delete m_vdrive;
        m_vdrive = nullptr;
    }

    m_cwd.reset(MFSOwner::File("/", true));
    selectDos();
#ifdef IEC_SUPPORT_SECTOROPS
    releaseSectorStream();
#endif
    setStatusCode(ST_OK);
    notify_activity(activitySource(), "path", "/");
    return true;
}
#endif


/* Mount Disk
    We determine the type of image based on the filename extension.
    If the disk_type value passed is not MEDIATYPE_UNKNOWN then that's used instead.
    Return value is MEDIATYPE_UNKNOWN in case of failure.
*/
mediatype_t iecDrive::mount(fnFile *f, const char *filename, uint32_t disksize, mediatype_t disk_type)
{
    Debug_printv("filename[%s], disksize[%lu] disktype[%d]", filename, disksize, disk_type);

    std::string url;

    if ( !mstr::contains(filename, ":") )
    {
        if (this->m_host) 
            url = this->m_host->get_basepath();
        
        mstr::toLower(url);
        if ( url == "sd" )
            url = "//sd";
    }
    url += filename;

    Debug_printv("DRIVE[#%d] URL[%s] MOUNT[%s]", m_devnr, url.c_str(), filename);

    // open is expecting PETSCII
    //url = mstr::toPETSCII2(url);
    //this->open( 0, url.c_str() );
    Debug_printv( ANSI_MAGENTA_BOLD_HIGH_INTENSITY "Reset directory to [%s]", url.c_str());
    //m_cwd.reset(m_cwd->cd(url));
    set_cwd(url, false, true);

    return MediaType::discover_mediatype(filename); // MEDIATYPE_UNKNOWN
}


// Unmount disk file
void iecDrive::unmount()
{
#ifdef IEC_SUPPORT_SECTOROPS
    releaseSectorStream();
#endif

    Debug_printv("DRIVE[#%d] UNMOUNT\r\n", m_devnr);

    selectDos();

    // if (m_cwd != nullptr)
    // {
    //   //m_cwd->unmount();
    //   device_active = false;
    // }
}


// Persist this drive's settings to mlConfig (devices.iec.<id>). Every field
// the web UI reads is present afterwards: enabled, type, name, url, physical,
// and model while a physical device holds the ID. "physical" and "model" are
// owned by "iec scan" (IECCommands.cpp) and are only defaulted here; name and
// type are kept as set. Other keys (mode, media_stack, ...) are preserved.
void iecDrive::persistConfig()
{
    // json_object_at, not operator[]: indexing through a stale non-object
    // node anywhere along this path is type_error.305, an abort().
    auto &iec = json_object_at(json_object_at(mlConfig.data(), "devices"), "iec");
    auto &entry = json_object_at(iec, std::to_string(getConfiguredDeviceNumber()).c_str());
    entry["enabled"] = isActive() ? 1 : 0;
    if (!entry.contains("type"))
        entry["type"] = "drive";  // don't clobber subclass types (e.g. "meatloaf")
    if (!entry.contains("name"))
        entry["name"] = "";
    entry["url"] = m_cwd ? m_cwd->url : "/";
    if (json_int(entry, "physical", 0) == 0)
    {
        entry["physical"] = false;
        entry.erase("model");     // a virtual device has no model
    }
}


// Apply this drive's settings from mlConfig (devices.iec.<id>).
// Missing entry or keys leave the current state unchanged.
// Returns true if a network-scheme URL restore was deferred (WiFi not connected yet).
bool iecDrive::reloadConfig()
{
    const psram_json &devices = mlConfig["devices"];
    if (!devices.contains("iec"))
        return false;

    const psram_json &iec = devices["iec"];
    std::string key = std::to_string(getConfiguredDeviceNumber());
    if (!iec.contains(key))
        return false;

    // json_int/json_str, not value(): a per-drive entry that is not an
    // object, or an `enabled`/`url` of the wrong type, is an abort() under
    // -fno-exceptions -- and this runs at boot from main_setup().
    const psram_json &entry = iec[key];
    bool wasActive = isActive();
    setActive(json_int(entry, "enabled", 1) != 0);
    if (isActive() != wasActive)
        notify_activity(activitySource(), isActive() ? "active" : "disabled");

    std::string url = json_str(entry, "url");
    if (!url.empty() && (m_cwd == nullptr || m_cwd->url != url))
    {
        // Network-scheme URLs (fsp://, http://, ...) need a live route. Attempting
        // one before WiFi has an IP fails immediately (no DNS/route yet) and just
        // wastes heap churn at boot. Skip for now; main_setup() retries this same
        // reloadConfig() once WiFi actually connects.
        if (mstr::contains(url, "://") && !fnWiFi.connected())
            return true;
        set_cwd(url, false, true);
    }
    return false;
}

// Cheap, RESET-safe counterpart to reloadConfig(): only restores the
// persisted enabled flag, never touches m_cwd/set_cwd() so it can't do
// network/MFile work. See drive.h for why that matters when called from
// the real-time IEC bus task's RESET handling.
void iecDrive::restoreActiveFromConfig()
{
    const psram_json &devices = mlConfig["devices"];
    if (!devices.contains("iec"))
        return;

    const psram_json &iec = devices["iec"];
    std::string key = std::to_string(getConfiguredDeviceNumber());
    if (!iec.contains(key))
        return;

    bool wasActive = isActive();
    // Same guard as reloadConfig(), and it matters more here: this one is
    // reached from the real-time IEC bus task's RESET handling.
    setActive(json_int(iec[key], "enabled", 1) != 0);
    if (isActive() != wasActive)
        notify_activity(activitySource(), isActive() ? "active" : "disabled");
}


#ifdef IEC_SUPPORT_SECTOROPS

// The container the working directory lives in, opened once and kept.
//
// VDrive is not always the thing holding the disk: a media image reached
// through the MFile chain (mounted over the network, nested inside an archive,
// a format VDrive does not know) has no VDrive behind it at all, and a fast
// loader asking for a block would otherwise get nothing. The decoded stream
// answers the same questions -- seekSector(), getSectorCount(), getTrackCount()
// are all on MStream -- so it serves as the fallback.
//
// Three things about this are deliberate:
//
//   - `m_cwd->url` is used, not fullUrl(). For anything inside a container the
//     url IS the container's path, which is exactly what is wanted here; the
//     position within it belongs to pathInStream and must not come along, or
//     getSourceStream() would select a FILE instead of handing back the whole
//     medium.
//   - The stream is CACHED. A loader reads hundreds of blocks, and building a
//     fresh MFile and stream per sector would re-resolve the whole path each
//     time -- over a network mount that is a round trip per block.
//   - It is opened in|out, never plain out, which would truncate the image.
//
// Compiled only where a software loader can reach it. Epyx's sector ops are on
// every board, but they only ever ran against VDrive, and the tightest ESP32
// has no flash left for a second path they do not need.
#ifdef IEC_IMPL_SOFTLOAD
std::shared_ptr<MStream> iecDrive::sectorStream()
{
    if ( m_cwd == nullptr )
        return nullptr;

    if ( m_sectorStream != nullptr && m_sectorStreamUrl == m_cwd->url )
        return m_sectorStream;

    m_sectorStream = nullptr;
    m_sectorStreamUrl.clear();

    std::unique_ptr<MFile> f( MFSOwner::File( m_cwd->url ) );
    if ( f == nullptr )
        return nullptr;

    // Read-write where the medium allows it; read-only where it cannot be
    // written in place (FTP, FSP refuse in|out) - block reads still work.
    //
    // Web images are read-only from the start: opened in|out, an HTTP stream is
    // a request still to be built. That open succeeds, but the first read()
    // issues a new GET from byte 0 and discards the seek before it, so the
    // first sector read was always 1/0.
    std::shared_ptr<MStream> s;
    if ( strncasecmp( m_cwd->url.c_str(), "http", 4 ) != 0 )
        s = f->getSourceStream( std::ios_base::in | std::ios_base::out );
    if ( s == nullptr || !s->isOpen() )
        s = f->getSourceStream( std::ios_base::in );
    if ( s == nullptr || !s->isOpen() )
        return nullptr;

    m_sectorStream = s;
    m_sectorStreamUrl = m_cwd->url;
    return m_sectorStream;
}


// Called wherever the medium behind this drive has changed -- set_cwd() (and
// mount() through it), unmount(). Bumping the generation counter is what a
// loader waiting for a disk swap is waiting for, so the new medium has to be
// in place by then.
void iecDrive::releaseSectorStream()
{
    m_sectorStream = nullptr;
    m_sectorStreamUrl.clear();
    m_mediaGeneration++;
}
#endif


bool iecDrive::epyxReadSector(uint8_t track, uint8_t sector, uint8_t *buffer)
{
    if ( m_vdrive != nullptr )
        return m_vdrive->readSector(track, sector, buffer);

#ifndef IEC_IMPL_SOFTLOAD
    return false;
#else
    auto s = sectorStream();
    if ( s == nullptr || !s->seekSector(track, sector, 0) )
        return false;

    // read() hands back at most one block, so a short return is normal and
    // the loop is what makes 256 bytes arrive
    uint32_t got = 0;
    while ( got < 256 )
    {
        uint32_t n = s->read(buffer + got, 256 - got);
        if ( n == 0 ) break;
        got += n;
    }

    return got == 256;
#endif
}


#ifdef IEC_IMPL_SOFTLOAD
bool iecDrive::lastFileStart(uint8_t &track, uint8_t &sector)
{
    track  = m_lastFileTrack;
    sector = m_lastFileSector;
    return track != 0;
}

bool iecDrive::readDriveRAM(uint16_t address, uint8_t *buffer, uint16_t len)
{
    return m_memory.read(address, buffer, len) == len;
}
#endif

bool iecDrive::epyxWriteSector(uint8_t track, uint8_t sector, uint8_t *buffer)
{
    if ( m_writeProtected )
        return false;

    if ( m_vdrive != nullptr )
        return m_vdrive->writeSector(track, sector, buffer);

#ifndef IEC_IMPL_SOFTLOAD
    return false;
#else
    // No writability test beyond the attempt: isWritable is a property of
    // MFile, not of the stream, and a read-only medium answers with a short
    // write anyway.
    auto s = sectorStream();
    if ( s == nullptr || !s->seekSector(track, sector, 0) )
        return false;

    return s->write(buffer, 256) == 256;
#endif
}


#ifdef IEC_IMPL_SOFTLOAD
uint8_t iecDrive::sectorsPerTrack(uint8_t track)
{
    if ( m_vdrive != nullptr )
        return m_vdrive->sectorsPerTrack(track);

    auto s = sectorStream();
    if ( s == nullptr )
        return 0;

    uint16_t n = s->getSectorCount(track);
    return (n > 0 && n < 256) ? (uint8_t) n : 0;
}


#if defined(IEC_FP_KRILL)
// drvchkme: the M-E program complements the byte at $0300, which the host
// reads back with M-R (sd2iec answers with a custom magic value instead).
bool iecDrive::krillDriveCheck()
{
    uint8_t v = 0;
    if ( m_memory.read(0x0300, &v, 1) != 1 ) return false;
    v = (uint8_t)~v;
    m_memory.write(0x0300, &v, 1);
    return true;
}

// The installer's second M-E probe leaves $0300 = $7F when executed on a
// 1541; the host only checks that bit 7 is clear.
bool iecDrive::krillDriveCheckProbe()
{
    uint8_t v = 0x7F;
    m_memory.write(0x0300, &v, 1);
    return true;
}
#endif

#if defined(IEC_FP_TRANSWARP)
void iecDrive::transwarpSetSignature(bool present)
{
    uint8_t v[2] = { (uint8_t)(present ? 'T' : 0), (uint8_t)(present ? 'W' : 0) };
    m_memory.write(0x0159, v, 2);
}
#endif


uint8_t iecDrive::imageType()
{
    if ( m_vdrive != nullptr )
        return m_vdrive->imageFormat();

    auto s = sectorStream();
    if ( s == nullptr )
        return IEC_IMG_NONE;

    // There is no image-type field to read, so it comes from the geometry.
    // Only the three shapes a loader actually branches on are reported; a
    // medium that is not one of them answers IEC_IMG_NONE, which is what makes
    // a loader like Ultraboot decline it rather than address it wrongly.
    uint16_t tracks  = s->getTrackCount();
    uint16_t sectors = s->getSectorCount(1);

    if ( tracks >= 35 && tracks <= 42 && sectors == 21 ) return IEC_IMG_1541;
    if ( tracks >= 70 && tracks <= 84 && sectors == 21 ) return IEC_IMG_1571;
    if ( tracks == 80 && sectors == 40 )                 return IEC_IMG_1581;

    return IEC_IMG_NONE;
}
#endif
#endif


#ifdef IEC_SUPPORT_SOFTLOAD
bool iecDrive::startFastLoader(uint8_t variant, uint8_t param, uint8_t rxtx, const uint8_t *cmd, uint8_t cmdLen, uint16_t crc)
{
    uint16_t address = cmdLen>=5 ? (cmd[3] | (cmd[4]<<8)) : 0;
    if( cmdLen>=2 && (cmd[0]=='U' || cmd[0]=='u') )
      {
        char u = cmd[1];
        if( u>='3' && u<='8' ) address = 0x0500 + (u-'3')*3;
        else if( u>='C' && u<='H' ) address = 0x0500 + (u-'C')*3;
      }

    // variant is IEC_FLV_NONE here only for a catch-all row matched on the
    // address alone; an M-E/U that matched nothing goes to fastLoaderNotMatched().
    Debug_printv("M-E/U address[%04X] crc[%04X] - %s", address, crc, iecFastLoadName(variant));

    bool started = SystemFileDevice::startFastLoader(variant, param, rxtx, cmd, cmdLen, crc);
    if( variant != IEC_FLV_NONE && !started )
        Debug_printv("%s is detected but not implemented - falling back", iecFastLoadName(variant));

    return started;
}

// The case worth reporting: its CRC is what identifies a loader we do not know yet.
void iecDrive::fastLoaderNotMatched(uint16_t address, uint16_t crc)
{
    Debug_printv("M-E address[%04X] crc[%04X] - no known fast loader", address, crc);
}

void iecDrive::fastLoaderDisabled(uint8_t variant, uint16_t address)
{
    Debug_printv("M-E address[%04X] - %s is disabled", address, iecFastLoadName(variant));
}
#endif



#endif /* BUILD_IEC */
