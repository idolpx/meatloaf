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

#ifndef MEATLOAF_SESSION
#define MEATLOAF_SESSION

#include <string>
#include <memory>
#include <unordered_map>
#include <list>
#include <vector>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <ios>
#include <algorithm>
#include <atomic>
#include <functional>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include "../utils/string_utils.h"
#include "../utils/peoples_url_parser.h"
#ifndef TEST_NATIVE
#include "../device/iec/fuji.h"
#include "../device/iec/meatloaf.h"
#include "../console/Helpers/PWDHelpers.h"
#endif

#ifdef CONFIG_SPIRAM
#include <esp_psram.h>
#ifdef CONFIG_IDF_TARGET_ESP32
#include <esp32/himem.h>
#endif
#endif

#include "../../include/debug.h"

class MStream;  // Forward declaration

/********************************************************
 * Base Session Class
 ********************************************************/

class MSession {
public:
    // Cached file data shared across streams — persists for the session lifetime
    // Supports RAM (heap/HIMEM) and SD card backing stores.
    struct CachedFile : public std::enable_shared_from_this<CachedFile> {
        enum class Store { RAM, SD };

        uint32_t size;
        bool dirty;

        // Construct with known size (call allocate() separately)
        CachedFile(uint32_t s);

        // Construct with pre-allocated data (for SFTP direct buffer handoff)
        CachedFile(uint8_t* d, uint32_t s);

        ~CachedFile();
        CachedFile(const CachedFile&) = delete;
        CachedFile& operator=(const CachedFile&) = delete;

        // Allocate backing storage (HIMEM on ESP32+SPIRAM, heap otherwise)
        bool allocate();
        bool isAllocated() const;

        // Read/write with automatic HIMEM page mapping
        uint32_t read(uint32_t offset, uint8_t* buf, uint32_t count);
        uint32_t write(uint32_t offset, const uint8_t* buf, uint32_t count);

        // Load data from any MStream into backing store.
        // fileSize=0 streams until EOF. False, with nothing kept, when the data ends early.
        bool loadFromStream(MStream* stream, uint32_t fileSize = 0);

        // Create an SD-backed CachedFile at the given SD path.
        // isAllocated() checks for file existence on SD.
        // loadFromStream() writes data to SD; openStream() returns a stream to read it.
        static std::shared_ptr<CachedFile> forSD(const std::string& sdPath);

        // Open a stream over this CachedFile (RAM or SD-backed).
        // RAM-backed returns a CachedFileStream; SD-backed opens via MFSOwner.
        // Returns nullptr on failure.
        std::shared_ptr<MStream> openStream(std::ios_base::openmode mode = std::ios_base::in);

        // Global RAM cache keyed by request URL — call getRAMCached/setRAMCached
        // from openStreamWithCache() to cache any MStream in RAM.
        static std::shared_ptr<CachedFile> getRAMCached(const std::string& key);
        static void setRAMCached(const std::string& key, std::shared_ptr<CachedFile> cf);
        // Pass empty key to clear entire RAM cache.
        static void clearRAMCached(const std::string& key = "");

        // Generic HIMEM-aware loader — fill backing store via a callable
        // reader signature: uint32_t reader(uint8_t* buf, uint32_t n)
        template<typename ReaderFn>
        bool loadViaReader(uint32_t fileSize, ReaderFn&& reader) {
            size = fileSize;
            if (!allocate()) return false;
            Debug_printv("Reading %u bytes", fileSize);
#if defined(CONFIG_IDF_TARGET_ESP32) && defined(CONFIG_SPIRAM)
            if (m_useHimem) {
                uint32_t remaining = fileSize;
                uint32_t pageStart = 0;
                while (remaining > 0) {
                    uint32_t s = std::min(remaining, (uint32_t)ESP_HIMEM_BLKSZ);
                    uint8_t* ptr;
                    ESP_ERROR_CHECK(esp_himem_map(m_handle, s_range, pageStart, 0, ESP_HIMEM_BLKSZ, 0, (void**)&ptr));
                    uint32_t r = reader(ptr, s);
                    ESP_ERROR_CHECK(esp_himem_unmap(s_range, ptr, ESP_HIMEM_BLKSZ));
                    if (r != s) {
                        freeStorage();
                        return false;
                    }
                    pageStart += s;
                    remaining -= s;
                }
                return true;
            }
#endif
            uint32_t r = reader(m_data, fileSize);
            if (r != fileSize) {
                freeStorage();
                return false;
            }
            return true;
        }

