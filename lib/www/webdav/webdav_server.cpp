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

#include "webdav_server.h"
#include "dav_util.h"
#include "../web_server.h"

#include <stdio.h>
#include <sstream>
#include <string.h>
#include <errno.h>
#include <sys/stat.h>
#include <cctype>
#include <iomanip>
#include <vector>
#include <freertos/FreeRTOS.h>
#include <memory>

#include <esp_http_server.h>
#include <esp_timer.h>
#include <esp_random.h>
#include <esp_heap_caps.h>

#include "meatloaf.h"
#include "device/flash.h"
#include "fsFlash.h"
#ifdef SD_CARD
#include "fnFsSD.h"
#endif
#include "string_utils.h"
#include "utils.h"

using namespace WebDav;

// GET, PUT and COPY buffer: internal DMA-capable RAM, alive only while a transfer
// runs. Measured on fujiloaf-rev0 (4 MB, SDSPI): 8 KB = PUT 281-304 KB/s,
// GET 197 KB/s; 4 KB = PUT 233-257, GET 169-182; 16 KB = same as 8 KB.
static const int DAV_IO_BUF = 8192;
// Used when the large one does not fit beside a background transfer's stack.
static const int DAV_IO_BUF_SMALL = 4096;
// Keep this much internal DMA-capable DRAM free when choosing the internal
// chunk. If the chunk is in PSRAM, SDSPI still needs a 512-byte bounce block
// per sector plus SPI DMA alignment buffers, and lwIP needs small internal
// allocations. A PSRAM chunk is slower but must leave enough DMA RAM for those
// allocations or the transfer must fail cleanly instead of entering SD I/O.
static const size_t DAV_INTERNAL_RESERVE = 2048;
static const size_t DAV_DMA_MIN_FREE = 3072;
static const size_t DAV_DMA_MIN_LARGEST = 2048;

// chunkSize returns the size of the buffer.
static uint8_t *dav_alloc_chunk(int &chunkSize)
{
    const uint32_t dmaCaps = MALLOC_CAP_DMA | MALLOC_CAP_8BIT;
    uint8_t *chunk = nullptr;
    for (int size : {DAV_IO_BUF, DAV_IO_BUF_SMALL})
    {
        chunkSize = size;
        if (heap_caps_get_largest_free_block(dmaCaps) >= size + DAV_INTERNAL_RESERVE)
            chunk = static_cast<uint8_t *>(heap_caps_malloc(size, dmaCaps));
        if (chunk)
            return chunk;
    }

    // A PSRAM chunk needs the SD bounce block, SPI DMA private buffers and
    // lwIP state to fit in DMA-capable internal RAM. Refuse rather than
    // risk a failed SD read/write or a driver allocation crash.
    if (heap_caps_get_free_size(dmaCaps) < DAV_DMA_MIN_FREE ||
        heap_caps_get_largest_free_block(dmaCaps) < DAV_DMA_MIN_LARGEST)
        return nullptr;
    Debug_printv("internal memory is short, using a slower PSRAM buffer");
    chunkSize = DAV_IO_BUF;
    return static_cast<uint8_t *>(malloc(chunkSize));
}

// Lock timeouts run on the monotonic clock: wall time jumps when SNTP syncs.
static time_t lockNow()
{
    return (time_t)(esp_timer_get_time() / 1000000);
}


static std::string getLeafName(const std::string &path)
{
    if (path.empty())
        return "";

    size_t end = path.size();
    while (end > 1 && path[end - 1] == '/')
        end--;

    size_t slashPos = path.rfind('/', end - 1);
    if (slashPos == std::string::npos)
        return path.substr(0, end);

    return path.substr(slashPos + 1, end - slashPos - 1);
}

static bool isJunkLeafName(const std::string &leafName)
{
    if (leafName.empty())
        return false;

    std::string lowerLeaf = mstr::toLowerCopy(leafName);

    if (lowerLeaf.rfind("._", 0) == 0)
        return true;

    if (lowerLeaf == ".ds_store" ||
        lowerLeaf == "desktop.ini" ||
        lowerLeaf == "thumbs.db" ||
        lowerLeaf == "thumbs.ini" ||
        lowerLeaf == ".fseventsd" ||
        lowerLeaf == ".temporaryitems" ||
        lowerLeaf == ".trashes" ||
        lowerLeaf == ".volumeicon.icns")
        return true;

    if (lowerLeaf.rfind(".spotlight-v", 0) == 0)
        return true;

    return false;
}

static bool isFilteredJunkPath(const std::string &path)
{
    return isJunkLeafName(getLeafName(path));
}

static int mfile_rm_rf(const std::string &path)
{
    // Use FlashMFile for local paths so .gz files aren't routed to ArchiveMFileSystem,
    // which can't delete the underlying file.
    std::unique_ptr<MFile> mf;
    if (path.find("://") != std::string::npos)
        mf.reset(MFSOwner::File(path));
    else
        mf.reset(new FlashMFile(path));
    if (!mf || !mf->exists())
        return -1;

    if (mf->isDirectory()) {
        // Collect first, then descend: a network filesystem keeps one
        // listing per session, so recursing mid-walk replaced this listing
        // with the child's and the walk ended early.
        std::vector<std::string> children;
        mf->rewindDirectory();
        MFile *entry;
        while ((entry = mf->getNextFileInDir()) != nullptr) {
            std::unique_ptr<MFile> e(entry);
            if (e->name == "." || e->name == "..")
                continue;
            children.push_back(e->path);
        }
        for (const auto &child : children)
            mfile_rm_rf(child);
        return mf->rmDir() ? 0 : -1;
    }
    return mf->remove() ? 0 : -1;
}

// Makes room for what a copy or move puts at path. What a .config redirect
// answers for is not a local file, and is written over instead.
static bool removeReplaced(const std::string &path)
{
    struct stat info;
    return stat(path.c_str(), &info) != 0 || mfile_rm_rf(path) == 0;
}

// Smart MFile factory for WebDAV operations.
// - Paths with "://" go directly to MFSOwner (already a resolved network URL).
// - For bare local paths, try MFSOwner first so .config base_url redirects are
//   applied (e.g. /mount/foo resolved to http://foo.com via .config).
//   If MFSOwner resolves to a network scheme, return that.
//   If it resolves to a local/media filesystem (empty scheme, e.g. D64MFile),
//   fall back to FlashMFile so .d64/.gz/etc. check real file existence via stat().
// Does dir hold a .config? Absence is remembered per folder for 10 s,
// because every file of a Finder copy asks again about the same parents, and
// on FAT a stat() scans the whole directory (~30 ms in a 200-file folder).
// Cleared with the MFSOwner cache by configTouched().
// A handful of slots is enough: a copy works in one folder at a time. A
// fixed array rather than a map - flash text on the ESP32 boards is tight.
struct NoConfigSlot { std::string dir; uint64_t seen = 0; };
static NoConfigSlot s_noConfig[8];
static unsigned s_noConfigNext = 0;
static portMUX_TYPE s_noConfigMux = portMUX_INITIALIZER_UNLOCKED;
static uint32_t s_noConfigGen = 0;
static const uint64_t NO_CONFIG_TTL_US = 10000000;

