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

// HTTP://  - Hypertext Transfer Protocol
// HTTPS:// - Hypertext Transfer Protocol Secure
// https://buger.dread.cz/simple-esp8266-https-client-without-verification-of-certificate-fingerprint.html
// https://forum.arduino.cc/t/esp8266-httpclient-library-for-https/495245

// WebDAV - Web Distributed Authoring and Versioning
// http://www.webdav.org/specs/
// 


#ifndef MEATLOAF_SCHEME_HTTP
#define MEATLOAF_SCHEME_HTTP

void http_set_insecure(bool v);

#include "meatloaf.h"
#include "meat_session.h"
#include "service/mdns.h"
#if !defined(DISABLE_HTML_QUERY) && !defined(MIN_CONFIG) && !defined(MEATLOAF_FS)   // MEATLOAF-GATE
#include "http/html_query.h"
#endif // !DISABLE_HTML_QUERY && !MIN_CONFIG && !MEATLOAF_FS  MEATLOAF-GATE

#include <esp_http_client.h>
#include <functional>
#include <map>

#include "../../../include/global_defines.h"
#include "../../../include/debug.h"

#include "Esp.h"
//#include "../../../include/version.h"
//#define PRODUCT_ID "MEATLOAF CBM"
//#define PLATFORM_DETAILS "C64; 6510; 2; NTSC; EN;" // Make configurable. This will help server side to select appropriate content.
#define USER_AGENT "MEATLOAF/%s (" PLATFORM_DETAILS ")"

#include "utils.h"

// Last TLS certificate-verification failure.
//
// esp_http_client reports only "connection failed" for a rejected
// certificate; the reason lives in the esp-tls error record handed to
// HTTP_EVENT_ERROR and is otherwise discarded.  Recorded in a global
// because a MeatHttpClient is shared per host:port while the callers that
// need the reason (wget, iecDrive) hold only the failed MFile/MStream --
// same rationale as http_set_insecure() above.
bool        http_had_tls_error();
std::string http_last_tls_error();   // long form, for the console
std::string http_last_tls_status();  // short uppercase form, for the CBM command channel
void        http_clear_tls_error();

#define HTTP_BLOCK_SIZE 256

// Largest range requested while a file is read from one end to the other. It is
// also the most that a seek has to drain to keep the connection.
#define HTTP_MAX_WINDOW 32768

class HTTPMSession;

class HTTPRequestContext {
public:
    std::string method = "GET";
    std::map<std::string, std::vector<std::string>> headers;
    std::string body;

    std::vector<std::string> responseHeaders;
    int responseStatus = 0;
    bool responseConsumed = false;

    void setMethod(const std::string& m);
    void setHeader(const std::string& name, const std::string& value);
    void appendHeader(const std::string& name, const std::string& value);
    void setBody(const std::string& b);
    void appendBody(const std::string& b);
    void clear();

    bool sendRequest(std::shared_ptr<HTTPMSession> session);

    bool hasMoreResponseHeaders() const { return !responseHeaders.empty(); }
    std::string popResponseHeader();

    void errorToIecStatus(int& errOut, std::string& msgOut) const;
    bool isHttpError() const { return responseStatus < 200 || responseStatus >= 300; }
};

class MeatHttpClient {
    esp_http_client_handle_t _http = nullptr;
    static esp_err_t _http_event_handler(esp_http_client_event_t *evt);
    int openAndFetchHeaders(esp_http_client_method_t method, uint32_t position, uint32_t size = HTTP_BLOCK_SIZE);

    // Go on reading at _position with a new range of (at least) size bytes.
    // Set rebuild if the connection cannot be used anymore.
    bool nextRange(uint32_t size, bool rebuild);

    // Size of the last range, 0 after a seek: see nextRange()
    uint32_t _window = 0;
    esp_http_client_method_t lastMethod = HTTP_METHOD_GET;

    std::function<int(char*, char*)> onHeader = [] (char*, char*){ return 0; };
    std::map<std::string, std::string> headers;

public:
    // Buffer for POST/PUT body data when streaming
    std::vector<uint8_t> postBuffer;

    // Buffer for POST response body to be read by C64 after POST completes
    std::vector<uint8_t> postResponse;

    // Preserved POST response that survives init() - used when switching from POST to GET
    std::vector<uint8_t> preservedPostResponse;

    // Preserved size of the POST response (since preservedPostResponse may be moved)
    uint32_t preservedPostResponseSize = 0;

