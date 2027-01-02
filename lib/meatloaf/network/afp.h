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

// AFP:// - Apple Filing Protocol
// https://en.wikipedia.org/wiki/Apple_Filing_Protocol
//
// https://github.com/idolpx/afpfs-ng
// https://github.com/joaogsleite/docker-afp
//

#ifndef MEATLOAF_DEVICE_AFP
#define MEATLOAF_DEVICE_AFP

#include "meatloaf.h"
#include "meat_session.h"
#include "service/mdns.h"

#include <cstdint>
#include <ctime>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "AFPClient.h"
#include "AFPFile.h"
#include "AFPPath.h"
#include "AFPSession.h"

#include "../../../include/debug.h"
#include "../../../include/global_types.h"

// AFP default port (548)
#define AFP_DEFAULT_PORT 548


/********************************************************
 * AFPMSession - AFP Session Management
 *
 * One user's use of one AFP server (host:port), with the
 * volumes opened on it so far. The server itself asks for
 * and gets the keep-alives, so SessionBroker sends none.
 ********************************************************/

class AFPMSession : public MSession {
public:
    AFPMSession(AFPClient& client, const std::string& host, uint16_t port,
                const std::string& user, const std::string& password);
    ~AFPMSession() override;

    static std::string getScheme() { return "afp"; }

    // Returns the session for the URL's server and user with the volume open on it, or with its
    // volume names read when volume is empty. Null when the login or the volume fails, or when
    // the password is not the open session's.
    static std::shared_ptr<AFPMSession> obtain(AFPClient& client, PeoplesUrlParser& url,
                                               const std::string& volume);

    // Logs in to read the volume names, unless they are known.
    bool connect() override;
    void disconnect() override;
    bool keep_alive() override;
    // False once the server has ended the session. It stays false; obtain() makes a new one.
    bool isConnected() const override;

    // The open volume, opened first if need be. Null on failure. Lives as long as this session.
    AFPSession* volume(const std::string& name);

    // Sorted
    std::vector<std::string> volumeNames() const;

private:
    // Names the user but not the password, because SessionBroker logs its keys.
    static std::string sessionKey(const std::string& host, uint16_t port, const std::string& user);
    // Logs in and opens the volume, or only reads the volume names. Null on failure.
    std::unique_ptr<AFPSession> login(const std::string& volume_name);

    AFPClient& _client;
    std::string _user;
    std::string _password;

    // Guards the members below. Never held during a request to the server.
    mutable std::mutex _lock;
    std::map<std::string, std::unique_ptr<AFPSession>> _volumes;
    std::vector<std::string> _volume_names;
};


/********************************************************
 * AFPMFile - AFP File / Directory Object
 ********************************************************/

class AFPMFile : public MFile
{
public:
    AFPMFile(std::string path, AFPClient& client);

    std::shared_ptr<MStream> getSourceStream(std::ios_base::openmode mode = std::ios_base::in) override;
    std::shared_ptr<MStream> getDecodedStream(std::shared_ptr<MStream> src) override { return src; }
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
    bool rename(std::string dest) override;

private:
    // An entry of a directory that was just listed, which needs no request.
    AFPMFile(const AFPMFile& dir, const AFPDirEntry& entry);

    // Takes the session, or a new one if the server has ended it. False on failure, and always
    // for a file that never had one.
    success_is_true openSession();
    // The result of a request on the open volume, which SessionBroker leaves open meanwhile. A
    // negative errno on failure, also when the volume does not open.
    int onVolume(const std::function<int(AFPSession&)>& request);

    // The server's or a volume's top directory
    bool isRoot() const { return _location.path.empty() || _location.path == "/"; }
    int stat(AFPDirEntry& entry);
    // Takes the name of the first entry that matches the wildcards in this one's.
    void findMatch();

    AFPClient& _client;
    AFPPath _location;
    std::shared_ptr<AFPMSession> _session;

    bool _dir_opened = false;
    std::vector<AFPDirEntry> _entries;
    size_t _next_entry = 0;
};


/********************************************************
 * AFPMStream - AFP File Stream
 ********************************************************/

class AFPMStream : public MStream {
public:
    AFPMStream(const std::string& path, AFPClient& client) : MStream(path), _client(client) {}
    ~AFPMStream() override { close(); }

    bool isOpen() override;
    bool isNetwork() override { return true; }

    bool open(std::ios_base::openmode mode) override;
    void close() override;

    uint32_t read(uint8_t* buf, uint32_t size) override;
    uint32_t write(const uint8_t* buf, uint32_t size) override;

    using MStream::seek;
    bool seek(uint32_t pos) override;
    bool seekPath(std::string path) override { return false; }

private:
    // The count, or 0 with the error set. Brings position and size up to date.
    uint32_t finish(int count, uint32_t requested);

    AFPClient& _client;
    std::shared_ptr<AFPMSession> _session; // outlives the file
    std::unique_ptr<AFPFile> _file;
};


/********************************************************
 * AFPMFileSystem - AFP Filesystem Factory
 ********************************************************/

class AFPMFileSystem : public MFileSystem
{
public:
    AFPMFileSystem() : MFileSystem("afp") {
        isRootFS = true;
        service_type = "_afpovertcp._tcp";
    }

    bool handles(std::string name) override {
        return mstr::equals(name, (char*)"afp:", false);
    }

    MFile* getFile(std::string path) override {
        auto parser = PeoplesUrlParser::parseURL(path);
        if (parser->host.empty()) {
            path = "mdns://" + service_type;
            return new MDNSMFile(path);
        }
        return new AFPMFile(path, _client);
    }

    AFPClient& client() { return _client; }

private:
    // The library starts once per program, so every AFP file and the N: device share this one.
    AFPClient _client;
};

// Defined in meatloaf.cpp
extern AFPMFileSystem afpFS;


#endif // MEATLOAF_DEVICE_AFP