static bool dirHasConfig(const std::string &dir)
{
    uint64_t now = esp_timer_get_time();
    bool known = false;
    taskENTER_CRITICAL(&s_noConfigMux);
    for (auto &slot : s_noConfig)
        if (slot.seen && now - slot.seen < NO_CONFIG_TTL_US && slot.dir == dir)
            known = true;
    taskEXIT_CRITICAL(&s_noConfigMux);
    if (known)
        return false;
    // configTouched() bumps the generation; an answer that a .config write
    // overtook while stat() ran must not be cached.
    taskENTER_CRITICAL(&s_noConfigMux);
    uint32_t gen = s_noConfigGen;
    taskEXIT_CRITICAL(&s_noConfigMux);
    struct stat st;
    bool has = stat((dir == "/" ? std::string("/.config") : dir + "/.config").c_str(), &st) == 0;
    if (!has)
    {
        // The string is assigned outside the critical section (it allocates).
        NoConfigSlot fresh{dir, now};
        taskENTER_CRITICAL(&s_noConfigMux);
        unsigned i = s_noConfigNext++ % 8;
        s_noConfig[i].seen = 0;   // invalid while being replaced
        taskEXIT_CRITICAL(&s_noConfigMux);
        s_noConfig[i].dir.swap(fresh.dir);
        taskENTER_CRITICAL(&s_noConfigMux);
        if (gen == s_noConfigGen)
            s_noConfig[i].seen = now;
        taskEXIT_CRITICAL(&s_noConfigMux);
    }
    return has;
}

// A redirect only changes when a .config file is written, removed or moved,
// or when a folder (which may hold one) is. Clear the cache only then.
static void configTouched(const std::string &path, bool isDir)
{
    if (isDir || getLeafName(path) == ".config")
    {
        MFSOwner::invalidateConfigCache();
        taskENTER_CRITICAL(&s_noConfigMux);
        for (auto &slot : s_noConfig)
            slot.seen = 0;
        s_noConfigGen++;
        taskEXIT_CRITICAL(&s_noConfigMux);
    }
}

static std::unique_ptr<MFile> webdav_mfile(const std::string &path)
{
    if (path.find("://") != std::string::npos)
        return std::unique_ptr<MFile>(MFSOwner::File(path));

    // A path that exists locally is served locally, the same precedence
    // send_file() uses: MFSOwner::File() probes every parent folder for a
    // .config redirect, 30-50 ms on SD, on every request of a Finder copy.
    struct stat st;
    if (stat(path.c_str(), &st) == 0)
        return std::make_unique<FlashMFile>(path);

    // A redirect makes the path a URL, which would cut the name at its '#'
    // and answer for another file.
    if (path.find('#') != std::string::npos)
        return std::make_unique<FlashMFile>(path);

    // A missing path can only be redirected if some parent folder holds a
    // .config; when none does, it is a plain missing local file. Finder asks
    // about missing paths constantly (before every PUT, after every DELETE)
    // and MFSOwner::File() cost ~150 ms each; a stat per level costs ~4 ms.
    bool configAbove = false;
    for (std::string dir = path; !configAbove;)
    {
        size_t slash = dir.rfind('/');
        if (slash == std::string::npos)
            break;
        dir.erase(slash);
        configAbove = dirHasConfig(dir.empty() ? "/" : dir);
        if (dir.empty())
            break;
    }
    if (!configAbove)
        return std::make_unique<FlashMFile>(path);

    auto mf = std::unique_ptr<MFile>(MFSOwner::File(path));
    if (mf && !mf->scheme.empty())
    {
        // A .config base_url can name a local file through a made-up scheme.
        if (isPrivateKeyPath(mf->path))
            return nullptr;
        return mf;
    }

    return std::make_unique<FlashMFile>(path);
}

// RFC 4918: creating a resource whose parent collection is missing is 409.
static bool parentIsCollection(const std::string &path)
{
    size_t slash = path.rfind('/');
    if (slash == std::string::npos || slash == 0)
        return true;   // parent is the root
    auto parent = webdav_mfile(path.substr(0, slash));
    return parent && parent->exists() && parent->isDirectory();
}

static int mfile_copy_recursive(const std::string &source, const std::string &destination,
                                int recurse, bool overwrite)
{
    auto srcFile = webdav_mfile(source);
    if (!srcFile || !srcFile->exists())
        return -ENOENT;

    auto dstFile = webdav_mfile(destination);
    if (!dstFile)
        return -EIO;
    // Private keys are left out of a folder copy, and not written by one. The
    // resolved paths are checked: "//.sys" (a copy of "/") parses as a host.
    if (isPrivateKeyPath(srcFile->path) || isPrivateKeyPath(dstFile->path))
        return 0;
    bool dstExists = dstFile->exists();

    if (dstExists && !overwrite)
        return -EEXIST;

    if (!srcFile->isDirectory()) {
        auto srcStream = srcFile->getSourceStream(std::ios_base::in);
        if (!srcStream || !srcStream->isOpen())
            return -ENOENT;

        // Before the destination is opened, so that a refusal leaves no empty file.
        int chunkSize = 0;
        std::unique_ptr<uint8_t, decltype(&free)> chunk(dav_alloc_chunk(chunkSize), free);
        if (!chunk) {
            srcStream->close();
            return -ENOSPC;
        }

        auto dstStream = dstFile->getSourceStream(std::ios_base::out);
        if (!dstStream || !dstStream->isOpen()) {
            srcStream->close();
            return -EIO;
        }

        int ret = 0;
        uint32_t copied = 0;
        for (;;) {
            uint32_t r = srcStream->read(chunk.get(), chunkSize);
            if (r == 0)
                break;
            if (dstStream->write(chunk.get(), r) != r) {
                ret = -ENOSPC;
                break;
            }
            copied += r;
        }
        // A move deletes the source after this, so an incomplete copy must not
        // pass for a whole one. A network stream may not know its size.
        if (ret == 0 && srcFile->scheme.empty() && copied < srcStream->size())
            ret = -EIO;
        srcStream->close();
        dstStream->close();
        // What was still buffered is written at close.
        if (ret == 0 && dstStream->error())
            ret = -ENOSPC;
        return ret;
    }

    if (!dstExists && !dstFile->mkDir())
        return -EIO;

    if (recurse <= 0)
        return 0;

    // Collect first, then descend - see mfile_rm_rf().
    std::vector<std::string> names;
    srcFile->rewindDirectory();
    MFile *entry;
    while ((entry = srcFile->getNextFileInDir()) != nullptr) {
        std::unique_ptr<MFile> e(entry);
        if (e->name == "." || e->name == "..")
            continue;
        names.push_back(e->name);
    }
    for (const auto &name : names) {
        int ret = mfile_copy_recursive(source + "/" + name,
                                       destination + "/" + name,
                                       recurse - 1, overwrite);
        if (ret != 0)
            return ret;
    }
    return 0;
}

static void discardRequestBody(Request &req)
{
    char buffer[512];

    if (req.isChunked())
    {
        // Finder PUTs junk files (._*, .DS_Store) chunked too; drain them so
        // the socket isn't left mid-body. readBodyChunked stops on the
        // expected length (leaving the connection non-reusable, so it is then
        // closed), or returns 0/negative at end/on error.
        req.handleExpect();
        while (req.readBodyChunked(buffer, sizeof(buffer)) > 0)
            ;
        return;
    }

    int remaining = req.getContentLength();
    if (remaining <= 0)
        return;

    req.handleExpect();
    while (remaining > 0)
    {
        int r = req.readBody(buffer, std::min(remaining, static_cast<int>(sizeof(buffer))));
        if (r <= 0)
            break;

        remaining -= r;
    }
}