    MeatHttpClient() { init(); }
    void init();

    ~MeatHttpClient() {
        // Don't call close() here - it may cause double-cleanup issues.
        // close() should be called explicitly before destruction.
        // If _http is still valid, do minimal cleanup.
        if (_http != nullptr) {
            esp_http_client_cleanup(_http);
            _http = nullptr;
        }
    }

    bool setHeader(const std::string header) {
        auto h = util_tokenize(header, ':');
        if (h.size() == 2) { headers[h[0]] = h[1]; return true; }
        return false;
    }
    std::string getHeader(std::string header) { return headers[header]; }

    bool GET(std::string url);
    bool POST(std::string url);
    bool PUT(std::string url);
    bool HEAD(std::string url);
    void clearHeaders() { headers.clear(); }

    bool processRedirectsAndOpen(uint32_t position, uint32_t size = HTTP_BLOCK_SIZE);
    bool open(std::string url, esp_http_client_method_t meth);
    bool reopen();
    // Is the last request of this (shared) client a GET of this URL?
    bool isServing(std::string dstUrl) const {
        mstr::replaceAll(dstUrl, " ", "%20");   // as open() does
        return lastMethod == HTTP_METHOD_GET && url == dstUrl;
    }
    void close();
    // Configure a deferred GET request that will be sent via perform()
    // in close().  Sets up URL, method, headers and marks the handle
    // as pending without calling openAndFetchHeaders() — needed after a
    // POST reuses the handle to avoid first_line_prepared corruption.
    bool configureDeferredGet();
    void setOnHeader(const std::function<int(char*, char*)> &f);
    bool seek(uint32_t pos);
    bool flush(uint32_t numBytes = 0); // Flush all remaining bytes if 0
    uint32_t read(uint8_t* buf, uint32_t size);
    uint32_t write(const uint8_t* buf, uint32_t size);

    bool _is_open = false;
    bool _exists = false;

    // When true, GETs request an open-ended range ("bytes=pos-") so the whole
    // remainder streams over one connection — used for bulk sequential reads
    // (archive extraction) to avoid the connection churn of many small ranges.
    bool _sequentialAccess = false;

    uint32_t available() { return _size - _position; }

    bool complete() {
        if (_http == nullptr) {
            if (!preservedPostResponse.empty())
                return _position >= (uint32_t)preservedPostResponse.size();
            return true;
        }
        return esp_http_client_is_complete_data_received(_http);
    }

    uint32_t _size = 0;
    uint32_t _range_size = 0;
    // _size is only what has arrived of a chunked response, which has no length
    bool _sizeIsReceived = false;

    // Last byte offset the currently open response can serve (inclusive), from
    // the Range header just sent. UINT32_MAX for an open-ended range. seek()'s
    // "already at pos" fast path needs it: being at the right offset says
    // nothing about how many bytes the current bounded range still holds.
    uint32_t _rangeEnd = UINT32_MAX;  // sentinel: no bounded range in force
    uint32_t _position = 0;
    size_t _error = 0;

    bool m_isWebDAV = false;
    bool m_isDirectory = false;
    bool isText = false;
    bool isFriendlySkipper = false;
    bool disableAutoRedirect = true;
    bool wasRedirected = false;
    std::string url;
    std::string contentDispositionFilename;
    std::string _httpOrigin; // origin (scheme://host:port) of current _http handle

    // Connection-reuse bookkeeping.  Keeping the TCP+TLS session alive across
    // requests is worth a lot here: a fresh HTTPS handshake costs ~3 s on this
    // hardware (software ECC, no accelerator), against ~0.1 s for a request on
    // an already-open connection.
    bool _connectionClose = false; // server sent "Connection: close" on the last response
    bool _reusedHandle = false;    // last init() reused the handle instead of rebuilding it

    bool _performPending = false;
    int lastRC = 0;
};

/********************************************************
 * HTTPMSession - HTTP Session Management
 ********************************************************/

class HTTPMSession : public MSession {
public:
    HTTPMSession(std::string host, uint16_t port = 80); // Default HTTP port is 80
    ~HTTPMSession() override;

    bool connect() override;
    void disconnect() override;
    bool keep_alive() override;

    // Get the scheme for this session type
    static std::string getScheme() { return "http"; }

    // Check if this session supports HTTPS
    bool isSecure() const { return this->port == 443; }

    std::shared_ptr<MeatHttpClient> client;
};


