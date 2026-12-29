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

#ifndef MEATLOAF_FILE
#define MEATLOAF_FILE

#include <memory>
#include <string>
#include <vector>
#include <fstream>
#include <ctime>
#include <functional>
#include <cstdio>

#include "../../include/debug.h"

#include "peoples_url_parser.h"
#include "string_utils.h"
#include "U8Char.h"

// waitReadable()'s default polls available() and sleeps between polls. On
// ESP-IDF that sleep must yield to FreeRTOS rather than block the task
// outright; everywhere else (native tests, host tools) there is no FreeRTOS
// scheduler, so it falls back to the standard library's own sleep. The
// definition stays in this header (rather than meatloaf.cpp, which pulls in
// esp_timer.h/esp_littlefs.h and cannot compile off-target) so it is reached
// by every native test that includes meatloaf.h, not just the ones that pull
// in the full engine.
#ifdef ESP_PLATFORM
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#elif !defined(MEATLOAF_FS)
#include <chrono>
#include <thread>
#endif
#include <cstddef>

// "No data available (yet)" sentinel returned by non-blocking stream
// reads (e.g. TCP). Must NOT collide with any real byte count - it used
// to be std::ios_base::eofbit (== 2), which made a legitimate 2-byte
// read indistinguishable from "no data": meat_buffer's underflow() then
// dropped the bytes and returned the sentinel as a character, pushing
// gptr past egptr and streaming unbounded heap memory. As an int this
// value is -2 (distinct from EOF == -1 and from any character).
#define _MEAT_NO_DATA_AVAIL 0xFFFFFFFEu

static const std::ios_base::iostate ndabit = std::ios_base::eofbit;

// Polling interval for the default MStream::waitReadable(). Small enough
// that an interactive session feels immediate, large enough that a task
// blocked on it is not spinning.
static constexpr uint32_t MSTREAM_POLL_INTERVAL_MS = 10;

/********************************************************
 * Universal stream
 ********************************************************/

#define SEEK_SET  0
#define SEEK_CUR  1
#define SEEK_END  2

#define SA0 0b00001111
#define SA1 0b00011111
#define SA2 0b00101111
#define SA3 0b00111111
#define SA4 0b01001111
#define SA5 0b01011111
#define SA6 0b01101111
#define SA7 0b01111111
#define SA8 0b10001111
#define SA9 0b10011111
#define SA10 0b10101111
#define SA11 0b10111111
#define SA12 0b11001111
#define SA13 0b11011111
#define SA14 0b11101111
#define SA15 0b11111111
// SA for TCP:
// TCP_NON_BLOCKING = clear bit 4
// TCP_BLOCKING = set bit 4
// TCP_CLENT_SOCKET = clear bit 5
// TCP_SERVER_SOCKET = set bit 5


// Where a CBM relative file keeps its record bytes (D64-family side sectors, a
// P00 .r00 file, ...). Declared here, not in media/file/rel.h, because
// MStream::relStorage() returns one; RELMStream layers the record semantics
// on top (media/file/rel.h).
class RELStorage {
public:
    virtual ~RELStorage() = default;
    virtual uint32_t size() = 0;                                        // bytes of record data
    virtual uint32_t readAt(uint32_t off, uint8_t* buf, uint32_t n) = 0;
    virtual uint32_t writeAt(uint32_t off, const uint8_t* buf, uint32_t n) = 0;
    virtual uint8_t  grow(uint32_t new_size) = 0;   // ST_OK, or the CBM status (52/72/26); new bytes unspecified unless fillsNewRecords()
    virtual bool     writable() = 0;
    // True when grow() itself writes every new record as $FF then zeros, so
    // RELMStream need not write the fill a second time.
    virtual bool     fillsNewRecords() const { return false; }
};

/********************************************************
 * Universal stream
 ********************************************************/
// enable_shared_from_this lets a stream hand out objects (RELStorage) that keep it
// alive; it only works for a stream owned by a shared_ptr.
class MStream : public std::enable_shared_from_this<MStream>
{
protected:
    uint32_t _size = 0;
    uint32_t _position = 0;
    uint8_t _load_address[2] = {0, 0};
    uint8_t _error = 0;

    // Generic track/sector state: when this stream's url points at a
    // directory, each file entry acts as a "track". Used by the default
    // seekBlock()/seekSector() implementation below.
    std::string _trackDirUrl;
    uint16_t _openTrack = 0;

