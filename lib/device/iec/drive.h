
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

#ifndef DRIVE_H
#define DRIVE_H

#include "../fuji/fujiHost.h"

#include <string>
#include <cstring>
#include <unordered_map>
#include <vector>
#include <memory>
#include <esp_heap_caps.h>

#include "../../bus/iec/IECFileDevice.h"
#define SystemFileDevice IECFileDevice


#include "drive/ram.h"
#include "drive/dos/cbm_dos.h"
#include "../../media/media.h"
#include "../meatloaf/meatloaf.h"
#include "../meatloaf/meat_buffer.h"
#include "../meatloaf/wrapper/iec_buffer.h"
#include "../meatloaf/wrapper/directory_stream.h"
#include "../meatloaf/media/file/rel.h"
#include "utils.h"
#include "display.h"

//#ifdef USE_VDRIVE
#include "../vdrive/VDriveClass.h"
//#endif

//#include "dos/_dos.h"
//#include "dos/cbmdos.2.5.h"

#define PRODUCT_ID "MEATLOAF CBM"

class iecDrive;

class iecChannelHandler
{
public:
  iecChannelHandler(iecDrive *drive);
  virtual ~iecChannelHandler();

  virtual uint8_t read(uint8_t *data, uint8_t n);
  virtual uint8_t write(uint8_t *data, uint8_t n);

  virtual uint8_t writeBufferData() = 0;
  virtual uint8_t readBufferData()  = 0;
  virtual std::shared_ptr<MStream> getStream() { return nullptr; };

  // REL channels only (iecChannelHandlerRel); nullptr everywhere else. The
  // drive asks this rather than casting, since the build has no RTTI.
  virtual RELMStream *relStream() { return nullptr; }

  // Direct-access ("#") channels only; nullptr everywhere else. Same reason.
  virtual class iecChannelHandlerBlock *blockChannel() { return nullptr; }

  // True once the bytes handed out so far end a unit the bus must close with
  // EOI. A file channel signals its end by a 0 read instead, so never.
  virtual bool atEOI() const { return false; }

  // The bus write that just arrived carried EOI.
  virtual void endOfWrite() {}

  // What this channel has open, for the console "channels" listing.  Set by
  // iecDrive::open() from the MFile's fullUrl(), because the stream cannot
  // answer it: MStream carries only `url`, which for anything inside a
  // container is the CONTAINER's path, not the file's.
  void setName(const std::string &name) { m_name = name; }
  const std::string &name() const { return m_name; }

  // Bytes transferred on this channel -- where the READER is, which is NOT
  // where the stream is, and the gap differs per path:
  //   read           readBufferData() fills a whole BUFFER_SIZE ahead, so the
  //                  stream LEADS -- 256 bytes read off a fresh channel leaves
  //                  m_stream->position() at 512.
  //   buffered write iecChannelHandler::write() accumulates until the buffer
  //                  is full, so the stream LAGS by whatever is pending.
  //   direct write   iecChannelHandlerFile::write() passes straight through to
  //                  the stream, so they agree.
  //
  // Counted here rather than derived from m_stream->position() and the buffer
  // occupancy, because that correction would need to know which of the three
  // applies. Every override that moves bytes must advance it -- the direct
  // write path returns before reaching the base and does so itself.
  size_t position() const { return m_position; }

  // Something repositioned the stream underneath this channel (B-P). Discard
  // the buffered data and re-base the position, because read() serves from
  // m_data before it touches the stream and would otherwise keep handing back
  // bytes from BEFORE the seek -- a B-P back to 0 followed by a read returned
  // the second half of the already-filled buffer.
  //
  // Note this drops anything pending in a BUFFERED write (the
  // iecChannelHandler::write() path). The file handler writes straight
  // through, so in practice there is nothing to lose.
  void repositioned(size_t position)
  {
    m_ptr = 0;
    m_len = 0;
    m_eos = false;
    m_wouldBlock = false;
    m_position = position;
  }