/********************************************************
 * HTTPMFile implementation
 ********************************************************/

class HTTPMFile: public MFile {
    std::shared_ptr<MeatHttpClient> getClient();
    std::shared_ptr<HTTPMSession> _session = nullptr;
    bool _headersFetched = false;

public:
    HTTPMFile() {};
    HTTPMFile(std::string path): MFile(path) {
        uint16_t http_port = port.empty() ? (scheme == "https" ? 443 : 80) : std::stoi(port);
        _session = SessionBroker::obtain<HTTPMSession>(host, http_port);
        if (!_session || !_session->isConnected()) {
            m_isNull = true;
            return;
        }
    };
    HTTPMFile(std::string path, std::string filename): MFile(path) {};
    ~HTTPMFile() override {
        // Client is managed by the session, do not close here
        // Reset session reference
        if (_session) {
            _session.reset();
        }
    }

    std::shared_ptr<MStream> getSourceStream(std::ios_base::openmode mode=std::ios_base::in) override;
    std::shared_ptr<MStream> getDecodedStream(std::shared_ptr<MStream> src) override;
    std::shared_ptr<MStream> createStream(std::ios_base::openmode mode) override;

    bool isDirectory() override;
    time_t getLastWrite() override;
    time_t getCreationTime() override;
    bool rewindDirectory() override;
    MFile* getNextFileInDir() override;
    bool mkDir() override;
    bool exists() override;
    bool remove() override;
    bool isText() override;
    bool rename(std::string dest) override { return false; };
    std::string getDownloadFilename() override;
};


/********************************************************
 * HTTPMStream Implementation
 ********************************************************/

class HTTPMStream: public MStream {
public:
    enum class FullModeState {
        SIMPLE,
        BUILDING_REQUEST,
        RESPONSE_HEADERS,
        RESPONSE_BODY
    };

    HTTPMStream(std::string path): MStream(path) {};
    HTTPMStream(std::string path, std::ios_base::openmode m): MStream(path) { mode = m; };
    ~HTTPMStream() { close(); };

    bool isOpen() override;
    bool isNetwork() override { return true; };

    bool open(std::ios_base::openmode mode) override;
    void close() override;

    uint32_t read(uint8_t* buf, uint32_t size) override;
    uint32_t write(const uint8_t *buf, uint32_t size) override;

    // For chunked responses _size grows as chunks arrive and equals _position after
    // each read, so the base available() would return 0 even with more data pending.
    // Return HTTP_BLOCK_SIZE as a hint when the connection is open but not yet complete.
    uint32_t available() override {
        if (_queuedSend) return 0;
        // Phase 2 query result (JSON / HTML): report exact remaining bytes so
        // the IEC bus handler (and JiffyDOS read-ahead) cannot over-read into
        // stale buffer content.
        if (_queryRequested) {
            if (_queryResultPos >= _queryResult.size()) return 0;
            return (uint32_t)_queryResult.size() - _queryResultPos;
        }
        if (!_responseBuffer.empty()) {
            uint32_t cnt = (uint32_t)_responseBuffer.size();
            if (_statusRequested && _statusEnd < cnt) cnt = _statusEnd;
            else if (_headersRequested && _headersEnd < cnt) cnt = _headersEnd;
            if (_responseBufPos >= cnt) return 0;
            return cnt - _responseBufPos;
        }
        if (_session && _session->client && !_session->client->postResponse.empty()) {
            uint32_t respAvail = (uint32_t)_session->client->postResponse.size() - _session->client->_position;
            if (respAvail > 0) return respAvail;
        }
        if (_size > _position) return _size - _position;
        // Simple mode with open connection: data may be available in the HTTP
        // client's internal buffer even if _size is 0 (chunked transfer, or
        // small payload already fully buffered by esp_http_client).  Return a
        // positive hint so readBufferData() tries to read rather than giving
        // up immediately.  esp_http_client_read() returns 0 at natural EOF.
        // Exclude full-mode (in|out) channels that init without an HTTP call.
        if (isOpen() && _session && _session->client && _session->client->_is_open &&
            !(mode & std::ios_base::out))
            return HTTP_BLOCK_SIZE;
        return 0;
    }

    bool seek(uint32_t pos) override;
    // Overridden away from MStream's: that one assigns _position before
    // delegating, and seek(uint32_t) needs this stream's real offset to tell
    // the shared MeatHttpClient where it actually is. See http.cpp.
    virtual bool seek(uint32_t pos, int mode) override;
    virtual bool seekPath(std::string path) override { return false; }