        // Single-pass load when the decompressed size is NOT known up front
        // (compressed-only .xz/.bz2/.lz4 — bz2 stores no size at all). Grows a
        // PSRAM-backed buffer as `reader` produces bytes (reader returns 0 at
        // end), then hands ownership to a new CachedFile — one decompress, no
        // size probe, no internal-RAM staging. Returns nullptr on failure or if
        // the data exceeds maxSize. reader: uint32_t reader(uint8_t*, uint32_t).
        static std::shared_ptr<CachedFile> loadUnknownSize(
            const std::function<uint32_t(uint8_t*, uint32_t)>& reader,
            uint32_t maxSize = 8u * 1024u * 1024u);

    private:
        void freeStorage();

        // Stream a reader's output to a temp SD file (used when PSRAM can't
        // hold it). `existing`/`existingLen` are bytes already read into RAM
        // that get written first. Returns an SD-backed (delete-on-destroy)
        // CachedFile, or nullptr if no SD card is available.
        static std::shared_ptr<CachedFile> spillToSD(
            const std::function<uint32_t(uint8_t*, uint32_t)>& reader,
            const uint8_t* existing, uint32_t existingLen);

        Store m_store;
        bool m_tempSD = false;  // SD-backed temp: delete the file on destruction
        std::string m_sdPath;  // SD-backed only

        static std::unordered_map<std::string, std::shared_ptr<CachedFile>> s_ramCache;

#if defined(CONFIG_IDF_TARGET_ESP32) && defined(CONFIG_SPIRAM)
        esp_himem_handle_t m_handle;
        bool m_useHimem;
        static esp_himem_rangehandle_t s_range;
        static std::atomic<int> s_rangeUsed;
#endif
        uint8_t* m_data;  // heap pointer (used when HIMEM unavailable or on non-ESP32)
    };

    MSession(std::string key, std::string host = "", uint16_t port = 0)
        : key(key), host(host), port(port), connected(false),
          last_activity(std::chrono::steady_clock::now()),
          keep_alive_interval(30000) // Default 30 seconds
    {
        //Debug_printv("MSession created: %s", key.c_str());
    }

    virtual ~MSession() {
        //Debug_printv("MSession destroyed: %s", key.c_str());
        // Don't call disconnect() here - it's pure virtual
        // Derived classes should call disconnect() in their destructors
    }

    // Bound for the connect, in milliseconds; 0 means unbounded. A plain
    // member rather than a parameter on connect(): that virtual is implemented
    // by every protocol here (FTP, HTTP, SMB, NFS, AFP, ...) and widening its
    // signature to serve one of them would touch all of them.
    uint32_t connect_timeout_ms = 0;

    // Establish connection to the server
    virtual bool connect() = 0;

    // Close connection to the server
    virtual void disconnect() = 0;

    // Send keep-alive to maintain the connection
    virtual bool keep_alive() = 0;

    // Some sessions might need to refresh
    // SSDP, DNS-SD, DIAL, SMB SHARES, etc.
    virtual bool refresh() { return true; }

    // Check if session is connected
    virtual bool isConnected() const { return connected; }

    // Get unique key for this session (scheme://host:port)
    std::string getKey() const { return key; }

