#ifndef DISABLE_AFP   // MEATLOAF-GATE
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

#include "afp.h"

#include <algorithm>
#include <cerrno>
#include <cstring>


/********************************************************
 * Helper functions
 ********************************************************/

// "/games/elite.prg" -> "/games", "/elite.prg" -> "/"
static std::string parentOf(const std::string& path)
{
    const size_t slash = path.rfind('/');
    return slash == 0 ? "/" : path.substr(0, slash);
}

static bool isDotEntry(const AFPDirEntry& entry)
{
    return entry.name == "." || entry.name == "..";
}


/********************************************************
 * AFPMSession implementations
 ********************************************************/

AFPMSession::AFPMSession(AFPClient& client, const std::string& host, uint16_t port,
                         const std::string& user, const std::string& password)
    : MSession(sessionKey(host, port, user), host, port), _client(client), _user(user),
      _password(password)
{
    keep_alive_interval = 0;
    Debug_printv("AFPMSession created for %s:%d", host.c_str(), port);
}

AFPMSession::~AFPMSession()
{
    Debug_printv("AFPMSession destroyed for %s:%d", host.c_str(), port);
    disconnect();
}

std::string AFPMSession::sessionKey(const std::string& host, uint16_t port,
                                    const std::string& user)
{
    return "afp://" + (user.empty() ? "" : user + "@") + host + ":" + std::to_string(port);
}

std::shared_ptr<AFPMSession> AFPMSession::obtain(AFPClient& client, PeoplesUrlParser& url,
                                                 const std::string& volume)
{
    const uint16_t afp_port = url.port.empty() ? AFP_DEFAULT_PORT : url.getPort();
    if (afp_port == 0)
    {
        Debug_printv("AFP: bad port in %s", url.host.c_str());
        return nullptr;
    }

    const std::string key = sessionKey(url.host, afp_port, url.user);
    auto session = SessionBroker::find<AFPMSession>(key);
    const bool found = session && session->isConnected();
    if (found && session->_password != url.password)
    {
        Debug_printv("AFP: wrong password for the open session %s", key.c_str());
        return nullptr;
    }
    if (!found)
    {
        // The broker may be disposing of it at the same time.
        if (session && SessionBroker::remove(session)) session->disconnect();
        session = std::make_shared<AFPMSession>(client, url.host, afp_port, url.user, url.password);
    }

    if (volume.empty() ? !session->connect() : !session->volume(volume)) return nullptr;
    if (!found) SessionBroker::add(key, session);
    return session;
}

bool AFPMSession::connect()
{
    {
        std::lock_guard<std::mutex> guard(_lock);
        if (!_volume_names.empty()) return true;
    }
    return login("") != nullptr;
}

void AFPMSession::disconnect()
{
    // Streams still point at the volumes, so they are closed but not deleted.
    std::vector<AFPSession*> open_volumes;
    {
        std::lock_guard<std::mutex> guard(_lock);
        connected = false;
        for (auto& entry : _volumes) open_volumes.push_back(entry.second.get());
    }
    for (AFPSession* open_volume : open_volumes) open_volume->close();
}

bool AFPMSession::keep_alive()
{
    return isConnected();
}

bool AFPMSession::isConnected() const
{
    std::lock_guard<std::mutex> guard(_lock);
    return connected && std::all_of(_volumes.begin(), _volumes.end(), [](const auto& entry) {
        return entry.second->volume() != nullptr;
    });
}

std::unique_ptr<AFPSession> AFPMSession::login(const std::string& volume_name)
{
    SessionHold hold(*this);
    std::unique_ptr<AFPSession> session(new AFPSession(_client));
    if (session->open(host, port, _user, _password, volume_name).is_error())
    {
        Debug_printv("AFP: can't open volume[%s] on %s:%d, %s", volume_name.c_str(), host.c_str(),
                     port, strerror(-session->error()));
        return nullptr;
    }

    std::lock_guard<std::mutex> guard(_lock);
    connected = true;
    _volume_names = session->volume_names();
    std::sort(_volume_names.begin(), _volume_names.end());
    return session;
}

AFPSession* AFPMSession::volume(const std::string& name)
{
    {
        std::lock_guard<std::mutex> guard(_lock);
        auto it = _volumes.find(name);
        if (it != _volumes.end()) return it->second->volume() ? it->second.get() : nullptr;
    }

    auto session = login(name);
    if (!session) return nullptr;

    // Another task may have opened it meanwhile; then that one stays.
    std::lock_guard<std::mutex> guard(_lock);
    return _volumes.emplace(name, std::move(session)).first->second.get();
}

std::vector<std::string> AFPMSession::volumeNames() const
{
    std::lock_guard<std::mutex> guard(_lock);
    return _volume_names;
}