  bool m_eos = false;

protected:
  iecDrive *m_drive;
  uint8_t  *m_data;
  size_t    m_len, m_ptr;
  size_t    m_position = 0;
  bool      m_wouldBlock = false;
  std::string m_name;
};


class iecChannelHandlerFile : public iecChannelHandler
{
public: 
  iecChannelHandlerFile(iecDrive *drive, std::shared_ptr<MStream> stream, int fixLoadAddress = -1);
  virtual ~iecChannelHandlerFile();

  virtual uint8_t readBufferData();
  virtual uint8_t writeBufferData();
  virtual uint8_t write(uint8_t *data, uint8_t n) override;
  virtual std::shared_ptr<MStream> getStream() override { return m_stream; };

protected:
  std::shared_ptr<MStream> m_stream;
  int       m_fixLoadAddress;
  uint32_t  m_byteCount;
  uint64_t  m_timeStart, m_transportTimeUS;
};


// A direct-access channel, OPEN <ch>,8,<sa>,"#": a 256-byte buffer, as a CBM
// drive and VICE (BUFFER_MEMORY_BUFFER in vdrive-iec.c) have one. Reads and
// writes move bytes between the bus and the BUFFER; only U1/B-R fill it from
// the disk and only U2/B-W write it back. It used to be a seek into the image
// instead, so PRINT#2 before a U2 landed on whatever block the channel last
// pointed at - block 0 after the OPEN.
//
//   open   pointer 1, length 256
//   read   buffer[pointer++]; the byte at length-1 carries EOI and the pointer
//          wraps to 1
//   write  buffer[pointer++], wrapping to 0
//
// F-P (a Meatloaf extension) switches the channel to STREAM mode: the whole
// container, readable and writable from an absolute offset, through the
// ordinary file path. U1/B-R put it back into buffer mode.
class iecChannelHandlerBlock : public iecChannelHandlerFile
{
public:
  iecChannelHandlerBlock(iecDrive *drive, std::shared_ptr<MStream> stream, uint32_t full_size);

  virtual uint8_t read(uint8_t *data, uint8_t n) override;
  virtual uint8_t write(uint8_t *data, uint8_t n) override;
  virtual bool atEOI() const override { return m_buffer_mode && m_eoi; }
  virtual iecChannelHandlerBlock *blockChannel() override { return this; }

  // Block transfers. `offset` is the block's byte offset in the container.
  // `cbm` selects B-R/B-W semantics (byte 0 is the count), else U1/U2.
  uint8_t readBlock(uint32_t offset, bool cbm);
  uint8_t writeBlock(uint32_t offset, bool cbm);

  void     setPointer(uint8_t p) { m_bufptr = p; m_eoi = false; m_at_end = false; }
  uint16_t pointer() const { return m_bufptr; }
  uint16_t length() const { return m_buflen; }
  uint8_t *buffer() { return m_buf; }

  bool     inBufferMode() const { return m_buffer_mode; }
  // F-P: leave buffer mode and seek the whole container
  bool     enterStreamMode(uint32_t pos);
  uint32_t fullSize() const { return m_full_size; }
  // the block last read or written, for B-E
  const uint8_t *blockData() const { return m_buf; }

private:
  uint8_t  m_buf[256];
  uint16_t m_bufptr = 1;
  uint16_t m_buflen = 256;
  bool     m_eoi = false;
  bool     m_at_end = false;          // the last read ended the buffer: answer one 0
  bool     m_buffer_mode = true;
  uint32_t m_full_size = 0;
};


// A relative file: one record at a time. readBufferData() never reads ahead
// past the current record, so EOI lands on every record's last byte as in
// vdrive_rel_read, and an EOI on a write ends the record (pads, advances) as
// the end of a PRINT# does.
class iecChannelHandlerRel : public iecChannelHandler
{
public:
  iecChannelHandlerRel(iecDrive *drive, std::shared_ptr<RELMStream> rel);
  virtual ~iecChannelHandlerRel();