    // Opens the file for the given track (1-based), closing whatever track
    // file is currently open if it differs. Leaves the file open on success
    // since callers typically seek within it immediately after.
    bool openTrack( uint16_t track );

public:
    MStream(std::string path) {
        url = path;
        //Debug_printv("url[%s]", url.c_str());
    };
    virtual ~MStream() {
        //Debug_printv("dstr url[%s]", url.c_str());
    };

    std::ios_base::openmode mode;
    std::string url = "";

    bool has_subdirs = true;
    size_t block_size = 256;

    virtual std::unordered_map<std::string, std::string> info() {
        return {};
    }

    virtual uint32_t size() {
        return _size;
    };

    // True when size() is only an estimate (e.g. a disk directory block count)
    // and the real end is found by reading the block chain until it ends.
    // MMediaStream::read() then lets readFile() find the end instead of
    // stopping at _size, and callers that must not trust the size (HTTP
    // Content-Length, read loops) can fall back to streaming until EOF.
    virtual bool sizeIsEstimate() { return false; };

    // Declare the extent of a stream that cannot work it out for itself. A
    // media stream opened with NO entry selected (direct access, "#") is the
    // raw container, and nothing sets _size for that view -- which leaves
    // eos() true from the first byte, so a reader stops refilling almost
    // immediately. Only the opener knows the container's real length.
    void setSize(uint32_t size) {
        _size = size;
    };

    // Bound the connect this stream will make, in milliseconds; 0 (the
    // default) leaves it unbounded, which is what every stream did before.
    // Must be called BEFORE open() -- a connecting stream obtains and connects
    // its session inside open(), so afterwards there is nothing left to bound.
    //
    // A no-op virtual here rather than a cast at the call site: the dial path
    // holds a shared_ptr<MStream> and this build has no RTTI, so it cannot
    // narrow to the concrete stream to ask. Streams that do not connect to
    // anything correctly ignore it.
    virtual void setConnectTimeout(uint32_t ms) { (void)ms; };

    // Enable native UTF-8 passthrough (no PETSCII conversion) for command/query
    // streams opened by an IEC drive with UTF8:1 active.
    virtual void setUtf8Mode(bool on) { (void)on; };

    // Relative-file access. A stream whose selected entry is a CBM REL file
    // reports its record length and hands out the storage RELMStream layers
    // its record semantics on; everything else answers 0 / nullptr.
    virtual uint8_t relRecordLength() { return 0; }
    virtual std::unique_ptr<RELStorage> relStorage() { return nullptr; }

    // Track and sector of the first block of the selected entry of a disk
    // image; false for any other stream.
    virtual bool startBlock(uint8_t& track, uint8_t& sector) { (void)track; (void)sector; return false; }

    // CBM name (UTF-8) in a P00 container's header; false for any other stream.
    virtual bool x00Header(std::string& name) { (void)name; return false; }

    virtual uint32_t available() {
        if ( _position > _size )
            return 0;

        return _size - _position;
    };

    // Blocks until at least one byte can be read, the stream closes, or
    // timeout_ms elapses. Returns true only when data is available.
    //
    // The default polls available(), which is correct for every stream and
    // cheap enough for the ones that are not sockets. A stream that can do
    // better -- a socket that could select(), an SSH channel with its own
    // non-blocking read -- overrides it.
    //
    // Exists because the modem multiplexes terminal input against a
    // connection and must not reach past MStream to the underlying fd.
    virtual bool waitReadable(uint32_t timeout_ms) {
        uint32_t waited = 0;
        for (;;)
        {
            // A closed stream will never become readable. Returning false at
            // once stops a caller from spinning until its own deadline.
            if (!isOpen())
                return false;

            if (available() > 0)
                return true;

            if (waited >= timeout_ms)
                return false;

            uint32_t slice = MSTREAM_POLL_INTERVAL_MS;
            if (slice > timeout_ms - waited)
                slice = timeout_ms - waited;
            if (slice == 0)
                slice = 1;

#ifdef ESP_PLATFORM
            vTaskDelay(pdMS_TO_TICKS(slice));
#elif defined(MEATLOAF_FS)
            return false;
#else
            std::this_thread::sleep_for(std::chrono::milliseconds(slice));
#endif
            waited += slice;
        }
    };

    virtual uint32_t position() {
        return _position;
    }
    virtual bool position( uint32_t p) {
        // Assign before delegating: implementations that override only
        // seek(uint32_t) read _position. But take it back when the seek is
        // refused -- otherwise the stream reports a position it is not at and
        // every later read is attributed to the wrong offset. Same defect, and
        // same fix, as seek(pos, mode).
        uint32_t previous = _position;
        _position = p;
        if ( !seek( _position ) )
        {
            _position = previous;
            return false;
        }
        return true;
    }