/********************************************************
 * AFPMFile implementations
 ********************************************************/

AFPMFile::AFPMFile(std::string path, AFPClient& client)
    : MFile(path), _client(client), _location(afp_split_path(this->path))
{
    // Writable media: a read-only share or a missing permission
    // surfaces as a failed open or write, not as this flag.
    isWritable = true;
    _session = AFPMSession::obtain(_client, *this, _location.volume);
    m_isNull = !_session;
    if (!m_isNull && !isRoot() && (mstr::contains(name, "?") || mstr::contains(name, "*")))
        findMatch();
}

AFPMFile::AFPMFile(const AFPMFile& dir, const AFPDirEntry& entry)
    : MFile(dir.url + "/" + entry.name), _client(dir._client),
      _location(afp_split_path(this->path)), _session(dir._session)
{
    isWritable = true;
    m_isNull = false;
    name = entry.name;
    size = entry.size;
    is_dir = entry.is_dir;
}

success_is_true AFPMFile::openSession()
{
    if (m_isNull) RETURN_ERROR_AS_FALSE();
    auto session = AFPMSession::obtain(_client, *this, _location.volume);
    if (!session) RETURN_ERROR_AS_FALSE();
    _session = session;
    RETURN_SUCCESS_AS_TRUE();
}

int AFPMFile::onVolume(const std::function<int(AFPSession&)>& request)
{
    if (_location.volume.empty() || openSession().is_error()) return -ENOTCONN;
    SessionHold hold(*_session);
    AFPSession* volume = _session->volume(_location.volume);
    return volume ? request(*volume) : -ENOTCONN;
}

int AFPMFile::stat(AFPDirEntry& entry)
{
    return onVolume([&](AFPSession& volume) { return afp_path_stat(volume, _location.path, entry); });
}

bool AFPMFile::isDirectory()
{
    if (m_isNull) return false;
    if (is_dir > -1) return is_dir;
    if (isRoot()) return true;

    AFPDirEntry entry;
    if (stat(entry) != 0) return false;
    is_dir = entry.is_dir;
    return is_dir;
}

bool AFPMFile::exists()
{
    if (m_isNull) return false;
    if (_location.volume.empty()) return true;   // server root always exists

    AFPDirEntry entry;
    return stat(entry) == 0;
}

time_t AFPMFile::getLastWrite()
{
    AFPDirEntry entry;
    return stat(entry) == 0 ? entry.modified : 0;
}

time_t AFPMFile::getCreationTime()
{
    AFPDirEntry entry;
    return stat(entry) == 0 ? entry.created : 0;
}

uint64_t AFPMFile::getAvailableSpace()
{
    uint64_t bytes = 0;
    onVolume([&](AFPSession& volume) { return afp_volume_free_space(volume, bytes); });
    return bytes;
}

std::shared_ptr<MStream> AFPMFile::getSourceStream(std::ios_base::openmode mode)
{
    std::string requestUrl = buildRequestUrl();
    Debug_printv("AFP getSourceStream url[%s] mode[%d]", url.c_str(), (int)mode);
    AFPClient& client = _client;
    return openStreamWithCache(
        requestUrl,
        mode,
        [&client](const std::string& openUrl, std::ios_base::openmode openMode) -> std::shared_ptr<MStream> {
            auto stream = std::make_shared<AFPMStream>(openUrl, client);
            stream->open(openMode);
            return stream;
        });
}

std::shared_ptr<MStream> AFPMFile::createStream(std::ios_base::openmode mode)
{
    auto stream = std::make_shared<AFPMStream>(url, _client);
    stream->open(mode);
    return stream;
}

bool AFPMFile::mkDir()
{
    return onVolume([&](AFPSession& volume) { return afp_path_mkdir(volume, _location.path); }) == 0;
}

bool AFPMFile::rmDir()
{
    return onVolume([&](AFPSession& volume) { return afp_path_rmdir(volume, _location.path); }) == 0;
}

bool AFPMFile::remove()
{
    if (isDirectory()) return rmDir();
    return onVolume([&](AFPSession& volume) { return afp_path_remove(volume, _location.path); }) == 0;
}

// dest is a name; the file stays in its directory.
bool AFPMFile::rename(std::string dest)
{
    if (isRoot() || dest.empty()) return false;
    const std::string dir = parentOf(_location.path);
    const std::string new_path = (dir == "/" ? "" : dir) + "/" + dest;
    return onVolume([&](AFPSession& volume) {
        return afp_path_rename(volume, _location.path, new_path);
    }) == 0;
}