    // Get time since last activity in milliseconds
    uint32_t getIdleTime() const {
        auto now = std::chrono::steady_clock::now();
        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - last_activity);
        // Another task can stamp last_activity after `now` was read: that is
        // "just used", not the 49 days a negative count turns into.
        return elapsed.count() > 0 ? static_cast<uint32_t>(elapsed.count()) : 0;
    }

    // Update last activity timestamp
    void updateActivity() {
        last_activity = std::chrono::steady_clock::now();
        activity_count.fetch_add(1);
    }

    // Changes on every updateActivity(), so two equal readings mean nobody
    // used the session in between
    uint32_t getActivityCount() const { return activity_count.load(); }

    // Get keep-alive interval in milliseconds
    uint32_t getKeepAliveInterval() const { return keep_alive_interval; }

    // Set keep-alive interval in milliseconds (0 = disabled)
    void setKeepAliveInterval(uint32_t interval_ms) {
        keep_alive_interval = interval_ms;
    }

    // Grace period before a not-in-use session is disposed by the broker
    uint32_t getIdleGracePeriod() const { return idle_grace_period; }
    void setIdleGracePeriod(uint32_t ms) { idle_grace_period = ms; }

    void acquireIO() {
        io_active.fetch_add(1, std::memory_order_relaxed);
        updateActivity();
    }

    void releaseIO() {
        uint32_t current = io_active.load(std::memory_order_relaxed);
        if (current > 0) {
            io_active.fetch_sub(1, std::memory_order_relaxed);
        }
    }

    bool isBusy() const {
        return io_active.load(std::memory_order_relaxed) > 0;
    }

    // A session held by an open stream that does not show up in any drive or
    // console cwd (cast:// names a device, not this session's host) counts as
    // in use: the broker keeps it and runs its keep-alive while it is held.
    void hold() {
        holders.fetch_add(1, std::memory_order_relaxed);
        updateActivity();
    }

    void unhold() {
        uint32_t current = holders.load(std::memory_order_relaxed);
        while (current > 0 &&
               !holders.compare_exchange_weak(current, current - 1, std::memory_order_relaxed)) {
        }
    }

    bool isHeld() const {
        return holders.load(std::memory_order_relaxed) > 0;
    }

    // File cache — avoids re-downloading files for random-access container I/O
    // LRU eviction when exceeding max_file_cache_entries
    static constexpr size_t max_file_cache_entries = 10;

    std::shared_ptr<CachedFile> getCachedFile(const std::string& path) {
        auto it = file_cache.find(path);
        if (it != file_cache.end()) {
            // Move to front (most recently used)
            cache_order.remove(path);
            cache_order.push_front(path);
            return it->second;
        }
        return nullptr;
    }

    void cacheFile(const std::string& path, std::shared_ptr<CachedFile> file) {
        // Evict oldest if at capacity
        while (cache_order.size() >= max_file_cache_entries) {
            auto oldest = cache_order.back();
            cache_order.pop_back();
            file_cache.erase(oldest);
            Debug_printv("LRU evicted from file_cache: %s", oldest.c_str());
        }
        file_cache[path] = file;
        cache_order.remove(path);
        cache_order.push_front(path);
        Debug_printv("Cached file: %s (%u bytes), cache entries: %d", path.c_str(), file->size, file_cache.size());
    }

    void clearFileCache() {
        if (!file_cache.empty()) {
            Debug_printv("Clearing file cache (%d entries)", file_cache.size());
            file_cache.clear();
            cache_order.clear();
        }
    }

protected:
    std::string key;  // scheme://host:port
    std::string host;
    uint16_t port;
    std::string user;
    std::string password;
    bool connected;
    std::chrono::steady_clock::time_point last_activity;
    uint32_t keep_alive_interval;  // in milliseconds
    uint32_t idle_grace_period = 5000;  // ms before a not-in-use session is disposed
    std::unordered_map<std::string, std::shared_ptr<CachedFile>> file_cache;
    std::list<std::string> cache_order;  // LRU order (front = most recent)
    std::atomic<uint32_t> activity_count{0};
    std::atomic<uint32_t> io_active{0};
    std::atomic<uint32_t> holders{0};
};

// Holds a session for one slow request, so the broker does not disconnect it
// half way. The idle time starts over when the request ends.
class SessionHold
{
public:
    explicit SessionHold(MSession &session) : _session(session)
    {
        _session.hold();
    }
    ~SessionHold()
    {
        _session.updateActivity();
        _session.unhold();
    }
    SessionHold(const SessionHold &) = delete;
    SessionHold &operator=(const SessionHold &) = delete;

private:
    MSession &_session;
};


/********************************************************
 * Session Broker
 ********************************************************/

class SessionBroker {
private:
#ifdef TEST_NATIVE
    friend struct SessionBrokerTestAccess;
    inline static std::string test_in_use_key;
#endif
    static std::unordered_map<std::string, std::shared_ptr<MSession>> session_repo;
    static std::chrono::steady_clock::time_point last_keep_alive_check;
    static bool task_running;
    static bool system_shutdown;  // Flag to indicate system is shutting down
    static SemaphoreHandle_t _mutex;

    static void lock() {
        if (_mutex) xSemaphoreTake(_mutex, portMAX_DELAY);
    }
    static void unlock() {
        if (_mutex) xSemaphoreGive(_mutex);
    }

    // Extract scheme://host from session key (e.g., "tnfs://host:16384" -> "tnfs://host")
    static std::string session_host_key(const std::string& key) {
        // Find the last colon (after port)
        size_t last_colon = key.rfind(':');
        if (last_colon == std::string::npos) return key;
        // Return scheme://host (without port)
        return key.substr(0, last_colon);
    }