static bool normalizeAbsolutePath(const std::string &input, std::string &normalized)
{
    if (input.empty() || input[0] != '/')
        return false;

    std::vector<std::string> segments;
    std::string token;

    auto flushToken = [&]() -> bool {
        if (token.empty() || token == ".")
        {
            token.clear();
            return true;
        }

        if (token == "..")
        {
            if (segments.empty())
                return false;

            segments.pop_back();
            token.clear();
            return true;
        }

        segments.push_back(token);
        token.clear();
        return true;
    };

    for (char ch : input)
    {
        if (ch == '\\')
            ch = '/';

        if (ch == '/')
        {
            if (!flushToken())
                return false;
            continue;
        }

        token.push_back(ch);
    }

    if (!flushToken())
        return false;

    normalized = "/";
    for (size_t i = 0; i < segments.size(); i++)
    {
        if (i > 0)
            normalized += '/';
        normalized += segments[i];
    }

    return true;
}

static void splitPathSegments(const std::string &path, std::vector<std::string> &segments)
{
    std::string token;

    for (char ch : path)
    {
        if (ch == '/')
        {
            if (!token.empty())
            {
                segments.push_back(token);
                token.clear();
            }
            continue;
        }

        token.push_back(ch);
    }

    if (!token.empty())
        segments.push_back(token);
}

static bool resolveUnderRoot(const std::string &normalizedRoot, const std::string &relativePath, std::string &resolved)
{
    if (normalizedRoot.empty() || normalizedRoot[0] != '/')
        return false;

    if (relativePath.empty() || relativePath[0] != '/')
        return false;

    std::vector<std::string> segments;
    splitPathSegments(normalizedRoot, segments);
    const size_t rootDepth = segments.size();

    std::string token;
    for (char ch : relativePath)
    {
        if (ch == '\\')
            ch = '/';

        if (ch == '/')
        {
            if (token.empty() || token == ".")
            {
                token.clear();
                continue;
            }

            if (token == "..")
            {
                if (segments.size() <= rootDepth)
                    return false;
                segments.pop_back();
                token.clear();
                continue;
            }

            segments.push_back(token);
            token.clear();
            continue;
        }

        token.push_back(ch);
    }

    if (!token.empty() && token != ".")
    {
        if (token == "..")
        {
            if (segments.size() <= rootDepth)
                return false;
            segments.pop_back();
        }
        else
        {
            segments.push_back(token);
        }
    }

    resolved = "/";
    for (size_t i = 0; i < segments.size(); i++)
    {
        if (i > 0)
            resolved += '/';
        resolved += segments[i];
    }

    return true;
}

// True when both paths are local and on the same filesystem: both under
// /sd, or both on internal flash. POSIX rename() only works within one.
static bool sameLocalFs(const std::string &a, const std::string &b)
{
    if (a.find("://") != std::string::npos || b.find("://") != std::string::npos)
        return false;
    auto onSd = [](const std::string &p) { return p == "/sd" || p.compare(0, 4, "/sd/") == 0; };
    return onSd(a) == onSd(b);
}

static bool isInsideRoot(const std::string &path, const std::string &root)
{
    if (root == "/")
        return !path.empty() && path[0] == '/';

    if (path.size() < root.size())
        return false;

    if (path.compare(0, root.size(), root) != 0)
        return false;

    return path.size() == root.size() || path[root.size()] == '/';
}

Server::Server(std::string rootURI, std::string rootPath)
    : rootURI(rootURI), rootPath(rootPath), locks(32, [] { return (uint32_t)esp_random(); }) {}

std::string Server::uriToPath(std::string uri)
{
    std::string normalizedRootPath;
    if (!normalizeAbsolutePath(rootPath, normalizedRootPath))
        return "";

    std::string normalizedRootUri;
    if (!normalizeAbsolutePath(rootURI, normalizedRootUri))
        return "";

    // A raw '?' starts a query string, which is not part of the path.
    size_t q = uri.find('?');
    if (q != std::string::npos)
        uri.erase(q);

    // false: in a path '+' is a literal plus (Finder sends it unencoded),
    // not the form-encoding of a space.
    std::string decodedUri = mstr::urlDecode(uri, false);

    // MFile parsing treats '?' as a query, so a name containing one would be
    // stored under a SHORTER name than the client asked for ("a?b.txt" became
    // "a"). Refuse it (403) instead; FAT cannot store it either.
    if (decodedUri.find('?') != std::string::npos)
        return "";
    std::string normalizedUri;
    if (!normalizeAbsolutePath(decodedUri, normalizedUri))
        return "";

    bool uriMatchesRoot = false;
    if (normalizedRootUri == "/")
        uriMatchesRoot = true;
    else if (normalizedUri.compare(0, normalizedRootUri.size(), normalizedRootUri) == 0)
        uriMatchesRoot = (normalizedUri.size() == normalizedRootUri.size()) ||
                         (normalizedUri[normalizedRootUri.size()] == '/');

    if (!uriMatchesRoot)
        return "";

    std::string relativePath = normalizedUri.substr(normalizedRootUri.size());
    if (relativePath.empty())
        relativePath = "/";
    else if (relativePath[0] != '/')
        relativePath = "/" + relativePath;

    std::string resolvedPath;
    if (!resolveUnderRoot(normalizedRootPath, relativePath, resolvedPath))
        return "";

    // Every method resolves its path and its Destination here, so "" (403)
    // keeps the private key files out of reach of all of them.
    if (isPrivateKeyPath(resolvedPath))
        return "";

    return resolvedPath;
}

std::string Server::pathToURI(std::string path)
{
    std::string normalizedRootPath;
    std::string normalizedRootUri;
    std::string normalizedPath;

    if (!normalizeAbsolutePath(rootPath, normalizedRootPath) ||
        !normalizeAbsolutePath(rootURI, normalizedRootUri) ||
        !normalizeAbsolutePath(path, normalizedPath))
        return "";

    if (!isInsideRoot(normalizedPath, normalizedRootPath))
        return "";

    if (normalizedRootUri == normalizedRootPath)
        return mstr::urlEncode(normalizedPath);

    std::string suffix = normalizedPath.substr(normalizedRootPath.size());
    if (suffix.empty())
        return mstr::urlEncode(normalizedRootUri);

    if (normalizedRootUri == "/")
        return mstr::urlEncode(suffix);

    return mstr::urlEncode(normalizedRootUri + suffix);
}

std::string Server::formatTime(time_t t)
{
    char buf[32];
    struct tm *lt = gmtime(&t);
    // <D:getlastmodified>Tue, 22 Aug 2023 02:37:31 GMT</D:getlastmodified>
    // strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%S", lt);
    strftime(buf, sizeof(buf), "%a, %d %b %Y %H:%M:%S GMT", lt);

    return std::string(buf);
}

static void xmlElement(std::string &s, const char *name, const std::string &value)
{
    s += "<"; s += name; s += ">"; s += value; s += "</"; s += name; s += ">\r\n";
}

// Multistatus XML is collected here and sent in ~4 KB chunks: one chunk per
// entry meant one small TCP write (TCP_NODELAY) per directory entry.
void Server::emit(Response &resp, const std::string &xml)
{
    xmlBuf += xml;
    if (xmlBuf.size() >= 4096)
        flushXML(resp);
}