  virtual uint8_t readBufferData() override;
  virtual uint8_t writeBufferData() override;
  virtual uint8_t write(uint8_t *data, uint8_t n) override;
  virtual std::shared_ptr<MStream> getStream() override { return m_rel; }
  virtual RELMStream *relStream() override { return m_rel.get(); }
  virtual bool atEOI() const override { return m_len > 0 && m_ptr >= m_len; }
  virtual void endOfWrite() override;

private:
  std::shared_ptr<RELMStream> m_rel;
};


class iecChannelHandlerDir : public iecChannelHandler
{
public: 
  iecChannelHandlerDir(iecDrive *drive, MFile *dir);
  virtual ~iecChannelHandlerDir();

  virtual uint8_t readBufferData();
  virtual uint8_t writeBufferData();

  // "$:NAME" / "$NAME*": list only entries matching the pattern (UTF-8), as a
  // CBM drive does - and, like one, without Meatloaf's NFO lines and
  // synthetic SD/NETWORK entries, which a program reading the first entry
  // after the header would take for the file it asked for.
  void setPattern(const std::string &pattern, char type = 0);

private:
  void addExtraInfo(const std::string& title, const std::string& text);
  
  std::string m_pattern;
  char m_type = 0;          // "=P" etc: list only that type
  MFile   *m_dir;
  uint8_t  m_headerLine;
  bool     m_x00_names = false;
  bool     m_ext_types = true;
  std::vector<std::string> m_headers;
};


class iecDrive : public SystemFileDevice, protected DosHost
{
public:
  iecDrive(uint8_t devnum = 0x00);
  ~iecDrive();

  mediatype_t mount(fnFile *f, const char *filename, uint32_t disksize, mediatype_t disk_type = MEDIATYPE_UNKNOWN);
  void unmount();

  // Persist/reload this drive's settings in mlConfig (devices.iec.<id>)
  void persistConfig();
  // Returns true if a network-scheme URL restore was deferred because WiFi
  // isn't connected yet (caller should retry later), false otherwise.
  bool reloadConfig();
  // Cheap, RESET-safe restore of just the persisted enabled flag (no URL/
  // mount work, unlike reloadConfig()) — safe to call from the real-time
  // IEC bus task's RESET handling. Undoes a runtime-only `iec sleep <id>`
  // by restoring the device to its persisted enabled state; a device
  // persistently disabled via config (enabled=0) correctly stays disabled.
  void restoreActiveFromConfig();

  // Source identifier used for WS activity notifications, e.g. "drive8".
  std::string activitySource() { return "drive" + std::to_string(getConfiguredDeviceNumber()); }

  int     id() { return m_devnr; };
  uint8_t getNumOpenChannels();
  std::string getCWD() { return m_cwd->url; }

  void     setDisplay(Display *display) { m_display = display; }
  Display *getDisplay() const { return m_display; }

  // Console "use" support: point this drive at a directory the console has
  // already resolved and validated, so set_cwd() can skip its own (network-
  // expensive) verification pass.
  void consoleSetCwd(const std::string &url) { set_cwd(url, true); }

  // Console "exec" support: run a DOS command channel string and return the
  // resulting status line, consuming it exactly as a C64 read of channel 15
  // would.  *isError (when given) reports the status before it is consumed.
  std::string consoleExecDos(const std::string &command, bool *isError = nullptr);

  // Console "open"/"read"/"write"/"close" support: drive the FILE channels the
  // way a C64 does, so a read or a write inside any mounted media can be
  // exercised without a Commodore attached.  `channel` is the secondary
  // address, exactly as in OPEN <lfn>,<dev>,<sa>,"<name>".
  //
  // These call the protected virtuals, so device 30 still reaches
  // iecMeatloaf's overrides.  They are the only console-facing surface --
  // open()/read()/write()/close() stay protected.
  // One row of the console "channels" listing.  A directory channel has no
  // stream (the listing is generated, not read), so size and position are not
  // knowable for it -- has_stream says which.
  struct ChannelInfo
  {
    uint8_t     channel;
    std::string name;
    bool        has_stream;
    uint32_t    size;
    uint32_t    position;
  };
  std::vector<ChannelInfo> consoleChannels();