    // Check if path matches session key (comparing host, tolerating scheme differences)
    static bool path_matches_session(const std::string& path, const std::string& key) {
        std::string hostKey = session_host_key(key);
        // Strip trailing slash from path for comparison
        std::string p = path;
        if (!p.empty() && p.back() == '/') p.pop_back();
        // Check if path starts with scheme://host (ignoring port)
        if (!p.empty() && mstr::startsWith(p.c_str(), hostKey.c_str())) {
            return true;
        }
        // HTTP/HTTPS equivalence: session keys always use "http://" (from getScheme())
        // but CWD paths use the original scheme ("https://"). Compare hosts directly.
        auto keyParsed = PeoplesUrlParser::parseURL(key);
        auto pathParsed = PeoplesUrlParser::parseURL(path);
        if (!keyParsed->host.empty() && !pathParsed->host.empty() &&
            keyParsed->host == pathParsed->host) {
            return true;
        }
        // Also match when path is just the scheme root (e.g. "mdns://" matches "mdns://mdns:0")
        auto schemeEnd = key.find("://");
        if (schemeEnd != std::string::npos) {
            std::string schemeRoot = key.substr(0, schemeEnd + 3); // e.g. "mdns://"
            if (path == schemeRoot) {
                return true;
            }
            // Hostless paths in the same scheme use the session's default host
            // (e.g. console cwd "csip:/" after "cd csip://" keeps the
            // "csip://commodoreserver.com:1541" session alive). Note the cwd
            // may be normalized to a single slash ("csip:/...").
            std::string schemePrefix = key.substr(0, schemeEnd + 1); // e.g. "csip:"
            if (pathParsed != nullptr && pathParsed->host.empty() &&
                mstr::startsWith(path.c_str(), schemePrefix.c_str())) {
                return true;
            }
            // Port-0 sessions use a dummy host (e.g. "mdns://mdns:0") and serve the whole
            // scheme namespace — any path starting with the same scheme keeps them alive.
            size_t last_colon = key.rfind(':');
            if (last_colon != std::string::npos && key.substr(last_colon + 1) == "0" &&
                mstr::startsWith(path.c_str(), schemeRoot.c_str())) {
                return true;
            }
        }
        return false;
    }

    // Check if a session is currently in use by any active drive or console
    static bool is_session_in_use(const std::string& key) {
#ifdef TEST_NATIVE
        // The native test build has no drives and no console (the device layer
        // isn't compiled — see the include guard above, and the same pattern in
        // meat_media.h), so nothing holds a session unless a test says so.
        return key == test_in_use_key;
#else
        // Check fuji disk slots (devices 4-11 etc.)
        for (int i = 0; i < MAX_DISK_DEVICES; i++) {
            auto drive = Meatloaf.get_disks(i);
            if (drive != nullptr) {
                auto cwd = drive->disk_dev.getCWD();
                if (path_matches_session(cwd, key)) {
                    return true;
                }
            }
        }
        // Check the Meatloaf device (#30) — not in _fnDisks array
        if (path_matches_session(Meatloaf.getCWD(), key)) {
            return true;
        }
        // Check console current path (URL copy - the console may replace
        // its path object concurrently on another task)
        auto consoleUrl = ESP32Console::getCurrentPathUrl();
        if (!consoleUrl.empty() && path_matches_session(consoleUrl, key)) {
            return true;
        }
        return false;
#endif
    }

    // Why service() removes a session
    enum class Removal { Unused, Disconnected };

    // A session service() has decided to remove, as it was at that moment.
    // Only a weak_ptr: the session must be able to die with its repo entry.
    struct Candidate {
        std::string key;
        std::weak_ptr<MSession> session;
        Removal why;
        uint32_t activity;
    };

    static bool is_wanted(const std::string& key, const MSession& session) {
        return is_session_in_use(key) || session.isHeld();
    }

    // The one test for removing a session, used when service() collects it and
    // again just before it is disposed
    static bool removal_due(Removal why, bool wanted, const MSession& session) {
        if (session.isBusy()) return false;
        if (why == Removal::Disconnected) return !session.isConnected();
        // Grace period: keep sessions alive if recently active, since CWD isn't
        // updated until after file loading completes.
        // Per-session so e.g. the console exec session can linger 3 min.
        return !wanted && session.getIdleTime() >= session.getIdleGracePeriod();
    }