void Server::flushXML(Response &resp)
{
    if (!xmlBuf.empty())
        resp.sendChunk(xmlBuf.data(), xmlBuf.size());
    xmlBuf.clear();
}

static const char *SUPPORTED_LOCK =
    "<D:lockentry><D:lockscope><D:exclusive/></D:lockscope><D:locktype><D:write/></D:locktype></D:lockentry>"
    "<D:lockentry><D:lockscope><D:shared/></D:lockscope><D:locktype><D:write/></D:locktype></D:lockentry>";

// Free/used bytes of the filesystem holding path; false when unknown.
static bool quotaFor(const std::string &path, uint64_t &avail, uint64_t &used)
{
    uint64_t total;
#ifdef SD_CARD
    if (path == "/sd" || path.compare(0, 4, "/sd/") == 0)
    {
        if (!fnSDFAT.running())
            return false;
        total = fnSDFAT.total_bytes();
        used = fnSDFAT.used_bytes();
    }
    else
#endif
    if (path.find("://") == std::string::npos)
    {
        total = fsFlash.total_bytes();
        used = fsFlash.used_bytes();
    }
    else
        return false;
    if (total == 0 || used > total)
        return false;
    avail = total - used;
    return true;
}

void Server::sendMultiStatusResponse(Response &resp, MultiStatusResponse &msr)
{
    std::string s;
    s += "<D:response>\r\n";
    xmlElement(s, "D:href", util_html_escape(msr.href));
    s += "<D:propstat>\r\n<D:prop>\r\n";
    for (const auto &p : msr.props)
        xmlElement(s, p.first.c_str(), p.second);   // values are already XML
    xmlElement(s, "D:resourcetype", msr.isCollection ? "<D:collection/>" : "");
    s += "</D:prop>\r\n";
    xmlElement(s, "D:status", msr.status);
    s += "</D:propstat>\r\n</D:response>\r\n";
    emit(resp, s);
}

int Server::sendPropResponse(Response &resp, std::string path, int recurse, MFile* hint, bool top)
{
    mstr::replaceAll(path, "//", "/");
    std::string uri = pathToURI(path);

    // Use hint MFile when provided (e.g. from a directory listing that already has
    // is_dir and size set), avoiding an extra network round-trip per entry.
    std::unique_ptr<MFile> owned;
    MFile* mfile;
    if (hint) {
        mfile = hint;
    } else {
        owned.reset(MFSOwner::File(path));
        mfile = owned.get();
    }
    // A hint came from a directory listing (or from doPropfind, which has
    // just checked it), so it exists; asking again is one more stat().
    bool exists = hint ? true : (mfile && mfile->exists());

    MultiStatusResponse r;
    r.href = uri;
    r.isCollection = false;

    if (exists)
    {
        r.status = "HTTP/1.1 200 OK";

        // One stat() for both times on a local path instead of one each
        // (FAT stat costs several ms, and a listing does this per entry).
        time_t written, created;
        struct stat st;
        if (path.find("://") == std::string::npos && stat(path.c_str(), &st) == 0)
        {
            written = st.st_mtime;
            created = st.st_ctime;
        }
        else
        {
            written = mfile->getLastWrite();
            created = mfile->getCreationTime();
        }
        r.props["D:creationdate"] = formatISO8601(created);
        r.props["D:getlastmodified"] = formatTime(written);
        r.props["D:getetag"] = mstr::sha1(path + std::to_string(written));

        std::string leaf = getLeafName(path);
        r.props["D:displayname"] = util_html_escape(leaf.empty() ? "/" : leaf);
        r.props["D:supportedlock"] = SUPPORTED_LOCK;
        r.props["D:lockdiscovery"] = lockDiscoveryXML(path);

        r.isCollection = mfile->isDirectory();
        if (!r.isCollection)
        {
            r.props["D:getcontentlength"] = std::to_string(mfile->size);
            r.props["D:getcontenttype"] = HttpServer::mime_type(path.c_str());
        }
        else
        {
            if (r.href.empty() || r.href.back() != '/')
                r.href += '/';
            uint64_t avail, used;
            if (top && quotaFor(path, avail, used))
            {
                r.props["D:quota-available-bytes"] = std::to_string(avail);
                r.props["D:quota-used-bytes"] = std::to_string(used);
            }
        }
    }
    else
    {
        r.status = "HTTP/1.1 404 Not Found";
    }

    sendMultiStatusResponse(resp, r);

    if (r.isCollection && recurse > 0)
    {
        if (path == "/")
        {
            auto sdFile = std::unique_ptr<MFile>(MFSOwner::File("/sd"));
            if (sdFile && sdFile->exists())
                sendPropResponse(resp, "/sd", recurse - 1, nullptr, false);
        }

        mfile->rewindDirectory();
        MFile *de;
        while (!resp.sendFailed() && (de = mfile->getNextFileInDir()) != nullptr)
        {
            std::unique_ptr<MFile> entry(de);
            if (entry->name == "." || entry->name == "..")
                continue;
            if (isJunkLeafName(entry->name))
                continue;
            // Use path + name so local WebDAV paths are preserved even when
            // this directory's MFile was redirected to a remote base_url.
            // Pass the entry as a hint: it already has is_dir and size set from
            // the directory listing, so sendPropResponse skips the MFSOwner::File()
            // lookup and the extra network round-trips for exists()/isDirectory().
            sendPropResponse(resp, path + "/" + entry->name, recurse - 1, entry.get(), false);
        }
    }

    return 0;
}

bool Server::interferes(Request &req, int method, const std::string &inUse, bool beingWritten)
{
    auto touches = [&](const std::string &uri) {
        std::string path = uri.empty() ? "" : uriToPath(uri);
        return !path.empty() && pathsOverlap(path, inUse);
    };

    switch (method)
    {
    case HTTP_GET:
        return beingWritten && touches(req.getPath());
    case HTTP_COPY:
        return (beingWritten && touches(req.getPath())) || touches(req.getDestination());
    case HTTP_MOVE:
        return touches(req.getPath()) || touches(req.getDestination());
    case HTTP_DELETE:
    case HTTP_MKCOL:
    case HTTP_PUT:
        return touches(req.getPath());
    case HTTP_LOCK:
    {
        // This only creates a missing file. Clients refresh the lock on a file they are sending.
        struct stat info;
        return touches(req.getPath()) && stat(inUse.c_str(), &info) != 0;
    }
    default:
        return false;
    }
}