    virtual size_t error() {
        return _error;
    }

    // read() answers 0 both at the end of a file and when a transfer breaks off. Whether the
    // `total` bytes read until then are the whole file. Without a size only error() can tell.
    bool isWholeFile(uint32_t total) {
        if (size() == 0 || sizeIsEstimate())
            return error() == 0;

        return total >= size();
    }

    virtual bool eos()  {
        //Debug_printv("_size[%d] _available[%d] _position[%d]", _size, available(), _position);
        if ( available() > 0 )
            return false;
        
        return true;
    }

    virtual void reset() 
    {
        _size = block_size;
        _position = 0;
    };
    
    virtual bool isOpen() = 0;
    virtual bool isBrowsable() { return false; };
    virtual bool isRandomAccess() { return false; };
    virtual bool isNetwork() { return false; }; // Override to true in network stream classes
    // A write on a read/write channel normally throws away the bytes IECFileDevice read ahead of the
    // old reply (iecDrive::write). A stream whose replies are not rebuilt (ws://) answers false.
    virtual bool discardsReadAheadOnWrite() { return true; }

    // Hint that the caller will read this stream sequentially in bulk (e.g.
    // archive extraction reading the whole container forward). Network streams
    // can use this to fetch one continuous response instead of many small
    // range requests. No-op for streams that don't care.
    virtual void setSequentialAccess(bool on) {};

    virtual bool open(std::ios_base::openmode mode) = 0;
    virtual void close() = 0;

    virtual uint32_t read(uint8_t* buf, uint32_t size) = 0;
    virtual uint32_t write(const uint8_t *buf, uint32_t size) = 0;

    virtual bool seek(uint32_t pos, int mode) {
        uint32_t previous = _position;
        if(mode == SEEK_SET) {
            _position = pos;
        }
        else if(mode == SEEK_CUR) {
            _position = _position + pos;
        }
        else {
            _position = _size - pos;
        }
        if( seek( _position ) )
            return true;
        // A refused seek must not leave _position claiming a move that never
        // happened: every later read would then be attributed to an offset
        // the stream is not at, and callers that compare position() against
        // where they wanted to be (the archive layer does, to decide whether
        // its container is aligned) are told a lie they cannot detect.
        _position = previous;
        return false;
    }
    virtual bool seek(uint32_t pos) = 0;

    // For files with a browsable random access directory structure
    // d64, d74, d81, dnp, etc.
    virtual bool seekPath(std::string path) {
        Debug_printv( "path[%s]", path.c_str() );
        return false;
    };


    // Optional BAM-style block allocation hook for writable media streams.
    // Default is unsupported so callers can dispatch without RTTI and still
    // work across every D64-family writable format derived from the same
    // abstraction (D64, D71, D81, DNP, etc.).
    virtual bool setBlockAllocation(uint8_t track, uint8_t sector, bool allocate) {
        (void)track; (void)sector; (void)allocate;
        return false;
    }

    // Walk each files blocks to ensure the BAM accurately reflects the allocation.
    // Correct the BAM if it is not accurate.
    // Make safe for REL and VLIR files.
    virtual bool validateBAM() {
        return false;
    };

    // The CBM type (1 SEQ, 2 PRG, 3 USR, 0 DEL) a file being CREATED in a disk
    // image gets in its directory entry. Media without CBM types ignore it.
    virtual void setWriteFileType(uint8_t cbm_type) { (void)cbm_type; }

    // The CBM type (low three bits of the directory entry) of the file this
    // stream has selected; -1 when the media has no CBM types or no file is
    // selected. An MFile resolved by name carries no type of its own.
    virtual int cbmFileType() { return -1; }

    // A 1581 CBM sub-partition by name: its first and last track, which the
    // "/" command reports in its 02 PARTITION SELECTED answer.
    virtual bool subPartitionTracks(const std::string& name, uint8_t* first, uint8_t* last) {
        (void)name; (void)first; (void)last;
        return false;
    }

    // The V command: rebuild the BAM, answering a CBM status code. Media
    // without a BAM answer 74 (DRIVE NOT READY - this project's "not
    // supported on this file system").
    virtual uint8_t validate() { return 74; }

