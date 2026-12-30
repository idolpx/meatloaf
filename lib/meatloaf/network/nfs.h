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

// NFS:// - Network File System
// https://en.wikipedia.org/wiki/Network_File_System
// 
// https://github.com/sahlberg/libnfs
//


#ifndef MEATLOAF_DEVICE_NFS
#define MEATLOAF_DEVICE_NFS

#include "meatloaf.h"
#include "meat_session.h"
#include "service/mdns.h"

#include <nfsc/libnfs.h>
#include <nfsc/libnfs-raw.h>

#include <sys/poll.h>
#include <map>

#include "fnFS.h"

#include "../../../include/debug.h"

#include "make_unique.h"

#include <dirent.h>
#include <string.h>
#include <fcntl.h>

// Helper function declarations
bool parseNFSPath(const std::string& path, std::string& export_path, std::string& file_path);

/********************************************************
 * NFSMSession - NFS Session Management
 ********************************************************/

class NFSMSession : public MSession {
public:
    NFSMSession(std::string host, uint16_t port = 2049)
        : MSession("nfs://" + host + ":" + std::to_string(port), host, port)
    {
        keep_alive_interval = 0; // Disable keep-alive — NFS is stateless (NFSv3); no server-side ping needed
        Debug_printv("NFSMSession created for %s:%d", host.c_str(), port);
    }
    ~NFSMSession() override {
        Debug_printv("NFSMSession destroyed for %s:%d", host.c_str(), port);
        disconnect();
    }

    // Get the scheme for this session type
    static std::string getScheme() { return "nfs"; }

    bool connect() override {
        if (connected) return true;

        // Initialize NFS context
        _nfs = nfs_init_context();
        if (!_nfs) {
            Debug_printv("Failed to initialize NFS context for %s:%d", host.c_str(), port);
            connected = false;
            return false;
        }

        // Disable directory caching to prevent memory leaks on ESP32
        nfs_set_dircache(_nfs, 0);
        
        // Reduce buffer sizes for ESP32 memory constraints
        nfs_set_readmax(_nfs, 255);   // Default is 65536
        nfs_set_writemax(_nfs, 255);  // Default is 65536

        // Don't mount yet - just establish connection
        // Mount will happen when accessing specific exports
        connected = true;
        updateActivity();
        Debug_printv("Connected to NFS server at %s:%d", host.c_str(), port);
        return true;
    }

    void disconnect() override {
        // Disconnect all export contexts
        for (auto& pair : _export_contexts) {
            if (pair.second) {
                // Only try to unmount if the context appears valid
                // Skip unmount to avoid crashes with partially initialized contexts
                nfs_destroy_context(pair.second);
            }
        }
        _export_contexts.clear();
        
        if (_nfs) {
            // Only destroy the context, don't try to unmount as it may not have been mounted
            nfs_destroy_context(_nfs);
            _nfs = nullptr;
        }
        
        connected = false;
        Debug_printv("Disconnected from NFS server at %s:%d", host.c_str(), port);
    }

    bool keep_alive() override {
        if (!connected || !_nfs) return false;
        
        // For NFS, we can check connection by attempting a simple operation
        // For now, we'll consider the connection alive if nfs context exists
        updateActivity();
        return true;
    }

    struct nfs_context* getContext() { return _nfs; }
    
    // Get or create a context for a specific export
    struct nfs_context* getExportContext(const std::string& export_path) {
        if (export_path.empty() || export_path == "/") {
            return _nfs;  // Use root context for root or empty export
        }
        
        // Check if we already have a cached context for this export
        auto it = _export_contexts.find(export_path);
        if (it != _export_contexts.end() && it->second != nullptr) {
            return it->second;
        }
        
        // A mount can take longer than the broker's grace period: 5 s for v3
        // to time out when mountd is unreachable, and then the v4 mount.
        SessionHold hold(*this);

        // Create a new context for this export.
        //
        // Mount with libnfs's own version negotiation (nfs_mount() tries v3 and
        // falls back to v4 when v3 fails), which covers a server that serves
        // NFS on 2049 while mountd is unreachable -- firewalled off, or absent
        // because the server is NFSv4-only and has no MOUNT protocol.
        Debug_printv("Creating new context for export: %s", export_path.c_str());

        std::string mount_path = export_path;
        if (mount_path[0] != '/') {
            mount_path = "/" + mount_path;
        }

        // Negotiation costs a doomed v3 mount against a v4-only server, so once
        // this host is known to answer over v4, ask for it directly. If that
        // stops working (a server that regained its MOUNT service), fall back
        // to negotiating again rather than failing.
        struct nfs_context* nfs = mountExport(mount_path, _use_v4 ? NFS_VERSION_4 : NFS_VERSION_AUTO);
        if (!nfs && _use_v4) {
            nfs = mountExport(mount_path, NFS_VERSION_AUTO);
        }
        if (!nfs) {
            return nullptr;
        }
        if (nfs_get_version(nfs) == NFS_VERSION_4) {
            _use_v4 = true;
        }