// http entry points
int Server::doCopy(Request &req, Response &resp)
{
    if (req.getDestination().empty())
        return 400;

    std::string source = uriToPath(req.getPath());
    std::string destination = uriToPath(req.getDestination());

    if (source.empty() || destination.empty())
        return 403;

    if (isFilteredJunkPath(source) || isFilteredJunkPath(destination))
    {
        auto dstFile = webdav_mfile(destination);
        bool destinationExists = dstFile && dstFile->exists();
        return destinationExists ? 204 : 201;
    }

    // Replacing the destination would delete the source with it, and a folder
    // cannot be copied into itself.
    if (pathsOverlap(source, destination))
        return 403;

    {
        auto srcFile = webdav_mfile(source);
        if (!srcFile || !srcFile->exists())
            return 404;
    }

    if (int ls = lockStatus(req, {destination}, true))
        return ls;

    int recurse =
        (req.getDepth() == Request::DEPTH_0) ? 0 : (req.getDepth() == Request::DEPTH_1) ? 1
                                                                                        : 32;

    auto dstCheck = webdav_mfile(destination);
    bool destinationExists = dstCheck && dstCheck->exists();

    if (!parentIsCollection(destination))
        return 409;

    if (destinationExists)
    {
        if (!req.getOverwrite())
            return 412;
        if (folderHoldsPrivateKey(destination))
            return 403;
        // Overwrite: T means DELETE the destination first (RFC 4918 9.8.4),
        // so a file can replace a folder and vice versa.
        if (!removeReplaced(destination))
        {
            configTouched(destination, true);
            return 500;
        }
    }

    int ret = mfile_copy_recursive(source, destination, recurse, true);
    {
        struct stat st;
        bool isDir = stat(source.c_str(), &st) == 0 ? S_ISDIR(st.st_mode) : true;
        configTouched(destination, isDir || destinationExists);
    }

    switch (ret)
    {
    case 0:
        if (destinationExists)
            return 204;

        return 201;

    case -ENOENT:
        return 409;

    case -ENOSPC:
        return 507;

    case -ENOTDIR:
    case -EISDIR:
    case -EEXIST:
        return 412;

    default:
        return 500;
    }

    return 0;
}

int Server::doDelete(Request &req, Response &resp)
{
    if (req.getDepth() != Request::DEPTH_INFINITY)
        return 400;

    std::string path = uriToPath(req.getPath());

    if (path.empty())
        return 403;

    if (isFilteredJunkPath(path))
        return 204;

    if (folderHoldsPrivateKey(path))
        return 403;

    if (int ls = lockStatus(req, {path}, true))
        return ls;

    struct stat st;
    bool isDir = stat(path.c_str(), &st) == 0 ? S_ISDIR(st.st_mode) : true;   // unknown: assume a folder

    int ret = mfile_rm_rf(path);
    configTouched(path, isDir);
    if (ret < 0)
        return stat(path.c_str(), &st) == 0 ? 500 : 404;

    dropLocks(path);

    return 204;
}

// Headers GET and HEAD share: validators, type, ranges.
// The ETag of a resource: GET/HEAD send it and If-header [etag] conditions
// compare against it, so both must come from here. "" when it does not exist.
std::string Server::etagFor(const std::string &path)
{
    time_t written;
    struct stat st;
    if (path.find("://") == std::string::npos && stat(path.c_str(), &st) == 0)
        written = st.st_mtime;
    else
    {
        auto mf = webdav_mfile(path);
        if (!mf || !mf->exists())
            return "";
        written = mf->getLastWrite();
    }
    return mstr::sha1(path + std::to_string(written));
}

void Server::setFileHeaders(Response &resp, const std::string &path, MFile *mfile)
{
    resp.setHeader("ETag", etagFor(path));
    resp.setHeader("Last-Modified", formatTime(mfile->getLastWrite()));
    resp.setHeader("Content-Type", HttpServer::mime_type(path.c_str()));
    resp.setHeader("Accept-Ranges", "bytes");
}

// Raw bytes of a file: no template substitution, no .gz swap. A known size
// is sent with Content-Length (and honours a single Range); a stream that
// reports size 0 but has data is sent chunked. Returns 200/206/416 when the
// response has been sent, <0 when it failed part way (connection must
// close), or an error status for the caller to send.
int Server::doGet(Request &req, Response &resp)
{
    std::string path = uriToPath(req.getPath());

    if (path.empty())
        return 403;

    if (isFilteredJunkPath(path))
        return 404;

    auto mfile = webdav_mfile(path);
    if (!mfile || !mfile->exists())
        return 404;

    if (mfile->isDirectory())
        return 405;

    auto stream = mfile->getSourceStream(std::ios_base::in);
    if (!stream || !stream->isOpen())
        return 404;

    // Internal DMA-capable RAM, like doPut, when it leaves DMA headroom for the
    // SD driver; otherwise PSRAM (the SD driver reads one bounced sector at a
    // time, which is slower but keeps the small DMA buffers available).
    int chunkSize = 0;
    uint8_t *chunk = dav_alloc_chunk(chunkSize);
    if (!chunk) {
        stream->close();
        return 500;
    }

    setFileHeaders(resp, path, mfile.get());

    uint64_t size = stream->size();
    uint32_t first_read = 0;
    // A disk image entry's size is only a directory estimate: stream it
    // chunked (no Content-Length, no ranges) until the block chain ends.
    bool known = !stream->sizeIsEstimate();
    if (!known || size == 0)
    {
        // Either a 0-byte file or a stream that does not know its size.
        first_read = stream->read(chunk, chunkSize);
        known = (first_read == 0);
        if (known)
            size = 0;
    }

    int status = 200;
    uint64_t from = 0, to = size ? size - 1 : 0;   // inclusive
    if (known && size > 0)
    {
        ByteRange r;
        switch (parseRange(req.getHeader("Range"), size, r))
        {
        case RangeResult::Satisfiable:
            if (stream->seek(r.first))
            {
                status = 206;
                from = r.first;
                to = r.last;
                char cr[64];
                snprintf(cr, sizeof(cr), "bytes %llu-%llu/%llu", (unsigned long long)from,
                         (unsigned long long)to, (unsigned long long)size);
                resp.setHeader("Content-Range", cr);
            }
            break;
        case RangeResult::Unsatisfiable:
        {
            char cr[48];
            snprintf(cr, sizeof(cr), "bytes */%llu", (unsigned long long)size);
            resp.setHeader("Content-Range", cr);
            free(chunk);
            stream->close();
            resp.sendHeadersRaw(416, 0, true);
            return 416;
        }
        default:
            break;
        }
    }
    else if (known)
    {
        ByteRange r;
        if (parseRange(req.getHeader("Range"), 0, r) == RangeResult::Unsatisfiable)
        {
            resp.setHeader("Content-Range", "bytes */0");
            free(chunk);
            stream->close();
            resp.sendHeadersRaw(416, 0, true);
            return 416;
        }
    }

    int64_t t0 = esp_timer_get_time();
    uint64_t sent = 0;
    bool ok;
    if (known)
    {
        uint64_t want = size ? to - from + 1 : 0;
        ok = resp.sendHeadersRaw(status, want, true);
        while (ok && sent < want)
        {
            uint32_t n = stream->read(chunk, (uint32_t)std::min<uint64_t>(want - sent, chunkSize));
            if (n == 0)
            {
                ok = false;   // file shorter than it said: the client sees a short body
                break;
            }
            ok = resp.sendRaw((const char *)chunk, n);
            sent += n;
        }
    }
    else
    {
        // Unknown length: chunked framing by hand.
        ok = resp.sendHeadersRaw(200, 0, false);
        uint32_t n = first_read;
        while (ok && n > 0)
        {
            char hex[16];
            int hl = snprintf(hex, sizeof(hex), "%x\r\n", (unsigned)n);
            ok = resp.sendRaw(hex, hl) && resp.sendRaw((const char *)chunk, n) && resp.sendRaw("\r\n", 2);
            sent += n;
            n = stream->read(chunk, chunkSize);
        }
        ok = ok && resp.sendRaw("0\r\n\r\n", 5);
    }

    free(chunk);
    stream->close();

    int64_t ms = (esp_timer_get_time() - t0) / 1000;
    Debug_printv("GET %s %llu bytes in %lld ms (%u KB/s)%s", path.c_str(), (unsigned long long)sent, ms,
                 ms > 0 ? (unsigned)(sent / ms) : 0, ok ? "" : " FAILED");

    return ok ? status : -1;
}