    // The next free block at or after track/sector, which B-A names in its
    // 65 NO BLOCK answer. false when there is none (or no BAM).
    virtual bool suggestFreeBlock(uint8_t track, uint8_t sector, uint8_t *found_track, uint8_t *found_sector) {
        (void)track; (void)sector; (void)found_track; (void)found_sector;
        return false;
    }

    // For files with no directory structure
    // tap, crt, tar
    virtual std::string seekNextEntry() {
        return "";
    };

    // Generic track/sector access for streams whose url is a browsable
    // directory: track N (1-based) is the Nth file entry, sector is a
    // block_size chunk within that file. Works for any MFile-backed
    // filesystem that supports directory listing (flash, SD, SMB, NFS,
    // TNFS, etc). Media formats with real disk geometry (D64, G64, NIB, ...)
    // override these with their own implementations.
    virtual uint16_t getTrackCount();
    virtual uint16_t getSectorCount( uint16_t track );
    virtual bool seekBlock( uint64_t index, uint8_t offset = 0 );
    virtual bool seekSector( uint8_t track, uint8_t sector, uint8_t offset = 0 );
    virtual bool seekSector( std::vector<uint8_t> trackSectorOffset );

    // Byte offset of a track/sector within the container, or -1 when the
    // medium has no such block.
    //
    // Block commands (B-R/B-W, U1/U2) need this to keep the CHANNEL position
    // in step with the seek. seekSector() cannot report it: when a file is
    // selected, _position is the offset within the FILE, and readFile() calls
    // seekSector() while walking the block chain -- so seekSector() must not
    // touch _position, and the caller has to be told the offset separately.
    virtual int32_t sectorByteOffset( uint8_t track, uint8_t sector ) { return -1; }

// private:

//     // DEVICE
//     friend class FlashMFile;

//     // NETWORK
//     friend class HTTPMFile;
//     friend class TNFSMFile;

//     // SERVICE
//     friend class CSIPMFile;
//     friend class TCPMFile;

//     friend class QRMFile;
};


/********************************************************
 * Cache Options
 ********************************************************/

enum cache_type_t {
    CACHE_NONE = 0,
    CACHE_RAM = 1,
    CACHE_SD = 2,
};

struct CacheOptions {
    cache_type_t store = CACHE_NONE;
    bool force_refresh = false;
};

CacheOptions parse_cache_fragment(const std::string& url);
std::string strip_cache_fragment_from_url(const std::string& url);

/********************************************************
 * Universal file
 ********************************************************/

enum mfile_type_t {
    MFILE_VFS,
    MFILE_CONTAINER,
    MFILE_PROTOCOL,
    MFILE_SERVICE,
    MFILE_OTHER
};

class MFile : public PeoplesUrlParser {
public:
    MFile() {}; // only for local FS!!!
    MFile(std::nullptr_t null) : m_isNull(true) {};
    MFile(std::string path);
    MFile(std::string path, std::string name);
    MFile(MFile* path, std::string name);

    virtual ~MFile() {
        //Debug_printv("~MFile dtor for path[%s]", path.c_str());
        if(sourceFile != nullptr) {
        //     Debug_printv("WARNING: sourceFile null in '%s' destructor. This MFile was obviously not initialized properly!", url.c_str());
        // }
        // else {
            //Debug_printv("Deleting: [%s]", this->url.c_str());
            delete sourceFile;
        }
        
        // Explicitly clear all string members to prevent fragmentation
        media_header.clear();
        media_id.clear();
        media_archive.clear();
        media_image.clear();
        
        // Shrink to fit to release memory
        media_header.shrink_to_fit();
        media_id.shrink_to_fit();
        media_archive.shrink_to_fit();
        media_image.shrink_to_fit();
        
        //Debug_printv("dtor path[%s]", path.c_str());
    };

    mfile_type_t type = MFILE_VFS;

    // Entries under this file come from CBM DOS media. Names, media_header and
    // media_id are UTF-8 here as everywhere else in Meatloaf - the conversion
    // to PETSCII happens once, at the IEC boundary in iecChannelHandlerDir -
    // but two things about the C64 listing still depend on the origin:
    //   - `extension` is already a CBM type field (from decodeType()), so the
    //     DIR/PRG synthesis must not run;
    //   - a CBM name may hold graphics characters, which are U+E0xx in UTF-8
    //     and round-trip exactly through toPETSCII2(). Running them through
    //     U8Char::encodeACE() first would punycode them to "xn--..." instead.
    // This was called isPETSCII when the names really were PETSCII in memory,
    // and got read off the wrong object twice while it was.
    bool isCBM = false;
    bool isWritable = false;
    std::string media_header;
    std::string media_id;
    std::string media_archive;
    std::string media_image;
    std::string media_dir;
    uint8_t media_partition = 0;
    uint16_t media_blocks_free = 0;
    uint16_t media_block_size = 256;