  bool    consoleOpen(uint8_t channel, const std::string &name);
  uint8_t consoleRead(uint8_t channel, uint8_t *buffer, uint8_t bufferSize, bool *eoi = nullptr);
  uint8_t consoleWrite(uint8_t channel, const uint8_t *buffer, uint8_t bufferSize, bool eoi);
  void    consoleClose(uint8_t channel);

  // Read the status the way the bus master would, consuming it: a reply
  // already pushed into the status buffer wins, and only an empty buffer falls
  // through to getStatusData().  *isError (when given) reports the state
  // BEFORE it is consumed -- getStatusData() resets the code to OK, just as a
  // channel-15 read does, so sampling afterwards always reads false.
  std::string consoleStatus(bool *isError = nullptr);

  uint8_t getStatusCode() { return m_statusCode; }
  const char *n0sd0sContainer() const { return m_n0sd0sContainer.c_str(); }
  bool n0sd0sFileOffset(uint8_t file, uint32_t &offset);
  bool    utf8Mode() const { return m_utf8Mode; }
  void    setUtf8Mode(bool enable) { m_utf8Mode = enable; }
  void    setStatusCode(uint8_t code, uint8_t trk = 0, uint8_t sec = 0);
  // Overrides the canned getStatus() text.  For failures whose reason the
  // numeric CBM code cannot carry -- a network drive is "NOT READY" whether
  // the host is down or its certificate was rejected, and only the message
  // field can tell the two apart on the command channel.
  void    setStatusCode(uint8_t code, const std::string &msg);
  bool    hasError();
  bool    hasMemExeError();
#ifdef MEATLOAF_CARD_DETECT_HOTPLUG
  // Called by the IEC task before FATFS is unmounted. The generation check
  // keeps this idempotent and also covers a timed-out notification.
  void handleSdMediaChange() { synchronizeSdMedia(); }
#endif

  fujiHost *m_host;

  // overriding the IECDevice isActive() function because device_active
  // must be a global variable
  //bool device_active = true;
  //virtual bool isActive() { return device_active; }


protected:
  // initialize device
  virtual void begin();

  // open file "name" on channel
  virtual bool open(uint8_t channel, const char *name, uint8_t nameLen);

  // close file on channel
  virtual void close(uint8_t channel);

  // write bufferSize bytes to file on channel, returning the number of bytes written
  // Returning less than bufferSize signals "cannot receive more data" for this file
  virtual uint8_t write(uint8_t channel, uint8_t *buffer, uint8_t bufferSize, bool eoi);

  // read up to bufferSize bytes from file in channel, returning the number of bytes read
  // returning 0 will signal end-of-file to the receiver. Returning 0
  // for the FIRST call after open() signals an error condition
  // (e.g. C64 load command will show "file not found")
  virtual uint8_t read(uint8_t channel, uint8_t *buffer, uint8_t bufferSize, bool *eoi);

  // called when the bus master reads from channel 15 and the status
  // buffer is currently empty. this should populate buffer with an appropriate 
  // status message bufferSize is the maximum allowed length of the message
  virtual uint8_t getStatusData(char *buffer, uint8_t bufferSize, bool *eoi);
  virtual void getStatus(char *buffer, uint8_t bufferSize);

  // called when the bus master sends data (i.e. a command) to channel 15
  virtual void executeData(const uint8_t *data, uint8_t dataLen);

  // called on falling edge of RESET line
  virtual void reset();

#ifdef IEC_SUPPORT_SECTOROPS
  virtual bool epyxReadSector(uint8_t track, uint8_t sector, uint8_t *buffer);
  virtual bool epyxWriteSector(uint8_t track, uint8_t sector, uint8_t *buffer);