int Server::doHead(Request &req, Response &resp)
{
    std::string path = uriToPath(req.getPath());

    if (path.empty())
        return 403;

    if (isFilteredJunkPath(path))
        return 404;

    auto mfile = webdav_mfile(path);
    if (!mfile || !mfile->exists())
        return 404;

    if (mfile->isDirectory())
    {
        resp.sendHeadersRaw(200, 0, true);
        return 200;
    }

    uint64_t size = mfile->size;
    auto stream = mfile->getSourceStream(std::ios_base::in);
    if (stream && stream->isOpen())
    {
        size = stream->size();
        stream->close();
    }

    setFileHeaders(resp, path, mfile.get());
    resp.sendHeadersRaw(200, size, true);
    return 200;
}

// Read a small request body (a LOCK's lockinfo) into a string.
static std::string readSmallBody(Request &req, size_t cap = 2048)
{
    std::string body;
    char buf[256];
    req.handleExpect();
    if (req.isChunked())
    {
        int r;
        while ((r = req.readBodyChunked(buf, sizeof(buf))) > 0)
            if (body.size() < cap)
                body.append(buf, std::min<size_t>(r, cap - body.size()));
        return body;
    }
    int remaining = req.getContentLength();
    while (remaining > 0)
    {
        int r = req.readBody(buf, std::min(remaining, (int)sizeof(buf)));
        if (r <= 0)
            break;
        if (body.size() < cap)
            body.append(buf, std::min<size_t>(r, cap - body.size()));
        remaining -= r;
    }
    return body;
}

// The resource at path is gone: its locks, and those below it, go too.
void Server::dropLocks(const std::string &path)
{
    std::lock_guard<std::recursive_mutex> lockGuard(lockMu);
    locks.releaseUnder(path, lockNow());
}

int Server::lockStatus(Request &req, std::initializer_list<std::string> paths, bool removes)
{
    std::lock_guard<std::recursive_mutex> lockGuard(lockMu);
    time_t now = lockNow();
    std::string ifh = req.getHeader("If");
    if (!ifh.empty())
    {
        auto pathOf = [&](const std::string &resource) {
            return uriToPath(resource.empty() ? req.getPath() : req.localPath(resource));
        };
        auto held = [&](const std::string &resource, const std::string &token) {
            return locks.tokenCovers(token, pathOf(resource), now);
        };
        auto etagOf = [&](const std::string &resource) {
            std::string path = pathOf(resource);
            return path.empty() ? std::string() : etagFor(path);
        };
        if (!evalIfHeader(ifh, held, etagOf))
            return 412;
    }
    // Only the If header submits tokens (RFC 4918 10.4); Lock-Token is
    // UNLOCK's argument and means nothing on a write.
    for (const std::string &path : paths)
        if (removes ? locks.blocksRemoval(path, ifh, now) : locks.blocks(path, ifh, now))
            return 423;
    return 0;
}

std::string Server::activeLockXML(const Lock &l, time_t now)
{
    std::string s = "<D:activelock><D:locktype><D:write/></D:locktype>";
    s += l.shared ? "<D:lockscope><D:shared/></D:lockscope>" : "<D:lockscope><D:exclusive/></D:lockscope>";
    s += l.deep ? "<D:depth>infinity</D:depth>" : "<D:depth>0</D:depth>";
    if (!l.owner.empty())
        s += "<D:owner>" + l.owner + "</D:owner>";
    s += "<D:timeout>Second-" + std::to_string((long)(l.expires - now)) + "</D:timeout>";
    s += "<D:locktoken><D:href>" + l.token + "</D:href></D:locktoken>";
    s += "<D:lockroot><D:href>" + util_html_escape(pathToURI(l.path)) + "</D:href></D:lockroot>";
    s += "</D:activelock>";
    return s;
}

std::string Server::lockDiscoveryXML(const std::string &path)
{
    std::lock_guard<std::recursive_mutex> lockGuard(lockMu);
    time_t now = lockNow();
    std::string xml;
    for (const Lock &lock : locks.covering(path, now))
        xml += activeLockXML(lock, now);
    return xml;
}

int Server::doLock(Request &req, Response &resp)
{
    std::string path = uriToPath(req.getPath());
    std::string body = readSmallBody(req);

    if (path.empty())
        return 403;


    std::lock_guard<std::recursive_mutex> lockGuard(lockMu);
    time_t now = lockNow();
    uint32_t timeout = parseLockTimeout(req.getHeader("Timeout"));
    std::string ifToken = extractLockToken(req.getHeader("If"));
    std::string token;
    bool created = false;

    if (body.find("lockinfo") == std::string::npos)
    {
        // No lockinfo: a refresh of a lock named in the If header.
        // The refresh may be addressed to any resource the lock covers
        // (litmus indirect_refresh: a file inside a deep-locked folder).
        if (ifToken.empty() || !locks.tokenCovers(ifToken, path, now) ||
            locks.refresh(ifToken, timeout, now) != LockTable::Status::Ok)
            return 412;
        token = ifToken;
    }
    else
    {
        // Owner is echoed back verbatim (it is XML the client sent).
        std::string owner;
        size_t o = body.find("owner>");
        if (o != std::string::npos)
        {
            size_t start = o + 6;
            size_t close = body.find("owner>", start);
            if (close != std::string::npos)
            {
                size_t lt = body.rfind('<', close);
                if (lt != std::string::npos && lt > start)
                    owner = body.substr(start, lt - start);
            }
        }
        bool deep = req.getHeader("Depth") != "0";
        bool shared = body.find("shared") != std::string::npos &&
                      body.find("exclusive") == std::string::npos;

        switch (locks.acquire(path, deep, owner, timeout, now, token, shared))
        {
        case LockTable::Status::Conflict: return 423;
        case LockTable::Status::Full:     return 503;
        default: break;
        }

        // LOCK on an unmapped URL creates an empty resource (RFC 4918 7.3).
        auto mfile = webdav_mfile(path);
        if (!mfile || !mfile->exists())
        {
            std::unique_ptr<MFile> nf;
            if (path.find("://") != std::string::npos)
                nf.reset(MFSOwner::File(path));
            else
                nf.reset(new FlashMFile(path));
            auto st = nf ? nf->getSourceStream(std::ios_base::out) : nullptr;
            if (!st || !st->isOpen())
            {
                locks.release(path, token, now);
                return 409;   // parent collection missing
            }
            st->close();
            created = true;
        }
    }

    // Report the lock by its token: other locks may cover the path too.
    const Lock *held = locks.findToken(token, now);
    std::string xml = "<?xml version=\"1.0\" encoding=\"utf-8\"?>\r\n"
                      "<D:prop xmlns:D=\"DAV:\"><D:lockdiscovery>" + (held ? activeLockXML(*held, now) : std::string()) +
                      "</D:lockdiscovery></D:prop>\r\n";

    resp.setStatus(created ? 201 : 200);
    resp.setContentType("application/xml;charset=utf-8");
    resp.setHeader("Lock-Token", "<" + token + ">");
    resp.flushHeaders();
    resp.sendBody(xml.c_str(), xml.size());
    return created ? 201 : 200;
}