    bool operator!=(std::nullptr_t ptr);

    // bool copyTo(MFile* dst);

    // Free text the console ls prints after the name (a cast:// player's model); empty for most.
    virtual std::string listNote() { return ""; }

    // has to return OPENED stream
    virtual std::shared_ptr<MStream> getSourceStream(std::ios_base::openmode mode=std::ios_base::in);
    virtual std::shared_ptr<MStream> getDecodedStream(std::shared_ptr<MStream> src) = 0;
    virtual std::shared_ptr<MStream> createStream(std::ios_base::openmode) { return nullptr; };
    // Create this path as a new CBM relative file with the given record length
    // and return a record stream over it; nullptr where the media cannot hold
    // one or the name already exists.
    virtual std::shared_ptr<MStream> createRelStream(uint8_t record_length) { return nullptr; }
    // A link called name in this directory pointing at target (CFS LNK).
    // Returns a CBM status: 31 where the media has no links.
    virtual uint8_t makeLink(std::string name, std::string target) { return 31; }

    virtual bool format(std::string header_info) { return false; };

    MFile* cd(std::string newDir);
    MFile* cdParent(std::string = "");
    MFile* cdLocalParent(std::string);
    MFile* cdRoot(std::string);
    MFile* cdLocalRoot(std::string);

    virtual bool isDirectory() {
        //Debug_printv("isDirectory path[%s] is_dir[%d]", path.c_str(), is_dir);
        if (is_dir != -1)
            return is_dir == 1;

        if (sourceFile == nullptr)
        {
            Debug_printv("null sourceFile for path[%s]", path.c_str());
            return true;
        }

        //Debug_printv("pathInStream[%s] sourcePathInStream[%s]", pathInStream.c_str(), sourceFile->pathInStream.c_str());
        if (pathInStream.empty() || pathInStream == "/")
            return true;
        else
            return false;
    };
    virtual bool rewindDirectory() { return false; };
    //virtual bool rewindDirectory(std::string filter = "", std::string sort = "") { return false; };
    virtual MFile* getNextFileInDir() { return nullptr; };

    // Bulk single-pass extraction of a container's entries (archives). onEntry
    // is invoked per regular-file entry with its name, size, and a read()
    // function that streams that entry's raw bytes. Containers that support it
    // (ArchiveMFile) override this; the default is a no-op returning false so
    // callers can fall back. See ArchiveMFile::extractAll for the rationale
    // (one shared stream, HTTP-safe, no per-entry reopen).
    virtual bool extractAll(const std::function<bool(const std::string &name, uint32_t size,
                            const std::function<uint32_t(uint8_t *, uint32_t)> &read)> &onEntry) { return false; };

    virtual bool mkDir() { return false; };
    // The CBM status behind a failed mkDir()/rmDir() when the filesystem knows
    // one (31 no directories here, 72 disk full ...); 0 when it does not.
    uint8_t last_status = 0;
    virtual bool rmDir() { return false; };
    // L (lock/unlock) and R-H (rename the disk header): media with a CBM
    // directory override these; everything else has nothing to lock or name.
    virtual bool toggleLock() { return false; };
    virtual bool setDiskName(std::string name) { (void)name; return false; };
    virtual bool exists();
    // Default: pathInStream empty means this MFile IS the container/file
    // itself (isDirectory() reports true above so it can be browsed, but on
    // whatever backend it lives on it's one ordinary file). Try deleting the
    // real underlying entity via its url. Harmless no-op-that-fails for
    // remote/synthetic URLs (::remove() just returns nonzero), and any
    // subclass with real delete semantics of its own already overrides this.
    // On a network path ::remove() cannot reach "smb://...", so the file is
    // deleted through its own scheme's filesystem (the raw resolver).
    virtual bool remove();
    virtual bool rename(std::string dest) { return false; };
    virtual time_t getLastWrite() { return 0; };
    virtual time_t getCreationTime() { return 0; };
    virtual uint64_t getAvailableSpace();
    // Forget the cached flash free-space figure; call after anything that
    // writes, removes or renames on the flash filesystem.
    static void flashSpaceChanged();

    // Filename to use when saving this file locally (e.g. `wget`). Defaults
    // to the URL-derived name; filesystems that can learn a more accurate
    // name after the transfer starts (e.g. HTTP Content-Disposition) override
    // this instead of touching `name`, which must stay in sync with `path`.
    virtual std::string getDownloadFilename() { return name; }