  // Block access falls back to the working directory's own container when
  // there is no VDrive behind it -- a media image reached through the MFile
  // chain has none. Cached because a loader reads hundreds of blocks; dropped
  // whenever the working directory moves, since the container may have.
#ifdef IEC_IMPL_SOFTLOAD
  std::shared_ptr<MStream> sectorStream();
  void releaseSectorStream();
#else
  void releaseSectorStream() {}
#endif
#ifdef IEC_IMPL_SOFTLOAD
  virtual uint8_t sectorsPerTrack(uint8_t track);
  virtual uint8_t imageType();
  virtual uint32_t mediaGeneration() { return m_mediaGeneration; }
  virtual bool lastFileStart(uint8_t &track, uint8_t &sector);
  virtual bool readDriveRAM(uint16_t address, uint8_t *buffer, uint16_t len);
#if defined(IEC_FP_KRILL)
  virtual bool krillDriveCheck();
  virtual bool krillDriveCheckProbe();
#endif
#if defined(IEC_FP_TRANSWARP)
  virtual void transwarpSetSignature(bool present);
#endif
#endif
#endif

#ifdef IEC_SUPPORT_SOFTLOAD
  // The switch point for a software fast loader identified from the code the
  // host uploaded -- see IECFileDevice::startFastLoader.
  virtual bool startFastLoader(uint8_t variant, uint8_t param, uint8_t rxtx, const uint8_t *cmd, uint8_t cmdLen, uint16_t crc);
  virtual void fastLoaderNotMatched(uint16_t address, uint16_t crc);
  virtual void fastLoaderDisabled(uint8_t variant, uint16_t address);
#endif

  // REL files: the channel, an existing file's stream, and a name that
  // resolved to nothing (host .r00 lookup, ,L creation).
  bool openRelChannel(uint8_t channel, std::shared_ptr<RELMStream> rel, const std::string &name);
  bool openExistingRel(uint8_t channel, MFile *f, std::shared_ptr<MStream> stream, uint8_t record_length);
  bool openMissingRel(uint8_t channel, MFile *f, bool as_rel, uint8_t record_length, MFile *header_match = nullptr);

  // Point a channel at a disk block for B-R/B-W and U1/U2 -- see the comment
  // on the definition for why a block command is a seek here.
  bool blockTransfer(uint8_t channel_num, uint8_t track, uint8_t sector,
                     bool for_write, bool cbm);

  // B-P (within_block: relative to the selected block) and F-P (absolute).
  bool positionChannel(uint32_t chan, uint32_t pos, bool within_block);

  // fromRoot: path names its target outright (mount, a persisted url), so it
  // is resolved from "/" rather than from m_cwd. From inside a network image
  // MFile::cd() joins a single leading '/' onto the image's url.
  void set_cwd(std::string path, bool verified = false, bool fromRoot = false);
#ifdef MEATLOAF_CARD_DETECT_HOTPLUG
  // Returns true after discarding an SD-backed CWD/VDrive/channels because
  // Card Detect announced a different physical medium.
  bool synchronizeSdMedia();
#endif
  void changePartition(int pnum);   // CMD "CP<n>" on a mounted DHD/D1M/D2M/D4M image

  // The DOS behind the command channel. selectDos() only records which kind
  // the working directory wants; ensureDos() makes the swap, and runs only
  // where no DOS code is on the stack (top of open(), and executeData()
  // before it delegates). Nothing else deletes m_dos.
  void selectDos();
  void ensureDos();
  // A bus RESET returns the drive to the root of the mounted image, as a CMD
  // drive returns to its partition's root (sd2iec reboots outright). reset()
  // runs on the real-time IEC task, so it only records it; applyResetCwd()
  // makes the move at the same two points ensureDos() runs.
  void applyResetCwd();
  // CMD path semantics at the DOS boundary (see dosSetCwd()).
  bool cwdInContainer() const;
  std::string cmdPath(const std::string &raw) const;
  bool m_resetCwdPending = false;
  std::unique_ptr<CbmDos> m_dos;
  hdpart::Kind m_dosKind = hdpart::Kind::None;