int Server::doMkcol(Request &req, Response &resp)
{
    if (req.getContentLength() != 0)
        return 415;

    std::string path = uriToPath(req.getPath());

    if (path.empty())
        return 403;

    if (isFilteredJunkPath(path))
        return 201;


    auto mfile = webdav_mfile(path);
    if (mfile && mfile->exists())
        return 405;

    size_t lastSlash = path.rfind('/');
    if (lastSlash != std::string::npos && lastSlash > 0) {
        auto parentFile = webdav_mfile(path.substr(0, lastSlash));
        if (!parentFile || !parentFile->exists())
            return 409;
    }

    if (int ls = lockStatus(req, {path}, false))
        return ls;

    if (!mfile || !mfile->mkDir())
        return 500;

    return 201;
}

int Server::doMove(Request &req, Response &resp)
{
    if (req.getDestination().empty())
        return 400;

    std::string source = uriToPath(req.getPath());
    if (source.empty())
        return 403;


    {
        auto srcFile = webdav_mfile(source);
        if (!srcFile || !srcFile->exists())
            return 404;
    }

    std::string destination = uriToPath(req.getDestination());
    if (destination.empty())
        return 403;

    if (isFilteredJunkPath(source) || isFilteredJunkPath(destination))
    {
        auto dstFile = webdav_mfile(destination);
        bool destinationExists = dstFile && dstFile->exists();
        return destinationExists ? 204 : 201;
    }

    if (folderHoldsPrivateKey(source))
        return 403;

    // On the SD card a name that differs only in case is the same file, so
    // that is a rename and there is no destination to replace.
    bool overlap = pathsOverlap(source, destination);
    bool changesCase = overlap && source != destination && source.size() == destination.size();
    if (overlap && !changesCase)
        return 403;

    if (int ls = lockStatus(req, {source, destination}, true))
        return ls;

    auto dstFile = webdav_mfile(destination);
    bool destinationExists = !changesCase && dstFile && dstFile->exists();

    if (!parentIsCollection(destination))
        return 409;

    {
        struct stat st;
        bool isDir = stat(source.c_str(), &st) == 0 ? S_ISDIR(st.st_mode) : true;
        configTouched(source, isDir || destinationExists);
        configTouched(destination, false);
    }

    if (destinationExists)
    {
        if (!req.getOverwrite())
            return 412;
        if (folderHoldsPrivateKey(destination))
            return 403;
    }

    // Before either way of moving: the copy below leaves secrets out, and then
    // the source would be deleted.
    if (folderMovePlantsPrivateKey(source, destination))
        return 403;

    if (!sameLocalFs(source, destination))
    {
        // Across filesystems (flash <-> /sd) or on a network path: copy, and
        // remove the source only once the whole copy has succeeded.
        if (destinationExists && !removeReplaced(destination))
            return 500;
        int ret = mfile_copy_recursive(source, destination, 32, true);
        if (ret == 0)
        {
            if (mfile_rm_rf(source) != 0)
                return 500;
            dropLocks(source);
            return destinationExists ? 204 : 201;
        }
        switch (ret)
        {
        case -ENOENT: return 409;
        case -ENOSPC: return 507;
        default:      return 500;
        }
    }

    // Same local filesystem: an instant rename, for files and whole folders.
    // The destination is deleted only when the rename says it is in the way:
    // FAT can find the source itself under another spelling of its name.
    int ret = ::rename(source.c_str(), destination.c_str());
    if (ret != 0 && destinationExists &&
        (errno == EEXIST || errno == ENOTEMPTY || errno == EISDIR || errno == ENOTDIR))
    {
        if (mfile_rm_rf(destination) != 0)
            return 500;
        ret = ::rename(source.c_str(), destination.c_str());
    }

    if (ret == 0)
    {
        dropLocks(source);
        if (destinationExists)
            return 204;

        return 201;
    }

    int err = errno;

    switch (err)
    {
    case ENOENT:
        return 409;

    case ENOSPC:
        return 507;

    case ENOTDIR:
    case EISDIR:
    case EEXIST:
        return 412;

    default:
        return 500;
    }
}

int Server::doOptions(Request &req, Response &resp)
{
    return 200;
}

int Server::doPropfind(Request &req, Response &resp)
{
    // The body names the properties wanted; every property is always
    // returned, but it must be read so the connection stays in step, and a
    // malformed one is a 400 (RFC 4918 9.1).
    const size_t bodyCap = 8192;
    std::string body = readSmallBody(req, bodyCap);
    if (body.size() < bodyCap && !xmlWellFormed(body))
        return 400;

    std::string path = uriToPath(req.getPath());

    if (path.empty())
        return 403;

    if (isFilteredJunkPath(path))
        return 404;


    if (req.getDepth() == Request::DEPTH_INFINITY && !req.getHeader("Depth").empty())
    {
        // RFC 4918 9.1: a server may refuse infinite depth.
        resp.setStatus(403);
        resp.setContentType("application/xml;charset=utf-8");
        resp.flushHeaders();
        static const char *body =
            "<?xml version=\"1.0\" encoding=\"utf-8\"?>\r\n"
            "<D:error xmlns:D=\"DAV:\"><D:propfind-finite-depth/></D:error>\r\n";
        resp.sendBody(body, strlen(body));
        return 403;
    }

    auto mfile = webdav_mfile(path);
    if (!mfile || !mfile->exists())
        return 404;

    // A missing Depth header means infinity (RFC 4918); answer it as 1
    // rather than refusing clients that leave it out.
    int recurse = (req.getDepth() == Request::DEPTH_0) ? 0 : 1;

    resp.setStatus(207);
    resp.setContentType("application/xml;charset=utf-8");
    resp.flushHeaders();

    xmlBuf.clear();
    emit(resp, "<?xml version=\"1.0\" encoding=\"utf-8\"?>\r\n<D:multistatus xmlns:D=\"DAV:\">\r\n");
    // Pass mfile as hint so sendPropResponse doesn't create a second MFile
    // for the same path, avoiding a duplicate exists()/isDirectory() round-trip.
    sendPropResponse(resp, path, recurse, mfile.get(), true);
    emit(resp, "</D:multistatus>\r\n");
    flushXML(resp);
    resp.closeChunk();

    return 207;
}

// The direct children of every <...:prop> element in a PROPPATCH body:
// the properties the client set or removed, as qualified names.
static std::vector<std::string> proppatchNames(const std::string &body)
{
    std::vector<std::string> names;
    size_t pos = 0;
    int depth = -1;   // -1 = outside a prop element
    while ((pos = body.find('<', pos)) != std::string::npos)
    {
        size_t end = body.find('>', pos);
        if (end == std::string::npos)
            break;
        std::string tag = body.substr(pos + 1, end - pos - 1);
        pos = end + 1;
        if (tag.empty() || tag[0] == '?' || tag[0] == '!')
            continue;
        bool closing = tag[0] == '/';
        bool selfClosing = tag.back() == '/';
        std::string name = tag.substr(closing ? 1 : 0);
        name = name.substr(0, name.find_first_of(" \t\r\n/"));
        std::string local = name.substr(name.find(':') == std::string::npos ? 0 : name.find(':') + 1);
        if (depth < 0)
        {
            if (!closing && local == "prop" && !selfClosing)
                depth = 0;
            continue;
        }
        if (closing)
        {
            if (depth == 0)
                depth = -1;   // </prop>
            else
                --depth;
            continue;
        }
        if (depth == 0)
            names.push_back(name);
        if (!selfClosing)
            ++depth;
    }
    return names;
}