    virtual uint32_t blocks() {
        //Debug_printv("size[%d] media_block_size[%d]", size, media_block_size);
        if ( size > 0 && size < media_block_size )
            return 1;
        else
            return ( size / media_block_size );
    }

    virtual bool isText() {
        return mstr::isText(extension);
    }

    virtual std::string fullUrl() const {
        std::string u = url;
        if (!pathInStream.empty() && pathInStream != "/") {
            bool uEnds = mstr::endsWith(u, "/");
            bool pStarts = mstr::startsWith(pathInStream, "/");
            if (!uEnds && !pStarts)
                u += '/';
            else if (uEnds && pStarts)
                u.pop_back();
            u += pathInStream;
        }
        return u;
    }


    MFile* sourceFile = nullptr;
    std::string pathInStream;

    uint32_t size = 0;
    //uint32_t _exists = true;
    int is_dir = -1;   // -1 = unknown, 0 = false, 1 = true
    int is_hidden = 0; // 0 = false, 1 = true

    void dump() {
        static int index = 0;
        printf("index[%d] url[%s][%s][%d]\r\n", index, url.c_str(), pathInStream.c_str(), type);
        index++;
        if ( sourceFile != nullptr )
            sourceFile->dump();
        index--;
    }

protected:
    bool m_isNull;

    std::string buildRequestUrl() const;
    bool isCacheEnabled(std::ios_base::openmode mode) const;
    bool isCacheForceRefresh() const;
    std::shared_ptr<MStream> openStreamWithCache(
        const std::string& requestUrl,
        std::ios_base::openmode mode,
        const std::function<std::shared_ptr<MStream>(const std::string&, std::ios_base::openmode)>& opener,
        const CacheOptions* overrideFlags = nullptr);

friend class MFSOwner;
};


/********************************************************
 * Filesystem instance
 * it knows how to create a MFile instance!
 ********************************************************/

class MFileSystem {
public:
    MFileSystem(const char* symbol);
    virtual ~MFileSystem() = 0;

    bool isRootFS = false;
    bool vdrive_compatible = false;
    std::string service_type;   // DNS-SD service type

    virtual bool handles(std::string path) = 0;
    virtual MFile* getFile(std::string path) = 0;

    virtual bool mount() { return true; }
    virtual bool umount() { return true; }

    bool isMounted() {
        return _is_mounted;
    }

    // Determine file type by file contents
    static std::string byContent(const char* header) 
    {
        std::string extension;

        // Determine file type by file header
        // https://en.wikipedia.org/wiki/List_of_file_signatures
        if ( mstr::startsWith(header, "\x04\x01") ||
             mstr::startsWith(header, "\x08\x01") )
            extension = ".prg";
        else if ( mstr::startsWith(header, "C64File") )
            extension = ".p00";
        else if ( mstr::startsWith(header, "C64-TAPE-RAW") )
            extension = ".tap";
        else if ( mstr::startsWith(header, "CUTE32-HIRES") )
            extension = ".htap";
        else if ( mstr::startsWith(header, "C64 tape image file") )
            extension = ".t64";
        else if ( mstr::startsWith(header, "tapecartImage") )
            extension = ".tcrt";
        else if ( mstr::startsWith(header, "C64 CARTRIDGE\x20\x20\x20") )
            extension = ".crt";
        else if ( mstr::startsWith(header, "GCR-1541") )
            extension = ".g64";
        else if ( mstr::startsWith(header, "GCR-1571") )
            extension = ".g71";
        else if ( mstr::startsWith(header, "MFM-1581") )
            extension = ".g81";
        else if ( mstr::startsWith(header, "MNIB-1541-RAW") )
            extension = ".nib";
        else if ( mstr::startsWith((header + 1), "MNIB-1541-RAW") )
            extension = ".nbz";
        else if ( mstr::startsWith(header, "P64-1541") )
            extension = ".p64";
        else if ( mstr::startsWith(header, "P64-1581") )
            extension = ".p81";
        else if ( mstr::startsWith(header, "SCP") )
            extension = ".scp";

        if ( mstr::startsWith(header, "\x00\x60") )
            extension = ".koa";
        else if ( mstr::startsWith(header, "PSID") )
            extension = ".psid";


        else if ( mstr::startsWith(header, "PK\x03\x04") ||
                  mstr::startsWith(header, "PK\x05\x06") ||
                  mstr::startsWith(header, "PK\x07\x08") )
            extension = ".zip";
        else if ( mstr::startsWith(header, "Rar!\x1A\x07"))
            extension = ".rar";

        return extension;
    }