    // False when another task used, revived or replaced the session since it
    // was collected (caller must hold mutex)
    static bool still_due(const Candidate& c) {
        auto it = session_repo.find(c.key);
        if (it == session_repo.end()) return false;
        const auto& session = it->second;
        if (c.session.owner_before(session) || session.owner_before(c.session)) return false;
        bool wanted = c.why == Removal::Unused && is_wanted(c.key, *session);
        return removal_due(c.why, wanted, *session) && session->getActivityCount() == c.activity;
    }

    // FreeRTOS task function
    static void session_service_task(void* arg) {
        //Debug_printv("SessionBroker task started on core %d", xPortGetCoreID());
        while (task_running) {
            if (system_shutdown) break;  // Fast exit on shutdown
            service();
            vTaskDelay(pdMS_TO_TICKS(1000)); // Check every 1 second
        }
        vTaskDelete(NULL);
    }

    // Internal dispose by key (no lock, caller must hold mutex)
    static void disposeByKey(const std::string& key) {
        auto it = session_repo.find(key);
        if (it != session_repo.end()) {
            //Debug_printv("Disposing session: %s", key.c_str());
            // Disconnect explicitly: a stale shared_ptr held elsewhere would
            // otherwise keep the destructor (and the socket close) from
            // running when the repo entry is erased
            if (it->second != nullptr && !it->second->isBusy())
                it->second->disconnect();
            session_repo.erase(it);
        }
        Debug_memory();
    }

public:
    // Initialize and start the SessionBroker service task
    // This creates a FreeRTOS task on CPU0 to periodically call service()
    static void setup() {
        if (task_running) {
            Debug_printv("SessionBroker task already running");
            return;
        }

        if (!_mutex) {
            _mutex = xSemaphoreCreateMutex();
        }

        task_running = true;
        //Debug_printv("Starting SessionBroker service task");

        // Create task on CPU0 (same core as WiFi)
        // Lower priority than IEC bus task
        // Increased stack size to 8192 for HTTP/TNFS network session operations
        xTaskCreatePinnedToCore(
            session_service_task,    // Task function
            "session_broker",        // Task name
            8192,                    // Stack size
            NULL,                    // Parameters
            5,                       // Priority (lower than IEC bus priority 17)
            NULL,                    // Task handle
            0                        // Core 0 (WiFi core)
        );
    }

    // Stop the SessionBroker service task
    static void shutdown() {
        Debug_printv("Stopping SessionBroker service task");
        system_shutdown = true;  // Set shutdown flag BEFORE clearing sessions
        task_running = false;
        lock();
        session_repo.clear();
        unlock();
    }

    // Check if system is shutting down
    static bool isShuttingDown() {
        return system_shutdown;
    }

    // Find an existing session by key (does not create)
    template<class T>
    static std::shared_ptr<T> find(const std::string& key) {
        lock();
        auto it = session_repo.find(key);
        if (it != session_repo.end()) {
            auto session = std::static_pointer_cast<T>(it->second);
            session->updateActivity();  // Keep session alive while in use
            unlock();
            return session;
        }
        unlock();
        return nullptr;
    }

    // Add a session to the repo
    static void add(const std::string& key, std::shared_ptr<MSession> session) {
        lock();
        session_repo.insert(std::make_pair(key, session));
        session->updateActivity();
        unlock();
    }

    // Obtain a session (creates if doesn't exist, returns existing if found)
    // connect_timeout_ms bounds the connect this call may make, in
    // milliseconds; 0 (the default, so every existing caller is unchanged)
    // leaves it unbounded. It has to be a parameter HERE rather than something
    // the caller sets on the returned session, because obtain() both creates
    // AND connects: by the time it returns, the connect has already happened.
    template<class T>
    static std::shared_ptr<T> obtain(std::string host, uint16_t port = 0,
                                     uint32_t connect_timeout_ms = 0) {
        // Construct key directly from scheme, host, and port to avoid creating temporary session
        std::string scheme = T::getScheme();  // e.g., "tnfs", "csip", "ftp"
        std::string key = scheme + "://" + host + ":" + std::to_string(port);

        // Return existing session if found
        auto existing = find<T>(key);
        if (existing) {
            return existing;
        }

        // Create and connect new session
        auto newSession = std::make_shared<T>(host, port);
        newSession->connect_timeout_ms = connect_timeout_ms;
        if (newSession->connect()) {
            add(key, newSession);
            return newSession;
        }

        Debug_printv("Failed to create session: %s", key.c_str());
        return nullptr;
    }