// xmlns declarations from the body, so the echoed names keep their prefixes.
static std::string namespaceDecls(const std::string &body)
{
    std::string out;
    size_t pos = 0;
    while ((pos = body.find("xmlns:", pos)) != std::string::npos)
    {
        size_t eq = body.find('=', pos);
        if (eq == std::string::npos || eq + 1 >= body.size())
            break;
        char q = body[eq + 1];
        size_t close = body.find(q, eq + 2);
        if (close == std::string::npos)
            break;
        std::string decl = body.substr(pos, close + 1 - pos);
        if (decl.compare(0, 8, "xmlns:D=") != 0 && out.find(decl) == std::string::npos)
            out += " " + decl;
        pos = close + 1;
    }
    return out;
}

int Server::doProppatch(Request &req, Response &resp)
{
    std::string body = readSmallBody(req, 4096);
    std::string path = uriToPath(req.getPath());

    if (path.empty())
        return 403;

    if (isFilteredJunkPath(path))
        return 404;

    {
        auto mfile = webdav_mfile(path);
        if (!mfile || !mfile->exists())
            return 404;
    }

    if (int ls = lockStatus(req, {path}, false))
        return ls;

    std::string href = pathToURI(path);
    if (href.empty())
        return 403;

    // Dead properties are not stored, but each one the client sent is
    // reported as set: Explorer checks the response names its Win32* props.
    std::string s;
    s += "<?xml version=\"1.0\" encoding=\"utf-8\"?>\r\n";
    s += "<D:multistatus xmlns:D=\"DAV:\"" + namespaceDecls(body) + ">\r\n";
    s += "<D:response>\r\n";
    xmlElement(s, "D:href", util_html_escape(href));
    s += "<D:propstat>\r\n<D:prop>";
    for (const auto &n : proppatchNames(body))
        s += "<" + n + "/>";
    s += "</D:prop>\r\n";
    xmlElement(s, "D:status", "HTTP/1.1 200 OK");
    s += "</D:propstat>\r\n</D:response>\r\n</D:multistatus>\r\n";

    resp.setStatus(207);
    resp.setContentType("application/xml;charset=utf-8");
    resp.flushHeaders();
    resp.sendBody(s.c_str(), s.size());
    return 207;
}

int Server::doPut(Request &req, Response &resp)
{
    std::string path = uriToPath(req.getPath());

    if (path.empty())
        return 403;

    // Use FlashMFile for local paths so .gz files aren't routed to ArchiveMFileSystem
    // (ArchiveMFile::exists() always returns true, and it can't open a write stream).
    std::unique_ptr<MFile> mfile;
    if (path.find("://") != std::string::npos)
        mfile.reset(MFSOwner::File(path));
    else
        mfile.reset(new FlashMFile(path));

    if (isFilteredJunkPath(path))
    {
        bool exists = mfile && mfile->exists();
        discardRequestBody(req);
        return exists ? 200 : 201;
    }


    if (int ls = lockStatus(req, {path}, false))
    {
        discardRequestBody(req);
        return ls;
    }

    // RFC 4918 9.7.1: a PUT whose parent collection does not exist is 409.
    // The write stream would otherwise create the missing folders.
    if (!parentIsCollection(path))
    {
        discardRequestBody(req);
        return 409;
    }

    bool exists = mfile && mfile->exists();

    errno = 0;
    auto stream = mfile ? mfile->getSourceStream(std::ios_base::out) : nullptr;
    if (!stream || !stream->isOpen())
    {
        // The parent exists (checked above), so this is never a 404.
        int err = errno;
        discardRequestBody(req);
        if (exists && mfile->isDirectory())
            return 405;                 // RFC 4918 9.7.2: PUT on a collection
        switch (err)
        {
        case ENOSPC: return 507;
        case EACCES:
        case EROFS:  return 403;
        default:     return 500;
        }
    }

    // Received bytes are collected into one buffer and written to the stream
    // only when it is full: httpd_req_recv returns about one TCP segment per
    // call. The buffer is internal DMA-capable RAM on purpose: from a PSRAM
    // buffer the SD driver bounces every 512-byte sector through its own
    // buffer as a separate single-block write. Measured on fujiloaf-rev0
    // (SDSPI, 4 MB PUT): 38.6 s inside write() from PSRAM, 11-12 s from DMA
    // RAM (see DAV_IO_BUF for the sizes measured). PSRAM is the fallback when
    // even the small internal chunk would leave too little DMA headroom.
    int chunkSize = 0;
    uint8_t *chunk = dav_alloc_chunk(chunkSize);
    if (!chunk) {
        stream->close();
        return 500;
    }

    req.handleExpect();

    int64_t t0 = esp_timer_get_time();
    uint32_t total = 0;      // bytes received
    int fill = 0;            // bytes waiting in chunk
    int status = 0;          // 0 = ok, else the HTTP status to return

    auto flush = [&]() -> bool {
        if (fill == 0)
            return true;
        if ((int)stream->write(chunk, fill) != fill)
            return false;
        fill = 0;
        return true;
    };

    if (req.isChunked())
    {
        // Transfer-Encoding: chunked (macOS Finder) -- no Content-Length; the
        // decoder returns 0 at end-of-body, <0 on error. On error the
        // connection is desynchronized; webdav_handler closes it.
        for (;;)
        {
            int r = req.readBodyChunked((char *)chunk + fill, chunkSize - fill);
            if (r == 0)
                break;
            if (r < 0) { status = 500; break; }
            fill += r;
            total += r;
            if (fill == chunkSize && !flush()) { status = 507; break; }
        }
    }
    else
    {
        uint32_t expected = req.getContentLength();
        while (total < expected)
        {
            int want = std::min<uint32_t>(expected - total, chunkSize - fill);
            int r = req.readBody((char *)chunk + fill, want);
            if (r <= 0) { status = 500; break; }   // peer gone or recv timeout
            fill += r;
            total += r;
            if (fill == chunkSize && !flush()) { status = 507; break; }
        }
    }

    if (status == 0 && !flush())
        status = 507;

    free(chunk);
    stream->close();
    if (status == 0 && stream->error())
        status = 507;                   // the final flush inside fclose() failed

    int64_t ms = (esp_timer_get_time() - t0) / 1000;
    Debug_printv("PUT %s %u bytes in %lld ms (%u KB/s)%s", path.c_str(), total, ms,
                 ms > 0 ? (unsigned)(total / ms) : 0, status ? " FAILED" : "");

    if (status == 0)
        configTouched(path, false);

    if (status != 0)
    {
        // Never leave a truncated file behind that looks like a good one.
        mfile->remove();
        return status;
    }

    return exists ? 200 : 201;
}

int Server::doUnlock(Request &req, Response &resp)
{
    std::lock_guard<std::recursive_mutex> lockGuard(lockMu);
    std::string path = uriToPath(req.getPath());
    if (path.empty())
        return 403;
    std::string token = extractLockToken(req.getHeader("Lock-Token"));
    if (token.empty() || locks.release(path, token, lockNow()) != LockTable::Status::Ok)
        return 409;
    return 204;
}