    // Determine file type by file size
    static std::string bySize(size_t size) 
    {
        std::string extension;

        switch(size) {
            case 174848: // 35 tracks no errors
            case 175531: // 35 w/ errors
            case 196608: // 40 tracks no errors
            case 197376: // 40 w/ errors
            case 205312: // 42 tracks no errors
            case 206114: // 42 w/ errors
                extension = ".d64";
                break;

            case 349696: // 70 tracks no errors
            case 351062: // 70 w/ errors
                extension = ".d71";
                break;

            case 533248:
                extension = ".d80";
                break;

            case 819200:  // 80 tracks no errors
            case 822400:  // 80 w/ errors
            case 829440:  // 81 tracks no errors
                extension = ".d81";
                break;

            case 1066496:
                extension = ".d82";
                break;

            case 1392640: // 136 sectors per track (deprecated)
            case 1474560: // 144 sectors per track
                extension = ".d8b";
                break;

            case 5013504: // D9060
            case 7520256: // D9090
                extension = ".d90";
                break;

            case 10003: // Koala image
                extension = ".koa";
                break;

            default:
                break;
        }

        return extension;
    }

    static bool isIgnored(const char* ext)
    {
        std::vector<std::string> ignored = { ".prg", ".php" };
        for ( const auto &e : ignored )
        {
            if ( mstr::endsWith(ext, e.c_str(), false) )
                return true;
        }
        return false;
    }

    static bool byExtension(const char* ext, std::string fileName) {
        return mstr::endsWith(fileName, ext, false);
    }

    static bool byExtension(const std::vector<std::string> &ext, std::string fileName, bool wildcard = false) {
        if ( fileName.size() )
        {
            // exclude hidden files/folders
            if (fileName[0] == '.')
                return false;

            std::string extension;
            if ( fileName.find(".") != std::string::npos )
                extension = fileName.substr(fileName.find_last_of("."));
            else
                return false;

            if ( isIgnored(extension.c_str()))
                return false;

            for ( const auto &e : ext )
            {
                //Debug_printv("comparing [%s][%s] to [%s] wildcard[%d]", fileName.c_str(), extension.c_str(), e.c_str(), wildcard);
                if ( wildcard )
                {
                    if ( mstr::compare(extension, e, false) )
                        return true;
                }
                else
                {
                    if ( mstr::endsWith(extension, e.c_str(), false) )
                        return true;
                }
            }
        }

        return false;
    }

protected:
    const char* symbol = nullptr;
    bool _is_mounted = false;

    friend class MFSOwner;
};


/********************************************************
 * MFile factory
 ********************************************************/

class MFSOwner {
public:
    static std::vector<MFileSystem*> availableFS;
    static std::vector<MFileSystem*> availableOther;

    static MFile* File(std::string name, bool default_fs = false);
    // Fast-loader raw-name lookup in a container: the last path component is a
    // literal directory-entry name, so a leading ':' must survive the CBM "/:"
    // path cleanup (Fishbomb Side B entry 34 is ": .'-...").
    static MFile* FileRawName(std::string name);
    static MFile* File(std::shared_ptr<MFile> file);
    static MFile* File(MFile* file);
    //static MFile* SourceFile(MFile* file);
    static MFile* NewFile(std::string name);

    static bool Copy(std::string source, std::string destination);

    static MFileSystem* scanPathLeft(std::vector<std::string> paths, std::vector<std::string>::iterator &pathIterator);

    static std::string existsLocal( std::string path );
    static MFileSystem* findParentFS(std::vector<std::string>::iterator &begin, std::vector<std::string>::iterator &pathIterator);

    // Drop cached .config lookups so a just-created/edited .config takes
    // effect immediately instead of after the cache TTL.
    static void invalidateConfigCache();


    static bool mount(std::string name);
    static bool umount(std::string name);
};

/********************************************************
 * Meat namespace, standard C++ buffers and streams
 ********************************************************/

namespace Meat {
    struct _Unique_mf {
        typedef std::unique_ptr<MFile> _Single_file;
    };

    // Creates a unique_ptr<MFile> for a given url

    /**
    *  @brief  Creates a unique_ptr<MFile> instance froma given url
    *  @param  url  The url to the file.
    *  @return  @c unique_ptr<MFile>
    */
    template<class MFile>
        typename _Unique_mf::_Single_file
        New(std::string url) {
            return std::unique_ptr<MFile>(MFSOwner::File(url));
        }