        // Cache the context for future use
        _export_contexts[export_path] = nfs;
        Debug_printv("Cached context for export: %s over NFSv%d", export_path.c_str(),
                     nfs_get_version(nfs));
        
        return nfs;
    }

    // Drop an export's cached context and mount it again.
    //
    // NFSv4 is stateful: the clientid holds a lease (90 s by default on Linux)
    // that only state-bearing operations renew, so the first OPEN after an idle
    // gap fails with NFS4ERR_EXPIRED. libnfs carries the RENEW encoding but no
    // client-side renewal, so a fresh mount -- and with it a fresh SETCLIENTID
    // -- is how the lease is regained. Refuses while any stream still holds a
    // handle, since destroying the context would invalidate it.
    struct nfs_context* remountExport(const std::string& export_path) {
        if (export_path.empty() || export_path == "/") {
            return _nfs;
        }
        if (isBusy()) {
            Debug_printv("Not remounting %s: session has open handles", export_path.c_str());
            return nullptr;
        }

        auto it = _export_contexts.find(export_path);
        if (it != _export_contexts.end()) {
            if (it->second) {
                nfs_destroy_context(it->second);
            }
            _export_contexts.erase(it);
        }

        return getExportContext(export_path);
    }

    // Get list of exports on this server (cached after first enumeration)
    const std::vector<std::string>& getExports();

private:
    // libnfs keeps NFS_V3 / NFS_V4 in a private component header, so mirror the
    // value nfs_set_version() accepts. NFS_VERSION_AUTO means "do not call
    // nfs_set_version at all", which leaves libnfs free to negotiate: calling
    // it clears default_version and so disables the v3 -> v4 fallback inside
    // nfs_mount().
    static constexpr int NFS_VERSION_AUTO = 0;
    static constexpr int NFS_VERSION_4 = 4;

    static constexpr int MOUNT_TIMEOUT_MS = 5000;
    static constexpr int NFS_DEFAULT_TIMEOUT_MS = 60000;  // libnfs's own default

    void enumerateExports();
    bool enumerateExportsV3();
    bool enumerateExportsV4();

    // Mount one path with the given NFS version. Returns nullptr on failure.
    struct nfs_context* mountExport(const std::string& mount_path, int version) {
        struct nfs_context* nfs = nfs_init_context();
        if (!nfs) {
            Debug_printv("Failed to initialize NFS context for %s", mount_path.c_str());
            return nullptr;
        }

        // Disable directory caching to prevent memory leaks on ESP32
        nfs_set_dircache(nfs, 0);

        // Reduce buffer sizes for ESP32 memory constraints
        nfs_set_readmax(nfs, 255);   // Default is 65536
        nfs_set_writemax(nfs, 255);  // Default is 65536

        if (version == NFS_VERSION_4 && nfs_set_version(nfs, NFS_VERSION_4) != 0) {
            Debug_printv("NFSv4 unavailable in libnfs: %s", nfs_get_error(nfs));
            nfs_destroy_context(nfs);
            return nullptr;
        }

        // Bound the mount itself. libnfs's default is 60 s, and a v3 mount
        // against a server whose mountd is unreachable spends all of it before
        // the v4 fallback is even attempted. The default is restored once the
        // mount succeeds, so ordinary reads keep their full allowance.
        nfs_set_timeout(nfs, MOUNT_TIMEOUT_MS);

        if (nfs_mount(nfs, host.c_str(), mount_path.c_str()) != 0) {
            Debug_printv("Failed to mount %s: %s", mount_path.c_str(), nfs_get_error(nfs));
            nfs_destroy_context(nfs);
            return nullptr;
        }

        nfs_set_timeout(nfs, NFS_DEFAULT_TIMEOUT_MS);
        return nfs;
    }

    struct nfs_context* _nfs = nullptr;
    std::map<std::string, struct nfs_context*> _export_contexts;  // Per-export contexts
    std::vector<std::string> _exports_list;  // Cached list of exports
    bool _exports_enumerated = false;  // Flag to track if exports have been enumerated
    bool _use_v4 = false;  // This host answers over NFSv4 and not over MOUNT
};

/********************************************************
 * MFile
 ********************************************************/

class NFSMFile: public MFile
{
public:
    std::string basepath = "";
    std::string export_path = "";
    std::string file_path = "";
    
    NFSMFile(std::string path): MFile(path) {
        // Writable media: a read-only share or a missing permission
        // surfaces as a failed open or write, not as this flag.
        isWritable = true;
        // Obtain or create NFS session via SessionBroker
        uint16_t nfs_port = port.empty() ? 2049 : std::stoi(port);
        _session = SessionBroker::obtain<NFSMSession>(host, nfs_port);

        if (!_session || !_session->isConnected()) {
            Debug_printv("Failed to obtain NFS session for %s:%d", host.c_str(), nfs_port);
            m_isNull = true;
            return;
        }

        // Extract export path from path
        parseNFSPath(this->path, export_path, file_path);

        // Create/obtain export context if we have a specific export
        if (!export_path.empty()) {
            _export_context = _session->getExportContext(export_path);
            if (!_export_context) {
                Debug_printv("Failed to get export context for: %s", export_path.c_str());
                m_isNull = true;
                return;
            }
        }

        // Find full filename for wildcard
        if (mstr::contains(name, "?") || mstr::contains(name, "*"))
            readEntry( name );

        if (!pathValid(this->path.c_str()))
            m_isNull = true;
        else
            m_isNull = false;
    };
    