bool AFPMFile::rewindDirectory()
{
    _dir_opened = false;
    _entries.clear();
    _next_entry = 0;

    if (_location.volume.empty())
    {
        if (openSession().is_error()) return false;
        for (const std::string& volume_name : _session->volumeNames())
        {
            AFPDirEntry entry;
            entry.name = volume_name;
            entry.is_dir = true;
            _entries.push_back(entry);
        }
    }
    else if (onVolume([&](AFPSession& volume) {
                 return afp_path_list(volume, _location.path, _entries);
             }) != 0)
    {
        Debug_printv("AFP: can't list %s", _location.path.c_str());
        return false;
    }
    _dir_opened = true;
    return true;
}

MFile* AFPMFile::getNextFileInDir()
{
    if (!_dir_opened && !rewindDirectory()) return nullptr;

    while (_next_entry < _entries.size())
    {
        const AFPDirEntry& entry = _entries[_next_entry++];
        if (!isDotEntry(entry)) return new AFPMFile(*this, entry);
    }

    _dir_opened = false;
    _entries.clear();
    return nullptr;
}

void AFPMFile::findMatch()
{
    std::vector<AFPDirEntry> entries;
    onVolume([&](AFPSession& volume) {
        return afp_path_list(volume, parentOf(_location.path), entries);
    });

    for (const AFPDirEntry& entry : entries)
    {
        if (isDotEntry(entry) || !mstr::compare(entry.name, name)) continue;
        resetURL(url.substr(0, url.rfind('/') + 1) + entry.name);
        _location = afp_split_path(path);
        return;
    }
    Debug_printv("AFP: nothing matches %s", name.c_str());
}


/********************************************************
 * AFPMStream implementations
 ********************************************************/

bool AFPMStream::open(std::ios_base::openmode mode)
{
    if (isOpen()) return true;
    close();
    _error = 0;

    auto parser = PeoplesUrlParser::parseURL(url);
    const AFPPath location = afp_split_path(parser->path);
    if (parser->scheme != "afp" || location.volume.empty())
    {
        Debug_printv("AFP open: no volume in URL");
        _error = EINVAL;
        return false;
    }
    if (location.path == "/")
    {
        Debug_printv("AFP open: path resolves to the volume root, not a file");
        _error = EISDIR;
        return false;
    }

    _session = AFPMSession::obtain(_client, *parser, location.volume);
    AFPSession* volume = _session ? _session->volume(location.volume) : nullptr;
    if (!volume)
    {
        _error = EACCES;
        return false;
    }

    // As std::filebuf: plain out creates and truncates, app appends.
    AFPOpenMode open_mode = AFPOpenMode::Read;
    if ((mode & std::ios_base::in) && (mode & std::ios_base::out))
        open_mode = AFPOpenMode::Update;
    else if (mode & std::ios_base::app)
        open_mode = AFPOpenMode::Append;
    else if (mode & std::ios_base::out)
        open_mode = AFPOpenMode::Write;

    SessionHold hold(*_session);
    std::unique_ptr<AFPFile> file(new AFPFile(*volume));
    if (file->open(location.path, open_mode).is_error())
    {
        _error = -file->error();
        Debug_printv("AFP open: %s failed, %s", location.path.c_str(), strerror(_error));
        return false;
    }

    _file = std::move(file);
    _position = _file->tell();
    _size = _file->size();
    _session->acquireIO();
    return true;
}

void AFPMStream::close()
{
    if (!_file) return;

    if (_file->close().is_error()) _error = -_file->error();
    _file.reset();
    _position = 0;
    _size = 0;
    _session->releaseIO();
}

bool AFPMStream::isOpen()
{
    return _file && _session->isConnected();
}

uint32_t AFPMStream::read(uint8_t* buf, uint32_t size)
{
    if (!buf || size == 0) return 0;
    return finish(_file ? _file->read(buf, size) : -EBADF, size);
}

uint32_t AFPMStream::write(const uint8_t* buf, uint32_t size)
{
    if (!buf || size == 0) return 0;
    return finish(_file ? _file->write(buf, size) : -EBADF, size);
}

uint32_t AFPMStream::finish(int count, uint32_t requested)
{
    if (count < 0)
    {
        _error = -count;
        Debug_printv("AFP: request for %lu bytes at pos[%lu] of size[%lu] failed, %s",
                     (unsigned long)requested, (unsigned long)_position, (unsigned long)_size,
                     strerror(_error));
        return 0;
    }
    _position = _file->tell();
    _size = _file->size();
    return count;
}

bool AFPMStream::seek(uint32_t pos)
{
    if (!isOpen()) { _error = EBADF; return false; }
    if (pos > _size) return false;
    _file->seek(pos);
    _position = pos;
    return true;
}

#endif // !DISABLE_AFP  MEATLOAF-GATE