    void setSequentialAccess(bool on) override {
        if (_session && _session->client) _session->client->_sequentialAccess = on;
    }

    void setUtf8Mode(bool on) override {
        _utf8Mode = on;
    }

    bool handleCommand(const std::string& cmd);
    void performJsonQuery(const std::string& pointer);
#if !defined(DISABLE_HTML_QUERY) && !defined(MIN_CONFIG) && !defined(MEATLOAF_FS)   // MEATLOAF-GATE
    void performHtmlQuery(const std::string& cmd);
#endif // !DISABLE_HTML_QUERY && !MIN_CONFIG && !MEATLOAF_FS  MEATLOAF-GATE
    bool isFullMode() const { return fullMode != FullModeState::SIMPLE; }

protected:
    std::shared_ptr<HTTPMSession> _session = nullptr;

    // The session's I/O refcount is shared by every stream on the same
    // host:port, so each stream must contribute at most one count — an
    // unbalanced release would cancel out another stream's hold and expose
    // it to the SessionBroker sweep. These make acquire/release idempotent
    // per stream.
    void acquireSessionIO() {
        if (_session && !_io_held) { _session->acquireIO(); _io_held = true; }
    }
    void releaseSessionIO() {
        if (_session && _io_held) { _session->releaseIO(); _io_held = false; }
    }

private:
    friend class HTTPMFile;

    // Point the shared client back at this stream's URL if another request to
    // the same host took it. 'reclaimed' is set if a new request was made: the
    // client is then at offset 0.
    bool claimClient(bool &reclaimed);

    bool _io_held = false;

    HTTPRequestContext ctx;
    FullModeState fullMode = FullModeState::SIMPLE;
    bool _utf8Mode = false;
    bool _statusRequested = false;
    bool _headersRequested = false;
    std::string _statusBuffer;
    uint32_t _statusPos = 0;

    bool _queryRequested = false;
    std::string _queryResult;
    uint32_t _queryResultPos = 0;
    std::string _pendingJsonPointer;   // set by 'j' in handleCommand, executed in read()
    bool _jsonResultReady = false;     // true when JSON result is in _responseBuffer
#if !defined(DISABLE_HTML_QUERY) && !defined(MIN_CONFIG) && !defined(MEATLOAF_FS)   // MEATLOAF-GATE
    std::string _pendingHtmlQuery;     // set by 'hq' in handleCommand, executed in read()
    std::unique_ptr<HtmlQueryEngine> _htmlEngine;
#endif // !DISABLE_HTML_QUERY && !MIN_CONFIG && !MEATLOAF_FS  MEATLOAF-GATE

    std::string _cmdLine;
    bool _queuedSend = false;

    // Buffer the whole HTTP response after sendRequest() so the IEC
    // handler's aggressive readBufferData() pre-fetch can't consume
    // headers before the C64 requests them via "r-h"/"r-b"/"status".
    // Layout: [status\r][header1\r]...[headerN\r][\r][body bytes]
    std::vector<uint8_t> _responseBuffer;
    uint32_t _responseBufPos = 0;
    uint32_t _statusEnd = 0;       // one past the last byte of "200\r"
    uint32_t _headersEnd = 0;      // one past the last byte of "\r" blank line

    // Body bytes captured during open() so _queuedSend doesn't need a
    // live HTTP connection to build the response buffer.
    std::vector<uint8_t> _bodyCapture;
};

/********************************************************
 * HTTPMFileSystem Implementation
 ********************************************************/

class HTTPMFileSystem: public MFileSystem
{
public:
    HTTPMFileSystem(): MFileSystem("http") {
        isRootFS = true;
        service_type = "_http._tcp";
        //service_type = "_http-alt._tcp";
        //service_type = "_webdav._tcp";
    };

    bool handles(std::string name) override {
        if (mstr::equals(name, (char *)"http:", false)) return true;
        if (mstr::equals(name, (char *)"https:", false)) return true;
        return false;
    }

    MFile* getFile(std::string path) override {
        // If host is not specified, search for service records
        auto parser = PeoplesUrlParser::parseURL(path);
        if (parser->host.empty()) {
            path = "mdns://" + service_type;
            return new MDNSMFile(path);
        }
        return new HTTPMFile(path);
    }
};

#endif /* MEATLOAF_SCHEME_HTTP */
