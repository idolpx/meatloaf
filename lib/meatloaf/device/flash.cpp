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

#include "flash.h"

#include <sys/stat.h>
#include <unistd.h>
#include <sstream>
#include <iomanip>
#include <errno.h>

#include <esp_heap_caps.h>

#include "meatloaf.h"
#include "../../../include/debug.h"
#include "peoples_url_parser.h"
#include "private_files.h"
#include "string_utils.h"

static inline void *psram_malloc(size_t sz) {
    void *p = heap_caps_malloc(sz, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : malloc(sz);
}


/********************************************************
 * MFile implementations
 ********************************************************/

bool FlashMFile::pathValid(std::string path)
{
    std::string fullPathStr = fullPath();
    auto apath = fullPathStr.c_str();
    while (*apath) {
        const char *slash = strchr(apath, '/');
        if (!slash) {
            if (strlen(apath) >= FILENAME_MAX) {
                // Terminal filename is too long
                return false;
            }
            break;
        }
        if ((slash - apath) >= FILENAME_MAX) {
            // This subdir name too long
            return false;
        }
        apath = slash + 1;
    }

    return true;
}

bool FlashMFile::isDirectory()
{
    if (is_dir > -1) return is_dir;
    //Debug_printv("path[%s]", path.c_str());
    if(path=="/" || path.empty())
        return true;

    struct stat info;
    if (stat(fullPath().c_str(), &info) != 0)
        return false;
    return S_ISDIR(info.st_mode);
}


std::shared_ptr<MStream> FlashMFile::getSourceStream(std::ios_base::openmode mode)
{
    std::string full_path = fullPath();

    std::shared_ptr<MStream> istream = std::make_shared<FlashMStream>(full_path, mode);
    //auto istream = StreamBroker::obtain<FlashMStream>(full_path, mode);
    //Debug_printv( ANSI_CYAN_BOLD_HIGH_INTENSITY "basepath[%s] path[%s] pathInStream[%s] mode[%d]", basepath.c_str(), path.c_str(), pathInStream.c_str(), mode);
    istream->open(mode);
    return istream;
}

std::shared_ptr<MStream> FlashMFile::getDecodedStream(std::shared_ptr<MStream> is) {
    return is; // we don't have to process this stream in any way, just return the original stream
}

std::shared_ptr<MStream> FlashMFile::createStream(std::ios_base::openmode mode)
{
    std::string full_path = basepath + path;
    std::shared_ptr<MStream> istream = std::make_shared<FlashMStream>(full_path, mode);
    return istream;
}

time_t FlashMFile::getLastWrite()
{
    struct stat info;
    stat(fullPath().c_str(), &info);

    time_t ftime = info.st_mtime; // Time of last modification
    return ftime;
}

time_t FlashMFile::getCreationTime()
{
    struct stat info;
    stat(fullPath().c_str(), &info);

    time_t ftime = info.st_ctime; // Time of last status change
    return ftime;
}

bool FlashMFile::mkDir()
{
    if (m_isNull) {
        return false;
    }
    int rc = mkdir(fullPath().c_str(), ALLPERMS);
    flashSpaceChanged();
    return (rc==0);
}

bool FlashMFile::rmDir()
{
    if (m_isNull) {
        return false;
    }
    int rc = rmdir(fullPath().c_str());
    flashSpaceChanged();
    return (rc==0);
}

bool FlashMFile::exists()
{
    if (m_isNull) {
        return false;
    }
    if (path=="/" || path=="") {
        return true;
    }

    struct stat st;
    int i = stat(fullPath().c_str(), &st);

    //Debug_printv( "exists[%d] fullpath[%s]", (i==0), fullPath().c_str() );
    return (i == 0);
}


bool FlashMFile::remove() {
    // musi obslugiwac usuwanie plikow i katalogow!
    if(path.empty())
        return false;

    int rc = ::remove( fullPath().c_str() );
    flashSpaceChanged();
    if (rc != 0) {
        //Debug_printv("remove: rc=%d path=`%s`\r\n", rc, path.c_str());
        return false;
    }

    return true;
}


bool FlashMFile::rename(std::string pathTo) {
    if(pathTo.empty())
        return false;

    pathTo = basepath + pathToFile() + pathTo;
    Debug_printv("from[%s] to[%s]", fullPath().c_str(), pathTo.c_str());
    // Under another name a private key could be read.
    if (isPrivateKeyPath(fullPath()) || isPrivateKeyPath(pathTo) || folderHoldsPrivateKey(fullPath()) ||
        folderMovePlantsPrivateKey(fullPath(), pathTo))
        return false;
    int rc = ::rename( fullPath().c_str(), pathTo.c_str() );
    flashSpaceChanged();
    if (rc != 0) {
        return false;
    }
    return true;
}


void FlashMFile::openDir(std::string path) 
{
    if (!isDirectory()) {
        // Clear the handle too, not just the flag: callers guard on `dir`
        // being non-NULL, and leaving a stale or uninitialised value here is
        // what turned a missing directory into a rewinddir() crash.
        dir = nullptr;
        dirOpened = false;
        return;
    }
    
    // Debug_printv("path[%s]", apath.c_str());
    if(path.empty()) {
        dir = opendir( "/" );
    }
    else {
        dir = opendir( path.c_str() );
    }

    dirOpened = true;
    if ( dir == NULL ) {
        dirOpened = false;
    }
    // else {
    //     // Skip the . and .. entries
    //     struct dirent* dirent = NULL;
    //     dirent = readdir( dir );
    //     dirent = readdir( dir );
    // }
}


void FlashMFile::closeDir() 
{
    if(dirOpened) {
        closedir( dir );
        dir = nullptr;   // closedir() frees it; don't leave it dangling
        dirOpened = false;
    }
}


bool FlashMFile::rewindDirectory()
{
    openDir(fullPath());

    if (dir != NULL)
        rewinddir( dir );

    return (dir != NULL);
}


MFile* FlashMFile::getNextFileInDir()
{
    // Debug_printv("base[%s] path[%s]", basepath.c_str(), path.c_str());
    if (!dirOpened)
        rewindDirectory();

    if(dir == nullptr)
        return nullptr;

    // Debug_printv("before readdir(), dir not null:%d", dir != nullptr);
    struct dirent* dirent = NULL;
    dirent = readdir( dir );
    if ( dirent != NULL )
    {
        //Debug_printv("path[%s] name[%s]", this->path.c_str(), dirent->d_name);
        std::string entry_name = this->path + ((this->path == "/") ? "" : "/") + std::string(dirent->d_name);

        auto file = new FlashMFile(entry_name, FlashMFile::listing_tag{});

        // readdir() already says whether this is a directory; only a file
        // needs a stat(), for its size. DT_UNKNOWN (a filesystem that does
        // not fill d_type) falls back to one stat() for both.
        file->size = 0;
        file->is_dir = 0;
        if ( dirent->d_type == DT_DIR ) {
            file->is_dir = 1;
        }
        else {
            struct stat info;
            if ( stat( entry_name.c_str(), &info ) == 0 ) {
                if ( S_ISDIR(info.st_mode) )
                    file->is_dir = 1;
                else
                    file->size = info.st_size;
            }
        }

        if ( dirent->d_name[0] == '.')
            file->is_hidden = 1;

        return file;
    }
    else
    {
        closeDir();
        return nullptr;
    }
}


bool FlashMFile::readEntry( std::string filename )
{
    std::string apath = basepath + pathToFile();
    if (apath.empty()) {
        apath = "/";
    }

    Debug_printv( "path[%s] filename[%s] size[%d]", apath.c_str(), filename.c_str(), filename.size());

    DIR* d = opendir( apath.c_str() );
    if(d == nullptr)
        return false;

    // Read Directory Entries
    if ( filename.size() > 0 )
    {
        struct dirent* dirent = NULL;
        bool found = false;
        bool wildcard =  ( mstr::contains(filename, "*") || mstr::contains(filename, "?") );
        while ( (dirent = readdir( d )) != NULL )
        {
            std::string entryFilename = dirent->d_name;

            Debug_printv("path[%s] filename[%s] entry.filename[%.16s]", apath.c_str(), filename.c_str(), entryFilename.c_str());

            // Read Entry From Stream
            if ( dirent->d_type != DT_DIR ) // Only want to match files not directories
            {
                if ( mstr::compareFilename(entryFilename, filename, wildcard) )
                {
                    found = true;
                }

                if ( found )
                {
                    //resetURL(apath + "/" + entryFilename);
                    if ( apath != "/" )
                        apath += "/";
                    
                    resetURL(apath + entryFilename, true);
                    //Debug_printv( "Found! file[%s] url[%s]", name.c_str(), url.c_str() );
                    //_exists = true;
                    closedir( d );
                    return true;
                }
            }
        }

        Debug_printv( "Not Found! file[%s]", filename.c_str() );
    }

    closedir( d );
    return false;
}



/********************************************************
 * MStream implementations
 ********************************************************/

bool FlashMStream::open(std::ios_base::openmode mode) {
    if(isOpen())
        return true;

    //Debug_printv("trying to open flash fs [%s] mode[%d]", url.c_str(), mode);
    if(mode == std::ios_base::in)
        handle->obtain(url, "r");
    else if(mode == std::ios_base::out) {
        //Debug_printv("ok, we are in write mode!");
        handle->obtain(url, "w");
    }
    else if(mode == std::ios_base::app)
        handle->obtain(url, "a");
    else if(mode == (std::ios_base::in | std::ios_base::out))
        handle->obtain(url, "r+");
    else if(mode == (std::ios_base::in | std::ios_base::app))
        handle->obtain(url, "a+");
    else if(mode == (std::ios_base::in | std::ios_base::out | std::ios_base::trunc))
        handle->obtain(url, "w+");
    else if(mode == (std::ios_base::in | std::ios_base::out | std::ios_base::app))
        handle->obtain(url, "a+");

    if (!isOpen())
        return false;

    // The below code will definitely destroy whatever open above does, because it will move the file pointer
    // so I just wrapped it to be called only for in
    if( mode==std::ios_base::in || (mode==(std::ios_base::in|std::ios_base::out))) {
        //Debug_printv("IStream: past obtain");
        // Set file size
        fseek(handle->file_h, 0, SEEK_END);
        //Debug_printv("IStream: past fseek 1");
        _size = ftell(handle->file_h);
        _position = 0;
        //Debug_printv("IStream: past ftell");
        fseek(handle->file_h, 0, SEEK_SET);
        //Debug_printv("IStream: past fseek 2");
    }

    return true;
};

void FlashMStream::close() {
    // fclose() writes out what is still buffered, so a full card or a dead
    // card reports here; error() is how a writer learns of it.
    if(isOpen() && !handle->dispose()) _error = EIO;
    // LittleFS commits a file's blocks at close, so the free-space figure
    // changes here, not only in write().
    if (m_wrote) {
        MFile::flashSpaceChanged();
        m_wrote = false;
    }
};

uint32_t FlashMStream::read(uint8_t* buf, uint32_t size) {
    if (!isOpen() || !buf) {
        Debug_printv("Not open");
        return 0;
    }

    uint32_t count = 0;
    
    if ( size > 0 )
    {
        if ( size > available() )
            size = available();

        count = fread((void*) buf, 1, size, handle->file_h );
        // Debug_printv("count[%d]", count);
        // auto hex = mstr::toHex(buf, count);
        // Debug_printv("[%s]", hex.c_str());
        _position += count;
    }

    return count;
};

uint32_t FlashMStream::write(const uint8_t *buf, uint32_t size) {
    if (!isOpen() || !buf) {
        Debug_printv("Not open");
        return 0;
    }

    //Debug_printv("buf[%02X] size[%lu]", buf[0], size);

    // buffer, element size, count, handle
    uint32_t count = fwrite((void*) buf, 1, size, handle->file_h );
    _position += count;
    m_wrote = true;
    MFile::flashSpaceChanged();
    // _size is taken at open, and read() caps at it: a file opened "w+" (or
    // grown past its old end) would otherwise read back 0 bytes of what was
    // just written. A format reads the BAM back while writing the image.
    if (_position > _size)
        _size = _position;

    //Debug_printv("count[%lu] position[%lu]", count, _position);
    return count;
};


bool FlashMStream::seek(uint32_t pos) {
    // Debug_printv("pos[%d]", pos);
    if (!isOpen()) {
        Debug_printv("Not open");
        return false;
    }
    _position = pos;
    return ( fseek( handle->file_h, pos, SEEK_SET ) ) ? false : true;
};

bool FlashMStream::isOpen() {
    // Debug_printv("Inside isOpen, handle notnull:%d", handle != nullptr);
    auto temp = handle != nullptr && handle->file_h != nullptr;
    // Debug_printv("returning");
    return temp;
}

/********************************************************
 * FlashHandle implementations
 ********************************************************/


FlashHandle::~FlashHandle() {
    dispose();
}

bool FlashHandle::dispose() {
    //Debug_printv("file_h[%d]", file_h);
    bool ok = true;
    if (file_h != nullptr) {

        // On Windows fclose() returns 0 even when its last write fails, so flush first
        ok = fflush( file_h ) == 0;
        ok = fclose( file_h ) == 0 && ok;
        file_h = nullptr;
        // rc = -255;
    }
    return ok;
}

void FlashHandle::obtain(std::string m_path, std::string mode) {

    // Every MFile on flash opens here: the console, a LOAD or SAVE from the C64, a copy.
    if (isPrivateKeyPath(m_path)) {
        Debug_printv("private key file refused path[%s]", m_path.c_str());
        errno = EACCES;
        return;
    }

    //Debug_printv("*** Atempting opening flash  handle [%s]", m_path.c_str());

    if ((mode[0] == 'w') && strchr(m_path.c_str(), '/')) {
        // For file creation, silently make subdirs as needed.  If any fail,
        // it will be caught by the real file open later on

        char *pathStr = (char*)psram_malloc(m_path.length() + 1);
        if (pathStr) {
            strncpy(pathStr, m_path.data(), m_path.length());
            pathStr[m_path.length()] = '\0';
            // Make dirs up to the final fnamepart
            char *ptr = strchr(pathStr, '/');
            while (ptr) {
                *ptr = 0;
                mkdir(pathStr, ALLPERMS);
                *ptr = '/';
                ptr = strchr(ptr+1, '/');
            }
            free(pathStr);
        }
    }

    //Debug_printv("m_path[%s] mode[%s]", m_path.c_str(), mode.c_str());
    file_h = fopen( m_path.c_str(), mode.c_str());
    if (file_h == nullptr) {
        Debug_printv("fopen failed path[%s] mode[%s] errno[%d:%s]", m_path.c_str(), mode.c_str(), errno, strerror(errno));
    }
    // rc = 1;

    //printf("FSTEST: lfs_file_open file rc:%d\r\n",rc);

//     if (rc == LFS_ERR_ISDIR) {
//         // To support the SD.openNextFile, a null FD indicates to the FlashFSFile this is just
//         // a directory whose name we are carrying around but which cannot be read or written
//     } else if (rc == 0) {
// //        lfs_file_sync(&FlashMFileSystem::lfsStruct, &file_h);
//     } else {
//         Debug_printv("FlashMFile::open: unknown return code rc=%d path=`%s`\r\n",
//                rc, m_path.c_str());
//     }
}