    ~NFSMFile() {
        closeDir();
        // Don't destroy export context - it's owned and cached by NFSMSession
        _export_context = nullptr;
    }

    std::shared_ptr<MStream> getSourceStream(std::ios_base::openmode mode=std::ios_base::in) override;
    std::shared_ptr<MStream> getDecodedStream(std::shared_ptr<MStream> src);
    std::shared_ptr<MStream> createStream(std::ios_base::openmode mode) override;

    bool isDirectory() override;
    time_t getLastWrite() override;
    time_t getCreationTime() override;
    uint64_t getAvailableSpace() override;
    bool rewindDirectory() override;
    MFile* getNextFileInDir() override;
    bool mkDir() override;
    bool rmDir() override;
    bool exists() override;

    bool remove() override;
    bool rename(std::string dest);

    bool readEntry( std::string filename );

protected:
    bool dirOpened = false;

    std::shared_ptr<NFSMSession> _session;
    struct nfs_context* _export_context = nullptr;  // Export-specific context owned by session
    struct nfsdir *_handle_dir = nullptr;

    // Helper to get NFS context - use the export context if available, otherwise root
    struct nfs_context* getNFS() { 
        if (_export_context) {
            return _export_context;  // Use pre-obtained export context
        }
        if (!_session) return nullptr;
        return _session->getContext();  // Fall back to root context for export enumeration
    }

private:
    virtual void openDir(std::string path);
    virtual void closeDir();

    bool pathValid(std::string path);

    int entry_index;
    static std::vector<std::string> exports;  // Local export list during enumeration
};


/********************************************************
 * NFSHandle
 ********************************************************/

class NFSHandle {
public:
    NFSHandle() : _session(nullptr), _handle(nullptr) {
    };
    ~NFSHandle();
    void obtain(std::string localPath, int nfs_mode);
    void dispose();

    struct nfs_context* getNFS() { return _session ? _session->getContext() : nullptr; }

private:
    std::shared_ptr<NFSMSession> _session;
    struct nfsfh *_handle = nullptr;
    int flags = 0;
};


/********************************************************
 * MStream
 ********************************************************/

class NFSMStream: public MStream {
public:
    NFSMStream(std::string& path): MStream(path) {
        // Obtain or create NFS session via SessionBroker
        // Parse URL to get host and port
        auto parser = PeoplesUrlParser::parseURL(path);
        if (parser && parser->scheme == "nfs") {
            uint16_t nfs_port = parser->port.empty() ? 2049 : std::stoi(parser->port);
            _session = SessionBroker::obtain<NFSMSession>(parser->host, nfs_port);
        }
    }
    ~NFSMStream() override {
        close();
        // Don't destroy export context - it's owned and cached by NFSMSession
        _export_context = nullptr;
    }

    // MStream methods
    bool isOpen() override;
    // bool isBrowsable() override { return false; };
    // bool isRandomAccess() override { return false; };
    bool isNetwork() override { return true; };

    bool open(std::ios_base::openmode mode) override;
    void close() override;

    uint32_t read(uint8_t* buf, uint32_t size) override;
    uint32_t write(const uint8_t *buf, uint32_t size) override;

    virtual bool seek(uint32_t pos) override;
    virtual bool seek(uint32_t pos, int mode) override;    

    virtual bool seekPath(std::string path) override {
        Debug_printv( "path[%s]", path.c_str() );
        return false;
    }

protected:
    std::shared_ptr<NFSMSession> _session;
    struct nfsfh *_handle = nullptr;
    std::string _export;  // Store the export path for context selection
    struct nfs_context* _export_context = nullptr;  // Export-specific context owned by this stream

    struct nfs_context* getNFS() { 
        if (_export_context) {
            return _export_context;  // Use our own export context
        }
        if (!_session) return nullptr;
        return _session->getContext();  // Fall back to root context
    }
};


/********************************************************
 * MFileSystem
 ********************************************************/

class NFSMFileSystem: public MFileSystem
{
public:
    NFSMFileSystem(): MFileSystem("nfs") {
        isRootFS = true;
        service_type = "_nfs._tcp";
    };

    bool handles(std::string name) {
        if ( mstr::equals(name, (char *)"nfs:", false) )
            return true;

        return false;
    }

    MFile* getFile(std::string path) override {
        // If host is not specified, search for service records
        auto parser = PeoplesUrlParser::parseURL(path);
        if (parser->host.empty()) {
            path = "mdns://" + service_type;
            return new MDNSMFile(path);
        }
        return new NFSMFile(path);
    }
};


#endif // MEATLOAF_DEVICE_NFS