    // Dispose of a session by key
    static void dispose(const std::string& key) {
        lock();
        disposeByKey(key);
        unlock();
    }

    // Take a session out of the repo; the caller disconnects it. False when it is no longer
    // there, also when another session has its key by now.
    static bool remove(const std::shared_ptr<MSession>& session)
    {
        lock();
        auto entry = session_repo.find(session->getKey());
        bool found = entry != session_repo.end() && entry->second == session;
        if (found) session_repo.erase(entry);
        unlock();
        return found;
    }

    // Dispose of a session now instead of at the next service() passes, unless somebody else has or
    // uses it. Tested under the lock, so no other task can obtain it in between.
    // session is the caller's only reference; with the repo's own that makes two.
    template<class T>
    static bool disposeIfUnused(const std::shared_ptr<T>& session) {
        lock();
        const std::string key = session->getKey();
        auto it = session_repo.find(key);
        const bool due = it != session_repo.end() && it->second == session && session.use_count() == 2 &&
                         !session->isBusy() && !is_wanted(key, *session);
        if (due) disposeByKey(key);
        unlock();
        return due;
    }

    // Process keep-alive for all sessions
    static void service() {
        auto now = std::chrono::steady_clock::now();
        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - last_keep_alive_check);

        // Check every 1 second
        if (elapsed.count() < 1000) {
            return;
        }

        last_keep_alive_check = now;

        // Collect sessions that need keep-alive or removal under lock
        std::vector<Candidate> to_remove;
        std::vector<std::pair<std::string, std::shared_ptr<MSession>>> to_check;

        lock();
        for (auto& pair : session_repo) {
            auto& session = pair.second;
            const std::string& key = pair.first;

            // Read before the checks, so a use during them is noticed later
            uint32_t activity = session->getActivityCount();

            // A session NOT in use by any drive or console goes once its grace
            // period is over; one in use goes when its connection is lost
            bool wanted = is_wanted(key, *session);
            Removal why = wanted ? Removal::Disconnected : Removal::Unused;
            if (removal_due(why, wanted, *session)) {
                //Debug_printv("Session not in use, removing: %s", key.c_str());
                to_remove.push_back({key, session, why, activity});
                continue;
            }

            if (!wanted || session->isBusy()) {
                continue;  // Within its grace period, or busy
            }

            // Session is in use - check if it needs keep-alive
            uint32_t idle_time = session->getIdleTime();
            uint32_t keep_alive_interval = session->getKeepAliveInterval();
            if (idle_time >= keep_alive_interval && keep_alive_interval > 0) {
                to_check.push_back(pair);
            }
        }
        unlock();

        // Run keep-alive checks outside the lock (network I/O)
        for (auto& pair : to_check) {
            // Debug_printv("Sending keep-alive to: %s (idle: %ums)",
            //            pair.first.c_str(), pair.second->getIdleTime());

            if (!pair.second->keep_alive()) {
                Debug_printv("Keep-alive failed for: %s, attempting reconnect", pair.first.c_str());
                // Try to re-establish the connection
                if (!pair.second->connect()) {
                    Debug_printv("Reconnect failed for: %s", pair.first.c_str());
                    to_remove.push_back({pair.first, pair.second, Removal::Disconnected,
                                         pair.second->getActivityCount()});
                } else {
                    Debug_printv("Reconnected successfully: %s", pair.first.c_str());
                }
            }
        }

        // Remove what is still due: the keep-alives above can take seconds, and
        // another task may have taken a session back in that time
        if (!to_remove.empty()) {
            lock();
            for (const auto& c : to_remove) {
                if (!still_due(c)) continue;
                Debug_printv("Removing session: %s", c.key.c_str());
                disposeByKey(c.key);
            }
            Debug_printv("Active sessions: %d", session_repo.size());
            unlock();
        }
    }

    // Get session count
    static size_t count() {
        lock();
        size_t c = session_repo.size();
        unlock();
        return c;
    }

    // Clear all sessions
    static void clear() {
        lock();
        Debug_printv("Clearing all sessions");
        session_repo.clear();
        unlock();
    }

    static void dump() {
        Debug_printv("sessions[%d]", session_repo.size());
        for(auto& pair : session_repo) {
            Debug_printv("key[%s] size[%d]", pair.first.c_str(), sizeof(*pair.second));
        }
    }
};


#endif // MEATLOAF_SESSION