    /**
    *  @brief  Creates a unique_ptr<MFile> instance froma given url
    *  @param  url  The url to the file.
    *  @return  @c unique_ptr<MFile>
    */
    template<class MFile>
        typename _Unique_mf::_Single_file
        New(const char* url) {
            return std::unique_ptr<MFile>(MFSOwner::File(std::string(url)));
        }

    /**
    *  @brief  Creates a unique_ptr<MFile> instance from a given MFile
    *  @param  file  The url to the file.
    *  @return  @c unique_ptr<MFile>
    */
    template<class MFile>
        typename _Unique_mf::_Single_file
        New(MFile* mFile) {
            return std::unique_ptr<MFile>(MFSOwner::File(mFile->url));
        }

    /**
    *  @brief  Wraps MFile* into unique_ptr<MFile> so it closes itself as required
    *  @param  file  The url to the file.
    *  @return  @c unique_ptr<MFile>
    */
    template<class MFile>
        typename _Unique_mf::_Single_file
        Wrap(MFile* file) {
            return std::unique_ptr<MFile>(file);
        }

}


/********************************************************
 * Utility implementations
 ********************************************************/

// class FileBroker {
//     //static std::unordered_map<std::string, MFile*> file_repo;
//     static std::unordered_map<std::string, MFile*> file_repo;
// public:
//     static MFile* obtain(std::string url) {
//         if(file_repo.find(url)!=file_repo.end())
//         {
//             Debug_printv("Reusing Existing MFile url[%s]", url.c_str());
//             return file_repo.at(url);
//         }

//         return nullptr;
//     }

//     static void add(std::string url, MFile* newFile) {
//         file_repo.insert(std::make_pair(url, newFile));
//     }

//     static void dispose(std::string url) {
//         if(file_repo.find(url)!=file_repo.end()) {
//             auto toDelete = file_repo.at(url);
//             file_repo.erase(url);
//             delete toDelete;
//         }
//         Debug_printv("streams[%d]", file_repo.size());
//     }

//     static void validate() {
        
//     }

//     static void clear() {
//         // std::for_each(file_repo.begin(), file_repo.end(), [](auto& pair) {
//         //     delete pair.second;
//         // });
//         file_repo.clear();
//     }
// };

// class StreamBroker {
//     static std::unordered_map<std::string, std::shared_ptr<MStream>> stream_repo;
// public:
//     template<class T> static std::shared_ptr<T> obtain(std::string url, std::ios_base::openmode mode) 
//     {
//         //Debug_printv("streams[%d] url[%s]", stream_repo.size(), url.c_str());

//         // obviously you have to supply sourceFile.url to this function!
//         if(stream_repo.find(url)!=stream_repo.end())
//         {
//             Debug_printv("Reusing Existing Stream url[%s]", url.c_str());
//             return stream_repo.at(url);
//         }

//         // create and add stream to broker if not found
//         Debug_printv("Creating New Stream url[%s]", url.c_str());
//         auto newFile = MFSOwner::File(url);

//         std::shared_ptr<T> newStream = newFile->createStream(mode);

//         if ( newStream != nullptr )
//         {
//             // Are we at the root of the filesystem?
//             if ( newFile->pathInStream == "")
//             {
//                 Debug_printv("ROOT FILESYSTEM... CACHING [%s]", url.c_str());
//                 stream_repo.insert(std::make_pair(url, newStream));
//             }
//             else
//             {
//                 Debug_printv("SINGLE FILE... DON'T CACHE [%s]", url.c_str());
//             }
            
//             return newStream;
//         }

//         delete newFile;
//         return nullptr;
//     }

//     static std::shared_ptr<MStream> obtain(std::string url, std::ios_base::openmode mode) {
//         return obtain<MStream>(url, mode);
//     }

//     static void dispose(std::string url) {
//         if(stream_repo.find(url)!=stream_repo.end()) {
//             auto toDelete = stream_repo.at(url);
//             stream_repo.erase(url);
//             //delete toDelete;
//         }
//         Debug_printv("streams[%d]", stream_repo.size());
//     }

//     static void validate() {
        
//     }

//     static void clear() {
//         // std::for_each(file_repo.begin(), file_repo.end(), [](auto& pair) {
//         //     delete pair.second;
//         // });
//         stream_repo.clear();
//     }
// };

#endif // MEATLOAF_FILE