  // DosHost: one-line forwards to the members above.
  void     dosSetStatus(uint8_t code, uint8_t trk = 0, uint8_t sec = 0) override;
  void     dosSetStatusMessage(uint8_t code, const std::string &msg) override;
  void     dosSetStatusData(const char *data, uint8_t len) override;
  uint8_t  dosStatusCode() override;
  MFile   *dosCwd() override;
  void     dosSetCwd(const std::string &path) override;
  iecChannelHandler *dosChannel(uint32_t n) override;
  void     dosClearReadBuffer(uint8_t channel) override;
  bool     dosPositionChannel(uint32_t ch, uint32_t pos, bool within_block) override;
  bool     dosBlockTransfer(uint8_t ch, uint8_t t, uint8_t s, bool for_write, bool cbm) override;
  const uint8_t *dosBlockData(uint8_t ch) override;
  void     dosChangePartition(int pnum) override;
  void     dosTapeCommand(const std::string &command) override;
  driveMemory &dosMemory() override;
  bool     dosEnableFastLoader(uint8_t family, bool enable) override;
  bool     dosArmResidentFastLoader(uint8_t variant, uint8_t rxtx) override;
  void     dosReset() override;
  uint8_t  dosDeviceNumber() override;
  bool     dosChangeDeviceNumber(uint8_t devnr) override;
  bool     dosPauseFastSerial(bool pause) override;
  bool     dosWriteProtected() override;
  void     dosSetWriteProtected(bool enable) override;
  void     dosSleepDevice(uint8_t devnr) override;
  void     dosWakeDevice(uint8_t devnr) override;
  bool     dosUseVDrive() override;
  bool     dosCreateDiskImage(const std::string &url, const std::string &diskname) override;
  bool     dosUtf8Mode() const override;
  void     dosSetUtf8Mode(bool enable) override;
#ifndef DISABLE_TAPE   // MEATLOAF-GATE
  void tapeCommand(std::string command);  // "T-C"/"T-I" on a mounted tape image
#endif

  std::unique_ptr<MFile> m_cwd;   // current working directory
  iecChannelHandler *m_channels[16];
  uint8_t m_statusCode, m_statusTrk, m_statusSec, m_numOpenChannels;
  std::string m_statusMessage;   // when non-empty, replaces getStatus()'s canned text
  bool m_utf8Mode = false;       // runtime-only per-drive UTF-8 passthrough
  bool m_writeProtected = false; // runtime-only per-drive write protect (W-1)
  bool m_fastSerialPaused = false; // U0>B0 while ES+ is set, until RESET
//#ifdef USE_VDRIVE
  VDrive   *m_vdrive;
//#endif
  uint32_t  m_byteCount;
  uint64_t  m_timeStart;
#ifdef MEATLOAF_CARD_DETECT_HOTPLUG
  uint32_t  m_sdMediaGeneration = 0;
#endif

  Display  m_noDisplay;
  Display *m_display = &m_noDisplay;

  driveMemory m_memory;
  std::string m_n0sd0sContainer;

#if defined(IEC_SUPPORT_SECTOROPS) && defined(IEC_IMPL_SOFTLOAD)
  std::shared_ptr<MStream> m_sectorStream;
  std::string              m_sectorStreamUrl;
  // Bumped whenever the medium behind this drive changes -- see
  // IECDevice::mediaGeneration(). Never reset, so no reader can miss a change.
  uint32_t                 m_mediaGeneration = 0;
  // See IECDevice::lastFileStart(). Track 0 if there is none.
  uint8_t                  m_lastFileTrack = 0;
  uint8_t                  m_lastFileSector = 0;
#endif
};

#endif // DRIVE_H
