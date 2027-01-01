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

#include "http.h"

#include <esp_idf_version.h>
#include <esp_crt_bundle.h>
#include <esp_tls.h>
#include <mbedtls/x509.h>
#include <algorithm>
#include <cctype>
#include <cstring>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <mutex>

#include "meatloaf.h"
#include "meat_session.h"

#include "../../../include/debug.h"
//#include "../../../include/global_defines.h"

#include <cJSON.h>
#include <cJSON_Utils.h>

/********************************************************
 * HTTPRequestContext implementation
 ********************************************************/

void HTTPRequestContext::setMethod(const std::string& m) {
    method = m;
    mstr::toUpper(method);
}

void HTTPRequestContext::setHeader(const std::string& name, const std::string& value) {
    std::string key = name;
    mstr::toLower(key);
    headers[key] = {value};  // replaces any existing values for this key
}

void HTTPRequestContext::appendHeader(const std::string& name, const std::string& value) {
    std::string key = name;
    mstr::toLower(key);
    headers[key].push_back(value);
}

void HTTPRequestContext::setBody(const std::string& b) {
    body = b;
}

void HTTPRequestContext::appendBody(const std::string& b) {
    body += b;
}

void HTTPRequestContext::clear() {
    method = "GET";
    headers.clear();
    body.clear();
    responseHeaders.clear();
    responseStatus = 0;
    responseConsumed = false;
}

bool HTTPRequestContext::sendRequest(std::shared_ptr<HTTPMSession> session) {
    if (!session || !session->client) {
        responseStatus = -1;  // local: no session
        return false;
    }

    auto& client = *session->client;

    // Reset response header buffer BEFORE dispatch — onHeader may fire synchronously.
    responseHeaders.clear();
    responseStatus = 0;

    // Capture response headers via the existing onHeader callback.
    client.setOnHeader([this](char* key, char* value) -> int {
        if (key && value) {
            std::string headerLine = std::string(key) + ": " + std::string(value);
            responseHeaders.push_back(headerLine);
        }
        return 0;
    });

    // Apply request headers — wipe stale client headers first so the
    // previous request's headers (e.g. "content-type: application/json"
    // from a POST) don't leak into this one.
    client.clearHeaders();
    for (const auto& [key, values] : headers) {
        for (const auto& val : values) {
            std::string headerLine = key + ":" + val;
            client.setHeader(headerLine);
        }
    }

    // Set body if present.
    if (!body.empty()) {
        client.postBuffer.clear();
        client.postBuffer.insert(client.postBuffer.end(), body.begin(), body.end());
    }

    // Clear stale preservedPostResponse so a fresh request dispatches a real
    // HTTP call instead of returning old data.
    client.preservedPostResponse.clear();
    client.preservedPostResponseSize = 0;

    // Dispatch by method.
    bool result = false;
    if (method == "GET") {
        // For full-mode GET, skip the openAndFetchHeaders() call that
        // client.GET() would trigger. After a prior POST on the same
        // handle the ESP-IDF internals have first_line_prepared=true,
        // so esp_http_client_open() fails to regenerate the request line.
        // Instead, defer to close() → perform(), which calls prepare()
        // internally and correctly resets that flag.  This mirrors how
        // POST already works.
        Debug_printv("sendRequest: GET url=%s", client.url.c_str());
        result = client.configureDeferredGet();
    } else if (method == "POST") {
        result = client.POST(client.url);
        if (result && !client.postBuffer.empty()) {
            // Defer the blocking esp_http_client_perform() to first body
            // read.  If we call client.close() here (which does perform()),
            // it blocks the IEC bus and the C64 may time out with
            // ?DEVICE NOT PRESENT.
            client._performPending = true;
        }
    } else if (method == "PUT") {
        result = client.PUT(client.url);
        if (result && !client.postBuffer.empty()) {
            client._performPending = true;
        }
    } else if (method == "HEAD") {
        result = client.HEAD(client.url);
    } else {
        // DELETE and other methods are out of scope for this plan.
        responseStatus = -99;  // internal error
        return false;
    }

    // Capture HTTP status (client.lastRC is set by the dispatch above).
    if (responseStatus == 0) {
        responseStatus = client.lastRC;
    }
    // 0 from lastRC means the connection itself failed.
    if (responseStatus == 0) {
        responseStatus = -1;  // local: connection failed
    }

    return result;
}

std::string HTTPRequestContext::popResponseHeader() {
    if (responseHeaders.empty()) return {};
    std::string line = responseHeaders.front();
    responseHeaders.erase(responseHeaders.begin());
    return line + "\r";
}

static const std::map<int, std::string> http_status_text = {
    {200, "OK"},
    {400, "Bad Request"},
    {401, "Unauthorized"},
    {403, "Forbidden"},
    {404, "Not Found"},
    {405, "Method Not Allowed"},
    {408, "Request Timeout"},
    {429, "Too Many Requests"},
    {500, "Internal Server Error"},
    {502, "Bad Gateway"},
    {503, "Service Unavailable"},
};

void HTTPRequestContext::errorToIecStatus(int& errOut, std::string& msgOut) const {
    // Spec table: responseStatus → iecStatus.error, iecStatus.msg
    if (responseStatus >= 200 && responseStatus < 300) {
        errOut = 0;
        msgOut = "OK";
    } else if (responseStatus == -1) {
        errOut = 20;
        msgOut = "Connection refused";
    } else if (responseStatus == -2) {
        errOut = 20;
        msgOut = "Host not found";
    } else if (responseStatus >= 400 && responseStatus < 500) {
        errOut = 30 + (responseStatus - 400);
        auto it = http_status_text.find(responseStatus);
        if (it != http_status_text.end()) {
            msgOut = std::to_string(responseStatus) + " " + it->second;
        } else {
            msgOut = std::to_string(responseStatus) + " HTTP client error";
        }
    } else if (responseStatus >= 500 && responseStatus < 600) {
        errOut = 35 + (responseStatus - 500);
        auto it = http_status_text.find(responseStatus);
        if (it != http_status_text.end()) {
            msgOut = std::to_string(responseStatus) + " " + it->second;
        } else {
            msgOut = std::to_string(responseStatus) + " HTTP server error";
        }
    } else {
        errOut = 99;
        msgOut = "Internal error";
    }
}

/********************************************************
 * Perform deferred JSON Pointer query on captured body
 ********************************************************/
void HTTPMStream::performJsonQuery(const std::string& pointer) {
    _queryResult.clear();
    _queryRequested = false;
    _queryResultPos = 0;

    if (_bodyCapture.empty()) {
        Debug_printv("JSON query: skipped, no body captured");
        return;
    }

    // Parse body as JSON (use length-bounded parse since _bodyCapture is not NUL-terminated)
    cJSON *root = cJSON_ParseWithLength((const char *)_bodyCapture.data(), _bodyCapture.size());
    if (root == nullptr) {
        ctx.responseStatus = -99;
        _queryResult = "JSON parse error";
        _queryRequested = true;
        Debug_printv("JSON query: parse failed for pointer %s", pointer.c_str());
        return;
    }

    // Resolve pointer
    cJSON *item = cJSONUtils_GetPointer(root, pointer.c_str());
    if (item == nullptr) {
        cJSON_Delete(root);
        // Clear result so the C64 sees end-of-stream (ml_j_get returns 0
        // and the calling loop breaks).  Do not populate an error string
        // here — it would be served as response data to the C64.
        _queryResult.clear();
        _queryRequested = false;
        Debug_printv("JSON query: pointer not found: %s", pointer.c_str());
        return;
    }

    // Serialize matched value
    if (cJSON_IsString(item)) {
        char *strVal = cJSON_GetStringValue(item);
        if (strVal != nullptr) {
            _queryResult = strVal;
        }
    } else {
        char *jsonStr = cJSON_PrintUnformatted(item);
        if (jsonStr != nullptr) {
            _queryResult = jsonStr;
            free(jsonStr);
        } else {
            cJSON_Delete(root);
            ctx.responseStatus = -99;
            _queryResult = "JSON serialize error";
            _queryRequested = true;
            Debug_printv("JSON query: cJSON_PrintUnformatted returned null for pointer %s", pointer.c_str());
            return;
        }
    }
    cJSON_Delete(root);

    // Convert result to PETSCII for C64 display unless drive is in UTF8:1 mode
    if (!_utf8Mode) {
        _queryResult = mstr::toPETSCII2(_queryResult);
    }

    _queryRequested = true;
    Debug_printv("JSON query: %s -> %zu bytes", pointer.c_str(), _queryResult.size());
}

#if !defined(DISABLE_HTML_QUERY) && !defined(MIN_CONFIG) && !defined(MEATLOAF_FS)   // MEATLOAF-GATE
/********************************************************
 * Perform CSS-selector HTML query on captured body
 ********************************************************/
void HTTPMStream::performHtmlQuery(const std::string& cmd) {
    _queryResult.clear();
    _queryRequested = false;
    _queryResultPos = 0;

    if (_bodyCapture.empty()) {
        Debug_printv("HTML query: skipped, no body captured");
        return;
    }

    auto encodeOut = [this](const std::string& s) -> std::string {
        return _utf8Mode ? s : mstr::toPETSCII2(s);
    };

    HtmlQuerySpec spec;
    std::string err;
    if (!parseHtmlQueryCommand(cmd, spec, err)) {
        ctx.responseStatus = -99;
        _queryResult = encodeOut(err);
        _queryRequested = true;
        Debug_printv("HTML query: syntax error (%s) for '%s'", err.c_str(), cmd.c_str());
        return;
    }

    if (!_htmlEngine) {
        _htmlEngine = std::unique_ptr<HtmlQueryEngine>(new (std::nothrow) HtmlQueryEngine());
        if (!_htmlEngine) {
            ctx.responseStatus = -99;
            _queryResult = encodeOut("HTML parse error");
            _queryRequested = true;
            return;
        }
    }

    if (!_htmlEngine->isParsed()) {
        if (!_htmlEngine->parse(reinterpret_cast<const char*>(_bodyCapture.data()), _bodyCapture.size(), err)) {
            ctx.responseStatus = -99;
            _queryResult = encodeOut(err);
            _queryRequested = true;
            Debug_printv("HTML query: parse failed (%s)", err.c_str());
            return;
        }
    }

    std::string rawResult;
    if (!_htmlEngine->query(spec, rawResult, err)) {
        ctx.responseStatus = -99;
        _queryResult = encodeOut(err);
        _queryRequested = true;
        Debug_printv("HTML query: query failed (%s) for '%s'", err.c_str(), cmd.c_str());
        return;
    }

    if (rawResult.empty()) {
        // Valid query with 0 matches / out-of-range index / missing attr -> immediate EOI
        _queryResult.clear();
        _queryRequested = false;
        Debug_printv("HTML query: no match for '%s'", cmd.c_str());
        return;
    }

    // Return raw UTF-8 when drive is in UTF8:1 mode, or PETSCII for classic C64 clients
    _queryResult = encodeOut(rawResult);
    _queryRequested = true;
    Debug_printv("HTML query: '%s' -> %zu bytes (utf8=%d)", cmd.c_str(), _queryResult.size(), _utf8Mode);
}
#endif // !DISABLE_HTML_QUERY && !MIN_CONFIG && !MEATLOAF_FS  MEATLOAF-GATE

/********************************************************
 * Full-mode command handling
 ********************************************************/

bool HTTPMStream::handleCommand(const std::string& cmd) {
    std::string c = cmd;
    mstr::trim(c);

    if (c.empty()) return true;  // blank line is harmless

    // Convert the command from PETSCII to UTF-8.  The C64 stores strings
    // in PETSCII encoding and the BASIC tokenizer uppercases string
    // literals, so data arriving from the C64 (via IEC write()) carries
    // PETSCII-encoded bytes.  Converting here ensures JSON pointer
    // arguments (case-sensitive), header names, and body data arrive in
    // proper ASCII/UTF-8 for downstream consumers (cJSON, esp_http_client).
    //
    // PETSCII uppercase letters live at byte values 0x41-0x5A, and the
    // U8Char utf8map maps these to ASCII lowercase 0x61-0x7A. So toUTF8()
    // already lowercases as a natural consequence of the PETSCII→ASCII
    // mapping — no separate toLower() needed here.
    if (!_utf8Mode) {
        c = mstr::toUTF8(c);
    }

    // 'r-h' / 'r-b' -- reposition cursor in response buffer
    if (c.size() >= 3 && (c[0] == 'r' || c[0] == 'R') && c[1] == '-') {
        switch (c[2]) {
            case 'h': case 'H':
                _statusRequested = false;
                _headersRequested = true;
                _responseBufPos = _statusEnd;
                _position = _responseBufPos;
                _size = _headersEnd;
                return true;
            case 'b': case 'B':
                _statusRequested = false;
                _headersRequested = false;
                _responseBufPos = _headersEnd;
                _position = _responseBufPos;
                _size = (uint32_t)_responseBuffer.size();
                return true;
        }
        return false;
    }

    // 's' — send the request (deferred: sets _queuedSend, actual TCP work runs in read())
    if (c == "s" || c == "S") {
        fullMode = FullModeState::RESPONSE_HEADERS;
        _queuedSend = true;
        _statusRequested = false;
        _headersRequested = false;
#if !defined(DISABLE_HTML_QUERY) && !defined(MIN_CONFIG) && !defined(MEATLOAF_FS)   // MEATLOAF-GATE
        if (_htmlEngine) _htmlEngine->reset();
        _pendingHtmlQuery.clear();
#endif // !DISABLE_HTML_QUERY && !MIN_CONFIG && !MEATLOAF_FS  MEATLOAF-GATE
        return true;
    }

    // 'c' — clear context, return to BUILDING_REQUEST for next request
    if (c == "c" || c == "C") {
        ctx.clear();
#if !defined(DISABLE_HTML_QUERY) && !defined(MIN_CONFIG) && !defined(MEATLOAF_FS)   // MEATLOAF-GATE
        _htmlEngine.reset();
        _pendingHtmlQuery.clear();
#endif // !DISABLE_HTML_QUERY && !MIN_CONFIG && !MEATLOAF_FS  MEATLOAF-GATE
        _bodyCapture.clear();
        _responseBuffer.clear();
        _responseBufPos = 0;
        _position = 0;
        _statusEnd = 0;
        _headersEnd = 0;
        fullMode = FullModeState::BUILDING_REQUEST;
        _statusRequested = false;
        _headersRequested = false;
        _queuedSend = false;
        _queryRequested = false;
        _queryResult.clear();
        _queryResultPos = 0;
        _pendingJsonPointer.clear();
        return true;
    }

    // 'status' — prepare to serve just the HTTP status line on next read().
    // JiffyDOS burst-reads 256 bytes via read(m_buffer, 256) and transmits
    // them to the C64 all at once.  If we let it burst the entire response
    // (headers + body) the C64's JiffyDOS ROM caches the excess bytes, and
    // a subsequent "j" query will see stale data ("Co" from "Content-Type")
    // served from C64-side cache before the fresh JSON arrives.
    // By setting _statusEndHere we tell read() to stop after the status line.
    {
        std::string lower = c;
        mstr::toLower(lower);
        if (lower == "status") {
            _statusRequested = true;
            _headersRequested = false;
            _responseBufPos = 0;
            _position = 0;  // sync for available()/eos()
            return true;
        }
    }

    // 'j <pointer>' — JSON Pointer query on captured response body
    // Use the Phase 2 serving path (separate from _responseBuffer) so
    // available() reports the exact JSON result size.  This prevents
    // the IEC bus handler and JiffyDOS from over-reading into stale
    // buffer content (e.g. "Co" from "Content-Type") that would appear
    // before the JSON result.
    if (c.size() >= 2 && (c[0] == 'j' || c[0] == 'J') && c[1] == ' ') {
        _statusRequested = false;
        _headersRequested = false;
        _pendingJsonPointer = c.substr(2);
        mstr::trim(_pendingJsonPointer);
#if !defined(DISABLE_HTML_QUERY) && !defined(MIN_CONFIG) && !defined(MEATLOAF_FS)   // MEATLOAF-GATE
        _pendingHtmlQuery.clear();
#endif // !DISABLE_HTML_QUERY && !MIN_CONFIG && !MEATLOAF_FS  MEATLOAF-GATE
        Debug_printv("JCMD: j='%s' body=%zu", _pendingJsonPointer.c_str(), _bodyCapture.size());
        if (!_bodyCapture.empty()) {
            performJsonQuery(_pendingJsonPointer);
            _pendingJsonPointer.clear();
            // Advance past all stale content in _responseBuffer so the
            // readBufferData do-while loop won't fill m_data with stale
            // "Content-Type" bytes after the JSON result is exhausted.
            // This is a safety net — the Phase 2 JSON path already
            // returns the correct JSON data, but the IEC handler's
            // aggressive pre-read loop may also pull from _responseBuffer
            // in the same iteration.
            _responseBufPos = (uint32_t)_responseBuffer.size();
        }
        return true;
    }

#if !defined(DISABLE_HTML_QUERY) && !defined(MIN_CONFIG) && !defined(MEATLOAF_FS)   // MEATLOAF-GATE
    // 'hq...' — HTML CSS-selector query on captured response body.
    // Must be checked BEFORE the 'h' request-header rule because CSS selectors
    // commonly contain ':' (e.g. li:first-child) and 'hq:mode' uses ':'.
    if (isHtmlQueryCommand(c)) {
        _statusRequested = false;
        _headersRequested = false;
        _pendingJsonPointer.clear();
        _pendingHtmlQuery = c;
        Debug_printv("HQCMD: '%s' body=%zu", _pendingHtmlQuery.c_str(), _bodyCapture.size());
        if (!_bodyCapture.empty()) {
            performHtmlQuery(_pendingHtmlQuery);
            _pendingHtmlQuery.clear();
            _responseBufPos = (uint32_t)_responseBuffer.size();
        }
        return true;
    }
#endif // !DISABLE_HTML_QUERY && !MIN_CONFIG && !MEATLOAF_FS  MEATLOAF-GATE

    // Single-letter commands with arguments: 'm <method>', 'b <body>'
    if (c.size() >= 2 && c[1] == ' ') {
        char prefix = c[0];
        std::string arg = c.substr(2);
        mstr::trim(arg);
        switch (prefix) {
            case 'm': case 'M':
                ctx.setMethod(arg);
                return true;
            case 'b': case 'B':
                ctx.setBody(arg);
                return true;
            default:
                break;
        }
    }

    // 'h <name>: <value>' and 'h+ <name>: <value>' — set/append header
    if (c.size() >= 2 && (c[0] == 'h' || c[0] == 'H')) {
        bool append = (c.size() >= 2 && c[1] == '+');
        size_t start = append ? 2 : 1;
        if (c.size() > start && c[start] == ' ') start++;
        std::string rest = c.substr(start);
        auto colonPos = rest.find(':');
        if (colonPos != std::string::npos) {
            std::string name = rest.substr(0, colonPos);
            std::string value = rest.substr(colonPos + 1);
            mstr::trim(name);
            mstr::trim(value);
            if (append) {
                ctx.appendHeader(name, value);
            } else {
                ctx.setHeader(name, value);
            }
            return true;
        }
    }

    // 'b+' — append body (no space required: 'b+more text' or 'b+ more text')
    if (c.size() >= 2 && (c[0] == 'b' || c[0] == 'B') && c[1] == '+') {
        std::string rest = c.substr(2);
        if (!rest.empty() && rest[0] == ' ') rest = rest.substr(1);
        ctx.appendBody(rest);
        return true;
    }

    // Unrecognized — silently ignored per spec.
    return false;
}

/********************************************************
 * HTTPMSession implementation
 ********************************************************/

// The key MUST be spelled exactly as SessionBroker::obtain() spells it —
// getScheme() + "://" + host + ":" + port — or the session is filed in the
// repo under one name while reporting another, and every log line about it
// names a key that no lookup can find. This used to read
// (port == 443 ? "https://" : "http://"), so an HTTPS session was created as
// "https://host:443" and stored as "http://host:443".
// HTTPS is deliberately NOT a separate scheme here: one session is pooled per
// host:port and the port already distinguishes the two (ml.h disposes
// "http://api.meatloaf.cc:443" by that exact spelling).
HTTPMSession::HTTPMSession(std::string host, uint16_t port)
    : MSession(getScheme() + "://" + host + ":" + std::to_string(port), host, port)
{
    Debug_printv("HTTPMSession created for %s:%d (%s)", host.c_str(), port,
                 port == 443 ? "TLS" : "plain");

    // MeatHttpClient handles its own initialization and configuration
    client = std::make_shared<MeatHttpClient>();

    keep_alive_interval = 0; // Disable keep-alive timer — HTTP sessions reused for same host:port
}

HTTPMSession::~HTTPMSession() {
    Debug_printv("HTTPMSession destroyed for %s:%d", host.c_str(), port);
    disconnect();
}

bool HTTPMSession::connect() {
    if (connected) {
        return true;
    }

    Debug_printv("HTTPMSession connecting to %s:%d", host.c_str(), port);

    connected = true;
    updateActivity();
    return true;
}

void HTTPMSession::disconnect() {
    if (!connected) {
        return;
    }

    Debug_printv("HTTPMSession disconnecting from %s:%d", host.c_str(), port);

    connected = false;
}

bool HTTPMSession::keep_alive() {
    if (!connected) {
        return false;
    }

    return true;
}

/********************************************************
 * MFile implementations
 ********************************************************/

std::shared_ptr<MeatHttpClient> HTTPMFile::getClient() {
    auto client = _session->client;
    if(!_headersFetched) {
        client->HEAD(url);
        if (client->wasRedirected)
            resetURL(client->url);
        _headersFetched = true;
    }
    return client;
}


/********************************************************
 * The last disk image opened, in PSRAM
 *
 * The blocks of a file are spread over the disk, so reading it from an image on
 * a server takes a request for each block, and the round trip can be longer
 * than the transfer of the block to the C64. Images are small: get all of it
 * when it is opened. It is replaced when another one is opened.
 ********************************************************/

namespace {

#define HTTP_IMAGE_MAX_SIZE    (1024 * 1024)
#define HTTP_IMAGE_FREE_PSRAM  (1024 * 1024)    // always left to the others

struct {
    std::string key;    // URL requested
    std::string url;    // the same after the redirects
    std::shared_ptr<MSession::CachedFile> data;
} s_image;
std::mutex s_imageMutex;                        // not held during a download

bool isDiskImage(const std::string& path)
{
    static const char* const types[] = { ".d64", ".d41", ".d71", ".d81", ".g64", ".g71", ".nib" };
    for (auto type : types)
        if (mstr::endsWith(path, type, false))
            return true;
    return false;
}

// The image in memory, if it is this one
std::shared_ptr<MStream> imageStream(const std::string& key)
{
    std::lock_guard<std::mutex> lock(s_imageMutex);
    if (s_image.data == nullptr || s_image.key != key)
        return nullptr;
    auto stream = s_image.data->openStream(std::ios_base::in);
    if (stream != nullptr) {
        stream->url = s_image.url;
        stream->mode = std::ios_base::in;
    }
    return stream;
}

// Read all of an open stream and keep it. False if it is not possible
bool loadImage(const std::string& key, MStream& remote)
{
    const uint32_t size = remote.size();
    if (size == 0 || size > HTTP_IMAGE_MAX_SIZE)
        return false;

    {
        // A stream still open on the old image keeps it until it is closed
        std::lock_guard<std::mutex> lock(s_imageMutex);
        s_image.key.clear();
        s_image.data.reset();
    }
    if (heap_caps_get_free_size(MALLOC_CAP_SPIRAM) < size + HTTP_IMAGE_FREE_PSRAM ||
        heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) < size) {
        Debug_printv("no room for an image of %lu bytes", (unsigned long)size);
        return false;
    }

    const int64_t start = esp_timer_get_time();
    auto data = std::make_shared<MSession::CachedFile>(0u);
    bool ok = data->loadViaReader(size, [&remote](uint8_t* buf, uint32_t n) {
        uint32_t done = 0;
        while (done < n) {
            uint32_t got = remote.read(buf + done, n - done);
            if (got == 0 || got > n - done)
                break;
            done += got;
        }
        return done;
    });
    if (!ok) {
        Debug_printv("cannot read all of [%s]", key.c_str());
        return false;
    }
    Debug_printv("image in memory: %lu bytes in %lu ms", (unsigned long)size,
                 (unsigned long)((esp_timer_get_time() - start) / 1000));

    std::lock_guard<std::mutex> lock(s_imageMutex);
    s_image.key = key;
    s_image.url = remote.url;
    s_image.data = data;
    return true;
}

} // namespace


std::shared_ptr<MStream> HTTPMFile::getSourceStream(std::ios_base::openmode mode) {
    // has to return OPENED stream
    //Debug_printv("Input stream requested: [%s]", url.c_str());

    // headers have to be supplied here, they might be set on this channel using
    // i.e. CBM DOS commands like
    // H+:Accept: */*
    // H+:Accept-Encoding: gzip, deflate
    // here you add them all to a map, like this:
    std::map<std::string, std::string> headers;
    // headers["Accept"] = "*/*";
    // headers["Accept-Encoding"] = "gzip, deflate";
    // etc.
    std::string requestUrl = buildRequestUrl();
    Debug_printv("Request URL: %s", requestUrl.c_str());

    // With a pathInStream the image is opened for what is inside, not to copy it
    const bool keepImage = mode == std::ios_base::in && !pathInStream.empty() && isDiskImage(requestUrl);
    if (keepImage) {
        auto image = imageStream(requestUrl);
        if (image != nullptr) {
            size = image->size();
            resetURL(image->url);
            return image;
        }
    }

    auto istream = openStreamWithCache(
        requestUrl,
        mode,
        [](const std::string& openUrl, std::ios_base::openmode openMode) -> std::shared_ptr<MStream> {
            std::string mutableUrl = openUrl;
            auto stream = std::make_shared<HTTPMStream>(mutableUrl, openMode);
            stream->open(openMode);
            return stream;
        });

    // An error, not an empty disk: the image would be listed with no files, and
    // kept as it is by ImageBroker
    if (keepImage && (istream == nullptr || !istream->isOpen())) {
        Debug_printv("cannot open image [%s]", requestUrl.c_str());
        return nullptr;
    }

    if (keepImage && istream->isNetwork()) {
        if (loadImage(requestUrl, *istream)) {
            auto image = imageStream(requestUrl);
            if (image != nullptr) {
                istream->close();
                istream = image;
            }
        }
        // Not kept: read it as it is needed, from the beginning
        if (istream->isNetwork() && istream->position() > 0)
            istream->seek(0);
    }

    if (istream != nullptr && mstr::startsWith(istream->url, "http")) {
        resetURL(istream->url);
    }

    // Content-Disposition filename must NOT be assigned to name — it would desync
    // name from path, breaking pathToFile()/base(). Available via
    // getDownloadFilename() for callers (e.g. wget) that want the real name.
    if (_session && _session->client && !_session->client->contentDispositionFilename.empty()) {
        Debug_printv("filename from Content-Disposition: %s", _session->client->contentDispositionFilename.c_str());
    }

    return istream;
}

std::string HTTPMFile::getDownloadFilename() {
    if (_session && _session->client && !_session->client->contentDispositionFilename.empty())
        return _session->client->contentDispositionFilename;
    return name;
}

std::shared_ptr<MStream> HTTPMFile::getDecodedStream(std::shared_ptr<MStream> is) {
    return is; // DUMMY return value - we've overriden istreamfunction, so this one won't be used
}

std::shared_ptr<MStream> HTTPMFile::createStream(std::ios_base::openmode mode)
{
    std::shared_ptr<MStream> istream = std::make_shared<HTTPMStream>(url);
    istream->open(mode);
    return istream;
}

bool HTTPMFile::isDirectory() {
    // if (is_dir > -1) return is_dir;
    // if(getClient()->m_isDirectory)
    //     return true;

    // if(getClient()->m_isWebDAV) {
    //     // try webdav PROPFIND to get a listing
    //     return true;
    // }
    // else
        // otherwise return false
        return false;
}

time_t HTTPMFile::getLastWrite() {
    if(getClient()->m_isWebDAV) {
        return 0;
    }
    else
    // take from webdav PROPFIND or fallback to Last-Modified
        return 0; 
}

time_t HTTPMFile::getCreationTime() {
    if(getClient()->m_isWebDAV) {
        return 0;
    }
    else
    // take from webdav PROPFIND or fallback to Last-Modified
        return 0; 
}

bool HTTPMFile::exists() {
    return getClient()->_exists;
    return true;
}

bool HTTPMFile::remove() {
    if(getClient()->m_isWebDAV) {
        // PROPPATCH allows deletion
        return false;
    }
    return false;
}

bool HTTPMFile::mkDir() {
    if(getClient()->m_isWebDAV) {
        // MKCOL creates dir
        return false;
    }
    return false;
}

bool HTTPMFile::rewindDirectory() {
    if(getClient()->m_isWebDAV) { 
        // we can try if this is webdav, then
        // PROPFIND allows listing dir
        return false;
    }
    return false; 
}

MFile* HTTPMFile::getNextFileInDir() { 
    Debug_printv("");
    if(getClient()->m_isWebDAV) {
        // we can try if this is webdav, then
        // PROPFIND allows listing dir
        return nullptr;
    }
    return nullptr; 
}


bool HTTPMFile::isText() {
    return getClient()->isText;
}

/********************************************************
 * Istream impls
 ********************************************************/
bool HTTPMStream::open(std::ios_base::openmode mode) {
    // if (isOpen()) {
    //     close();
    // }

    this->mode = mode;

    // Parse URL to get session.  The URL arrives from the C64 in PETSCII
    // form (uppercase alpha) because the C64 BASIC tokenizer uppercases
    // string literals and toPETSCII2() may have case-flipped stored URLs.
    // Do NOT lowercase — the path portion may be case-sensitive
    // (zimmers.net, csdb.dk) and the C64-side should send the correct case.
    auto parser = PeoplesUrlParser::parseURL(url);
    if (!parser || (parser->scheme != "http" && parser->scheme != "https")) {
        Debug_printv("Invalid HTTP URL: %s", url.c_str());
        _error = EINVAL;
        return false;
    }

    // Get session - use default ports if not specified
    uint16_t http_port = parser->port.empty() ? (parser->scheme == "https" ? 443 : 80) : std::stoi(parser->port);
    _session = SessionBroker::obtain<HTTPMSession>(parser->host, http_port);
    if (!_session || !_session->isConnected()) {
        Debug_printv("Failed to get HTTP session for %s:%d", parser->host.c_str(), http_port);
        _error = ECONNREFUSED;
        return false;
    }

    auto& client = *_session->client;
    bool r = false;

    // Read-write mode -> full-mode HTTP client.
    // Init only, no HTTP call.  The C64 builds the request via PRINT#
    // commands and sends with 's'.  The actual HTTP call (GET/POST/PUT)
    // executes in _queuedSend at first read() time.
    if ((mode & std::ios_base::in) && (mode & std::ios_base::out)) {
        client.url = url;
        mstr::replaceAll(client.url, " ", "%20");
        client.init();
        client._is_open = true;
        acquireSessionIO();
        return true;
    }

    // Hold the session busy across the REQUEST, not merely after it. The
    // request is by far the longest I/O here — DNS, TLS handshake, redirect
    // chain, response headers — and SessionBroker::service() disposes any
    // session that is neither in use by a drive/console cwd nor busy once it
    // has been idle past its grace period. A `wget` is not anybody's cwd, so
    // isBusy() is the only thing protecting it, and acquiring after the call
    // returned left the whole request unprotected: a GET slower than the
    // 5 s grace period got its session disconnected out from under it.
    acquireSessionIO();

    if(mode == (std::ios_base::out | std::ios_base::app))
        r = client.PUT(url);
    else if(mode == std::ios_base::out)
        r = client.POST(url);
    else {
        // Simple GET (channel 0 LOAD) — discard any stale POST response
        // data preserved from a previous full-mode request.  The getClient()
        // HEAD call above also restores it, and if we don't clear it here
        // too, the GET picks it up via open()'s preserved-response fallback
        // and serves old chat JSON as the first bytes of the loaded file.
        // Simple GET (channel 0 LOAD) — discard any stale POST response
        // data preserved from a previous full-mode request.  Without this,
        // open() finds the preserved data and serves old chat JSON as the
        // first bytes of the loaded file, corrupting the BASIC stub.
        client.preservedPostResponse.clear();
        client.preservedPostResponseSize = 0;
        client.postResponse.clear();
        r = client.GET(url);
    }

    _size = ( client._range_size > 0) ? client._range_size : client._size;
    // The first part of a chunked file can come with the headers. Taken as the
    // size, a download that breaks off after it looks whole.
    if ( client._range_size == 0 && client._sizeIsReceived && !client.complete() )
        _size = 0;
    if ( client.wasRedirected )
        url = client.url;

    //Debug_printv("r[%d] size[%d] url[%s] hurl[%s]", r, _size, url.c_str(), client.url.c_str());

    // On success the hold stays until close(); on failure release it here,
    // since a stream whose open() failed is never closed.
    if (!r) {
        releaseSessionIO();
    }

    return r;
}

void HTTPMStream::close() {
#if !defined(DISABLE_HTML_QUERY) && !defined(MIN_CONFIG) && !defined(MEATLOAF_FS)   // MEATLOAF-GATE
    _htmlEngine.reset();
    _pendingHtmlQuery.clear();
#endif // !DISABLE_HTML_QUERY && !MIN_CONFIG && !MEATLOAF_FS  MEATLOAF-GATE

    // Full mode: skip the auto-POST used by simple mode. User already sent 's'.
    if (fullMode != FullModeState::SIMPLE) {
        releaseSessionIO();
        fullMode = FullModeState::SIMPLE;
        ctx.clear();
        return;
    }

    // Simple mode: original behavior.
    bool isWriteMode = (mode & 0x10) || (mode == std::ios_base::out)
        || (mode == (std::ios_base::in | std::ios_base::out));
    if (isWriteMode && _session && _session->client) {
        auto client = _session->client.get();
        client->close();
    }
    releaseSessionIO();
}

bool HTTPMStream::seek(uint32_t pos, int mode) {
    // NOT MStream::seek(pos, mode): that commits _position before delegating,
    // which destroys the one piece of information seek() below needs — where
    // this stream actually is. seek() commits _position itself on success.
    uint32_t target;
    if ( mode == SEEK_SET )      target = pos;
    else if ( mode == SEEK_CUR ) target = _position + pos;
    else                         target = _size - pos;
    return seek( target );
}

// The session has ONE MeatHttpClient, and it remembers ONE url. Any other
// request to the same host:port replaces it, while this stream is still in use:
// opening an image and then probing for a companion file is enough (Abyss.tap,
// then a HEAD of Abyss.idx). Without this check the next seek() or read()
// re-requested the OTHER url - a 404, so the tape looked empty - or, when that
// one exists, returned its bytes as if they were ours.
bool HTTPMStream::claimClient(bool &reclaimed) {
    reclaimed = false;

    if ( !_session || !_session->client )
        return false;

    // Only plain reads: the other modes build their own request and serve the
    // response from a buffer.
    if ( fullMode != FullModeState::SIMPLE || (mode & std::ios_base::out) ||
         _queuedSend || _queryRequested || !_responseBuffer.empty() )
        return true;

    auto& client = *_session->client;
    if ( client.isServing(url) )
        return true;

    Debug_printv("client was used for [%s], back to [%s]", client.url.c_str(), url.c_str());

    // As in open(): do not serve the response of an old POST
    client.preservedPostResponse.clear();
    client.preservedPostResponseSize = 0;
    client.postResponse.clear();
    if ( !client.GET(url) )
        return false;
    if ( client.wasRedirected )
        url = client.url;

    reclaimed = true;
    return true;
}

bool HTTPMStream::seek(uint32_t pos) {
    bool reclaimed;
    if ( !claimClient(reclaimed) ) {
        _error = 1;
        return false;
    }

    if ( !_session->client->_is_open )
    {
        if ( !_session->client->reopen() ) {
            _error = 1;
            return false;
        }
    }

    // ONE MeatHttpClient is shared by every stream on this host:port, so its
    // _position is whichever stream — or reopen — last touched it, not
    // necessarily this one. Its seek() decides whether a real re-request is
    // needed by comparing the target against that counter and returns
    // "already there" when they match, doing nothing at all. A stale counter
    // therefore turns a rewind into a silent no-op, and the caller reads on
    // from wherever the previous response stopped.
    //
    // That is how an archive re-opened from a cached ArchiveMStream got
    // handed bytes 524 into the file: the stream had consumed 524 bytes, the
    // shared client's counter said 0, seek(0) "succeeded" without moving, and
    // libarchive bid the format on mid-file bytes. Hand the client OUR offset
    // first — for the bytes this stream consumed it is the authoritative one.
    //
    // Only in the plain streaming path: in full mode _position indexes
    // _responseBuffer / the JSON result, which are not HTTP body offsets.
    // Nor after claimClient() made a new request: that one is at 0.
    if ( _responseBuffer.empty() && !_queryRequested && !reclaimed )
        _session->client->_position = _position;

    // Keep this stream's own _position in sync with the client's. Without
    // this, position() still reports the pre-seek offset after a successful
    // seek, so callers that measure progress by the delta — notably the
    // archive cb_skip (skipped = position()-old_pos) — see 0 and give up on
    // the fast range-request skip, falling back to reading and discarding the
    // whole span in tiny HTTP_BLOCK_SIZE chunks. Every other stream's seek
    // (FSP, flash, ...) updates _position; HTTP was the outlier.
    if ( _session->client->seek(pos) ) {
        _position = pos;
        return true;
    }
    return false;
}

uint32_t HTTPMStream::read(uint8_t* buf, uint32_t size) {
    uint32_t bytesRead = 0;

    if (size == 0) return 0;

    // Phase 1: If 's' was received in write(), execute the HTTP request now
    // (safe IEC timing in read phase) and build the response buffer.
    if (_queuedSend) {
        _queuedSend = false;
        if (_session) {
            auto& cl = *_session->client;
            // For non-GET methods (POST/PUT), execute the deferred HTTP call
            // Execute the HTTP call now (safe IEC timing at read time).
            // For GET this opens a fresh connection. For POST/PUT the 
            // deferred body send happens inside sendRequest().
            ctx.responseHeaders.clear();
            ctx.responseStatus = 0;
            cl.setOnHeader([this](char* key, char* value) -> int {
                if (key && value) {
                    ctx.responseHeaders.push_back(std::string(key) + ": " + std::string(value));
                }
                return 0;
            });
            ctx.sendRequest(_session);
            // Capture response body from the live connection or buffer
#if !defined(DISABLE_HTML_QUERY) && !defined(MIN_CONFIG) && !defined(MEATLOAF_FS)   // MEATLOAF-GATE
            if (_htmlEngine) _htmlEngine->reset();
#endif // !DISABLE_HTML_QUERY && !MIN_CONFIG && !MEATLOAF_FS  MEATLOAF-GATE
            _bodyCapture.clear();
            if ((cl._performPending && !cl.postBuffer.empty()) ||
                (cl._performPending && ctx.method == "GET")) {
                // POST/PUT has buffered body; GET has no body but needs perform().
                // close() fires perform() which fills preservedPostResponse via
                // HTTP_EVENT_ON_DATA.
                cl.close();
                cl._performPending = false;
                _bodyCapture = cl.preservedPostResponse;  // may be empty if no body
                ctx.responseStatus = cl.lastRC;
            } else if (!cl.preservedPostResponse.empty()) {
                _bodyCapture = cl.preservedPostResponse;
                ctx.responseStatus = cl.lastRC;
            } else if (!cl.postResponse.empty()) {
                _bodyCapture = cl.postResponse;
                ctx.responseStatus = cl.lastRC;
            } else if (cl._is_open) {
                // GET: body is available via client->read()
                uint8_t bodytmp[512];
                while (true) {
                    uint32_t n = cl.read(bodytmp, sizeof(bodytmp));
                    if (n == 0) break;
                    _bodyCapture.insert(_bodyCapture.end(), bodytmp, bodytmp + n);
                }
                cl.close();
            } else if (!cl.postResponse.empty()) {
                _bodyCapture = cl.postResponse;
                ctx.responseStatus = cl.lastRC;
            } else if (!cl.preservedPostResponse.empty()) {
                _bodyCapture = cl.preservedPostResponse;
                ctx.responseStatus = cl.lastRC;
            }
            // The request is over. The client belongs to the session and lives
            // longer than this stream: leaving our callback on it makes the
            // next request to the same host write its headers to freed memory.
            cl.setOnHeader([](char*, char*) -> int { return 0; });
            Debug_printv("BODY-CAPTURE: method=%s result=%zu bytes open=%d pend=%d pres=%zu post=%zu",
                ctx.method.c_str(), _bodyCapture.size(), cl._is_open, cl._performPending,
                cl.preservedPostResponse.size(), cl.postResponse.size());
            // CO-DIAG: show first bytes of captured body in hex
            if (!_bodyCapture.empty()) {
                char hex[128] = {0};
                for (size_t i = 0; i < std::min(_bodyCapture.size(), (size_t)20); i++)
                    snprintf(hex + strlen(hex), sizeof(hex) - strlen(hex), "%02X ", _bodyCapture[i]);
                Debug_printv("CO-DIAG bodyCapture[%zu]=%s", _bodyCapture.size(), hex);
            }
            // CO-DIAG: show response buffer raw hex (first 32 bytes)
            _responseBuffer.clear();
            _responseBufPos = 0;

            // Status line with \r
            std::string s = std::to_string(ctx.responseStatus) + "\r";
            _responseBuffer.insert(_responseBuffer.end(), s.begin(), s.end());
            _statusEnd = (uint32_t)_responseBuffer.size();

            // Header lines with \r each
            for (auto& h : ctx.responseHeaders) {
                std::string line = h + "\r";
                _responseBuffer.insert(_responseBuffer.end(), line.begin(), line.end());
            }
            // Blank line separates headers from body
            _responseBuffer.push_back('\r');
            _headersEnd = (uint32_t)_responseBuffer.size();

            // Body captured during open() or deferred POST/PUT
            _responseBuffer.insert(_responseBuffer.end(), _bodyCapture.begin(), _bodyCapture.end());
            _size = (uint32_t)_responseBuffer.size();
            _position = 0;

            Debug_printv("BUFFER: total=%u bytes (statusEnd=%u, headersEnd=%u) bodySnippet=%.30s",
                (uint32_t)_responseBuffer.size(), _statusEnd, _headersEnd,
                _responseBuffer.size() > _headersEnd ? (const char*)(&_responseBuffer[_headersEnd]) : "(null)");
        } // if (_session)
    } // if (_queuedSend)

    // Phase 1.5: Deferred JSON Pointer / HTML CSS query resolution (when
    // 'j' or 'hq' arrives before Phase 1 builds _bodyCapture).
    if (!_pendingJsonPointer.empty()) {
        if (!_bodyCapture.empty()) {
            performJsonQuery(_pendingJsonPointer);
        }
        _pendingJsonPointer.clear();
    }
#if !defined(DISABLE_HTML_QUERY) && !defined(MIN_CONFIG) && !defined(MEATLOAF_FS)   // MEATLOAF-GATE
    if (!_pendingHtmlQuery.empty()) {
        if (!_bodyCapture.empty()) {
            performHtmlQuery(_pendingHtmlQuery);
            _responseBufPos = (uint32_t)_responseBuffer.size();
        }
        _pendingHtmlQuery.clear();
    }
#endif // !DISABLE_HTML_QUERY && !MIN_CONFIG && !MEATLOAF_FS  MEATLOAF-GATE

    // Phase 2: Query result serving (JSON / HTML).
    // available() reports exact remaining bytes so the IEC bus handler
    // (and JiffyDOS on the C64 side) cannot over-read into stale buffer
    // content like "Co" from "Content-Type".  Must be checked BEFORE
    // _responseBuffer serving — both can be live at different times.
    if (_queryRequested) {
        if (_queryResultPos >= _queryResult.size()) {
            _position = _size = (uint32_t)_queryResult.size();
            _queryRequested = false;
            _queryResult.clear();
            _queryResultPos = 0;
            return 0;
        }
        uint32_t remaining = (uint32_t)_queryResult.size() - _queryResultPos;
        uint32_t toCopy = std::min(remaining, size);
        memcpy(buf, _queryResult.data() + _queryResultPos, toCopy);
        _queryResultPos += toCopy;
        _position = _queryResultPos;
        _error = 0;
        return toCopy;
    }

    // Phase 3: Serve from response buffer.
    // When _statusRequested, cap at _statusEnd so JiffyDOS only bursts
    // the status line (e.g. "200\r") to the C64.  The C64's JiffyDOS
    // ROM caches all bytes received in a single burst; without this cap
    // JiffyDOS would pull the entire response (headers + body) into C64
    // RAM, and a subsequent "j" query would read stale "Co" from
    // "Content-Type" out of that cache before reaching fresh JSON data.
    // After serving the status line, also advance _responseBufPos past
    // all remaining content so the JiffyDOS task's background read()
    // calls don't pre-cache headers/body into C64 RAM.
    if (!_responseBuffer.empty()) {
        if (_responseBufPos >= _responseBuffer.size()) {
            _position = _size = (uint32_t)_responseBuffer.size();
            _statusRequested = false;
            _headersRequested = false;
            return 0;
        }
        if (_statusRequested) {
            if (_responseBufPos >= _statusEnd) {
                // Status line fully served — skip past all remaining
                // content so the JiffyDOS background task can't
                // pre-cache headers/body into C64 RAM.
                _responseBufPos = (uint32_t)_responseBuffer.size();
                _position = _responseBufPos;
                _statusRequested = false;
                return 0;
            }
            uint32_t remaining = _statusEnd - _responseBufPos;
            uint32_t toCopy = std::min(remaining, size);
            memcpy(buf, _responseBuffer.data() + _responseBufPos, toCopy);
            _responseBufPos += toCopy;
            _position = _responseBufPos;
            _error = 0;
            return toCopy;
        }
        if (_headersRequested) {
            if (_responseBufPos >= _headersEnd) {
                // Headers section fully served — stop at blank-line terminator
                // instead of streaming the entire HTML body during `r-h`.
                _responseBufPos = (uint32_t)_responseBuffer.size();
                _position = _responseBufPos;
                _headersRequested = false;
                return 0;
            }
            uint32_t remaining = _headersEnd - _responseBufPos;
            uint32_t toCopy = std::min(remaining, size);
            memcpy(buf, _responseBuffer.data() + _responseBufPos, toCopy);
            _responseBufPos += toCopy;
            _position = _responseBufPos;
            _error = 0;
            return toCopy;
        }
        uint32_t remaining = (uint32_t)_responseBuffer.size() - _responseBufPos;
        uint32_t toCopy = std::min(remaining, size);
        memcpy(buf, _responseBuffer.data() + _responseBufPos, toCopy);
        _responseBufPos += toCopy;
        _position = _responseBufPos;
        _error = 0;
        return toCopy;
    }

    // Phase 4: Simple-mode fallback (original behavior).
    // Catch both write-only and read-write (in|out init-only) modes.
    bool needsHttpCall = (mode & 0x10) || (mode == std::ios_base::out) ||
                         ((mode & std::ios_base::in) && (mode & std::ios_base::out) &&
                          !_queuedSend && _responseBuffer.empty());
    if (needsHttpCall && _session && _session->client) {
        auto client = _session->client.get();
        bool hasResponse = (!client->postBuffer.empty()) ||
                          (!client->postResponse.empty()) ||
                          (!client->preservedPostResponse.empty());
        if (!hasResponse) {
            // No POST body was written — this is a read-only open of a
            // plain HTTP URL (e.g. LOAD or GET#).  Issue a real GET now
            // so the client has something to read.
            Debug_printv("SIMPLE GET fallback: url=%s", client->url.c_str());
            client->GET(client->url);
            Debug_printv("SIMPLE GET result: _is_open=%d _size=%u", client->_is_open, client->_size);
        } else if (!client->postBuffer.empty()) {
            Debug_printv("Sending POST request...");
            client->close();
        }
        mode = std::ios_base::in;
        _position = 0;
    }

    if (_session && _session->client) {
        bool reclaimed;
        if (!claimClient(reclaimed))
            return 0;
        // A new request starts at 0: go back to where this stream was
        if (reclaimed && _position > 0 && !_session->client->seek(_position))
            return 0;
    }

    if (size > available())
        size = available();

    if (size > 0 && _session && _session->client) {
        bytesRead = _session->client->read(buf, size);
        _position += bytesRead;
        _error = _session->client->_error;
    }

    return bytesRead;
}

uint32_t HTTPMStream::write(const uint8_t *buf, uint32_t size) {
    // In full mode, buffer bytes until a CR/LF-terminated line is complete.
    // The IEC bus sends PRINT# data one byte at a time (e.g. "m post\r"
    // arrives as 7 separate calls: 'm', ' ', 'p', 'o', 's', 't', '\r').
    if (fullMode != FullModeState::SIMPLE) {
        for (size_t i = 0; i < size; i++) {
            char c = (char)buf[i];
            if (c == '\r' || c == '\n') {
                if (!_cmdLine.empty()) {
                    handleCommand(_cmdLine);
                    _cmdLine.clear();
                }
            } else {
                _cmdLine += c;
            }
        }
        return size;
    }

    // Simple mode: peek first char(s) — if command-shaped, enter full mode.
    // IEC bus delivers PRINT# one byte at a time, so we buffer into _cmdLine.
    if (size > 0) {
        if (fullMode == FullModeState::BUILDING_REQUEST) {
            for (size_t i = 0; i < size; i++) {
                char c = (char)buf[i];
                if (c == '\r' || c == '\n') {
                    if (!_cmdLine.empty()) { handleCommand(_cmdLine); _cmdLine.clear(); }
                } else { _cmdLine += c; }
            }
            return size;
        }
        char first = (char)buf[0];
        bool looksLikeCommand =
            first == 'm' || first == 'M' ||
            first == 'h' || first == 'H' ||
            first == 'b' || first == 'B' ||
            first == 's' || first == 'S' ||
            first == 'c' || first == 'C' ||
            (size >= 3 && first == 'r' && buf[1] == '-');

        // 'status' is 6 chars — detect explicitly to avoid false positives
        // on bodies starting with 's' (e.g. "score: 100").
        if (!looksLikeCommand && size >= 6) {
            std::string head(reinterpret_cast<const char*>(buf), 6);
            mstr::toLower(head);
            if (head == "status") {
                looksLikeCommand = true;
            }
        }

        if (looksLikeCommand) {
            fullMode = FullModeState::BUILDING_REQUEST;
            for (size_t i = 0; i < size; i++) {
                char c = (char)buf[i];
                if (c == '\r' || c == '\n') {
                    if (!_cmdLine.empty()) { handleCommand(_cmdLine); _cmdLine.clear(); }
                } else { _cmdLine += c; }
            }
            return size;
        }
    }

    // Simple mode: pass through to MeatHttpClient (existing POST/PUT buffering).
    if (_session && _session->client) {
        uint32_t bytesWritten = _session->client->write(buf, size);
        _position += bytesWritten;
        return bytesWritten;
    }
    return 0;
}


bool HTTPMStream::isOpen() {
    return _session && _session->client && _session->client->_is_open;
};


/********************************************************
 * Meat HTTP client impls
 ********************************************************/
bool MeatHttpClient::configureDeferredGet() {
    Debug_printv("configureDeferredGet url[%s]", url.c_str());
    // Always destroy and recreate the handle for deferred GET — the
    // handle's internal first_line_prepared flag is still true from the
    // previous POST's perform(), and perform() never calls prepare() for
    // a fresh request (process_again is 0), so the request line is never
    // regenerated.  The server receives a garbled request and returns
    // stCode=200 with 0 body bytes.
    if (_http != nullptr) {
        esp_http_client_cleanup(_http);
        _http = nullptr;
    }
    _httpOrigin.clear();
    lastMethod = HTTP_METHOD_GET;
    // Temporarily enable auto-redirect for the deferred GET handle.
    // We aren't using processRedirectsAndOpen() which normally handles
    // redirects manually.  The perform() call will follow redirects
    // automatically and deliver the final response body via
    // HTTP_EVENT_ON_DATA.  Restore immediately after init() so the
    // member stays at its default (true for POST flows).
    bool savedAutoRedirect = disableAutoRedirect;
    disableAutoRedirect = false;
    init();
    disableAutoRedirect = savedAutoRedirect;
    if (_http != nullptr) {
        for (const auto& pair : headers) {
            esp_http_client_set_header(_http, pair.first.c_str(), pair.second.c_str());
        }
        _is_open = true;
        lastRC = 0;
        _performPending = true;
        return true;
    }
    return false;
}

bool MeatHttpClient::GET(std::string dstUrl) {
    Debug_printv("GET url[%s]", dstUrl.c_str());
    bool result = open(dstUrl, HTTP_METHOD_GET);
    //Debug_printv("GET result: %d, _is_open=%d", result, _is_open);
    return result;
}

bool MeatHttpClient::POST(std::string dstUrl) {
    Debug_printv("POST url[%s]", dstUrl.c_str());
    return open(dstUrl, HTTP_METHOD_POST);
}

bool MeatHttpClient::PUT(std::string dstUrl) {
    Debug_printv("PUT url[%s]", dstUrl.c_str());
    return open(dstUrl, HTTP_METHOD_PUT);
}

bool MeatHttpClient::HEAD(std::string dstUrl) {
    Debug_printv("HEAD url[%s]", dstUrl.c_str());
    bool rc = open(dstUrl, HTTP_METHOD_HEAD);
    return rc;
}

// Change the file name in url to uppercase. False if it is not a file name with
// an extension, all in lowercase
static bool uppercaseFileName(std::string& url)
{
    const size_t scheme = url.find("://");
    const size_t slash = url.rfind('/');
    if (scheme == std::string::npos || slash == std::string::npos || slash < scheme + 3 ||
        url.find_first_of("?#") != std::string::npos || url.find('.', slash) == std::string::npos)
        return false;

    std::string name = url.substr(slash);
    bool changed = false;
    for (size_t i = 0; i < name.size(); i++) {
        if (name[i] == '%') {
            i += 2;             // %xx
        } else if (name[i] >= 'A' && name[i] <= 'Z') {
            return false;       // the case is known
        } else if (name[i] >= 'a' && name[i] <= 'z') {
            name[i] -= 'a' - 'A';
            changed = true;
        }
    }
    if (changed)
        url.replace(slash, std::string::npos, name);
    return changed;
}

bool MeatHttpClient::open(std::string dstUrl, esp_http_client_method_t meth) {
    //Debug_printv("open called, url=%s, method=%d", dstUrl.c_str(), meth);
    url = dstUrl;
    // Encode spaces BEFORE init(): esp_http_client_init() parses config.url and
    // returns a NULL handle on an unencoded URL, crashing later client calls.
    mstr::replaceAll(url, " ", "%20");
    _error = 0;
    // Cleared per REQUEST, not per handle: processRedirectsAndOpen() calls
    // init() between its 3 retries, and the reason must survive that to still
    // be readable by the caller after the last one fails.
    http_clear_tls_error();
    // Reset state for new file operation — MeatHttpClient is shared across files on the same host:port
    isFriendlySkipper = false;
    _size = 0;
    _range_size = 0;
    // UINT32_MAX, not 0: it is the sentinel for "no bounded range in force",
    // tested by both the seek fast path and read()'s size cap.  Leaving a
    // PREVIOUS file's bounded end here caps the next file's reads against an
    // offset that means nothing for it -- a short read whose buffer tail is
    // never written.  That is how a D81 directory sector came back with its
    // next_track link holding a leftover text byte (0x58 'X'), and seekSector()
    // rejected "track 88" on an 80-track disk.  _position has the same
    // shared-client hazard and is already compensated for in HTTPMStream::seek().
    _rangeEnd = UINT32_MAX;
    _window = 0;

    // Save POST response data before init() clears it
    // We want to return POST response data on subsequent GET operations
    uint32_t savedSize = 0;
    std::vector<uint8_t> savedResponse;
    //Debug_printv("open: postResponse.size=%u, preservedPostResponse.size=%u, preservedPostResponseSize=%u, method=%d",
    //    (uint32_t)postResponse.size(), (uint32_t)preservedPostResponse.size(), preservedPostResponseSize, meth);
    // Check both postResponse and preservedPostResponse
    if (!preservedPostResponse.empty() && meth == HTTP_METHOD_GET) {
        savedResponse = std::move(preservedPostResponse);
        savedSize = preservedPostResponseSize;
        preservedPostResponseSize = 0;  // Reset after use
        Debug_printv("Preserving POST response: %u bytes", savedSize);
    } else if (!postResponse.empty() && meth == HTTP_METHOD_GET) {
        savedResponse = std::move(postResponse);
        savedSize = (uint32_t)savedResponse.size();
        Debug_printv("Preserving POST response from postResponse: %u bytes", savedSize);
    }

    // Always reset the HTTP client handle before a new request.
    init();
    lastMethod = meth;

    // If we had a POST response saved, restore it for this GET only.
    // HEAD requests are always probes — never serve cached data for them.
    if (!savedResponse.empty() && meth == HTTP_METHOD_GET) {
        postResponse = std::move(savedResponse);
        _is_open = true;
        _size = savedSize;
        _position = 0;
        Debug_printv("Restored POST response: %u bytes for URL %s", _size, url.c_str());
        return true;
    }

    // Not the same POST response — make a real HTTP request.
    //Debug_printv("open: calling processRedirectsAndOpen");
    bool result = processRedirectsAndOpen(0);
    //Debug_printv("open: processRedirectsAndOpen returned %d, _is_open=%d", result, _is_open);

    // The listing of a Meatloaf server does not tell the case of the names, and
    // they are asked in lowercase: on a server where the case matters, a file
    // named in uppercase is not found. Try that once.
    if (!result && _error == 404 && (meth == HTTP_METHOD_GET || meth == HTTP_METHOD_HEAD)) {
        const std::string lower = url;
        if (uppercaseFileName(url)) {
            Debug_printv("not found, trying [%s]", url.c_str());
            _error = 0;     // or the answer is taken as an error
            init();
            result = processRedirectsAndOpen(0);
            if (result)
                wasRedirected = true;   // the callers have to take the new URL
            else
                url = lower;
        }
    }
    return result;
};

bool MeatHttpClient::reopen() {
    return open(url, lastMethod);
}

// Largest redirect body worth draining to keep a connection alive.  Above it,
// reconnecting is cheaper than reading the bytes out of the socket.
static constexpr int64_t REDIRECT_BODY_DRAIN_LIMIT = 4096;

bool MeatHttpClient::processRedirectsAndOpen(uint32_t position, uint32_t size) {
    //Debug_printv("processRedirectsAndOpen: position=%u, size=%u", position, size);
    wasRedirected = false;
    m_isDirectory = false;

    uint8_t redirects = 0;
    uint8_t connectRetries = 0;
    // NOT a do/while.  `continue` in a do/while jumps to the CONDITION, and the
    // condition here is "was this a redirect" — false for a connection failure.
    // So the retry below used to fall straight out of the loop without ever
    // re-issuing the request: it slept 500 ms, rebuilt the handle, and gave up.
    // Harmless while every request built a fresh connection; load-bearing now
    // that connections are reused and can be found closed.
    for (;;) {
        if (redirects++ > 10) {
            Debug_printv("too many redirects");
            return false;
        }

        //Debug_printv("opening url[%s] from position:%lu", url.c_str(), position);
        lastRC = openAndFetchHeaders(lastMethod, position, size);

        // openAndFetchHeaders returns 0 when esp_http_client_open() fails (connection error).
        // Negative values mean fetch_headers failed (TLS/handshake error on redirect target).
        // In both cases, retry a few times before giving up.
        if (lastRC <= 0) {
            // A reused connection found already closed.
            // The server drops an idle keep-alive on its own schedule (Apache
            // defaults to 5 s) and is not obliged to tell us, so the first
            // write on a connection idle longer than that fails.  That is an
            // EXPECTED condition rather than a network fault: reconnect at once,
            // with no backoff and without spending a retry slot.  It can only
            // happen once per request, because init() clears _reusedHandle
            // whenever it builds a fresh handle.
            if (_reusedHandle && _http != nullptr) {
                Debug_printv("reused connection was closed by the server, reconnecting");
                esp_http_client_cleanup(_http);
                _http = nullptr;
                _httpOrigin.clear();
                init();
                redirects--; // not a redirect
                continue;
            }
            if (connectRetries++ < 3) {
                Debug_printv("connection failed, retrying (%d/3)...", connectRetries);
                vTaskDelay(pdMS_TO_TICKS(500));
                init(); // reinitialize the client handle before retrying
                redirects--; // don't count this as a redirect
                continue;
            }
            Debug_printv("connection failed after retries");
            return false;
        }
        connectRetries = 0; // reset on success

        if (lastRC < 300 || lastRC > 399)
            break; // final response — leave the redirect loop

        {
            // Redirect (3xx — anything else broke out above).  When the target
            // is on the same origin the connection
            // is still good and worth keeping — a fresh HTTPS handshake costs
            // ~3 s here, and "add a trailing slash" is the single most common
            // redirect a directory URL hits, so paying for a second handshake
            // to learn what Location already said is the bulk of the latency.
            //
            // The redirect's body has to be drained first, or its bytes would
            // be parsed as the next response.  A redirect body is a tiny stub
            // by construction; the length check keeps a pathological one from
            // stalling the drive, and falls back to reconnecting instead.
            postResponse.clear();
            postBuffer.clear();
            _size = 0;
            _position = 0;

            std::string target;
            size_t tcolon = url.find(':');
            if (tcolon != std::string::npos) {
                size_t authEnd = url.find_first_of("/?#", tcolon + 3);
                target = url.substr(0, authEnd == std::string::npos ? url.size() : authEnd);
            }
            bool keepConnection = !target.empty() && target == _httpOrigin && !_connectionClose;

            // A HEAD's redirect response has no body to drain.
            if (keepConnection && lastMethod != HTTP_METHOD_HEAD) {
                // Only drain a body whose length the server declared up front
                // and which is small.  A chunked redirect body reports length 0
                // here and would make flush_response() read until the final
                // chunk — unbounded work on the IEC task to save a handshake.
                int64_t bodyLen = esp_http_client_get_content_length(_http);
                if (esp_http_client_is_chunked_response(_http) || bodyLen > REDIRECT_BODY_DRAIN_LIMIT) {
                    keepConnection = false;
                } else if (bodyLen > 0) {
                    int flushed = 0;
                    esp_http_client_flush_response(_http, &flushed);
                }
            }

            if (!keepConnection) {
                if (_http != nullptr) {
                    esp_http_client_cleanup(_http);
                    _http = nullptr;
                }
                _httpOrigin.clear();
            }
            _is_open = false;
            init();
            connectRetries = 0;
        }
    }

    // Negative status means connection failure (TLS, DNS, etc.) that
    // wasn't caught by the retry loop — always a fatal error here.
    if (lastRC <= 0) {
        Debug_printv("opening stream failed, httpCode=%d", lastRC);
        _error = lastRC;
        _exists = false;
        postBuffer.clear();
        init();
        return false;
    }

    if (lastRC == 206)
    {
        isFriendlySkipper = true;
    }
    else if (lastRC == 520)
    {
        // Unknown Error from Cloudflare, often happens when trying to do range requests on servers that don't support them, so we can try to recover by doing a normal GET and skipping the bytes ourselves
        Debug_printv("Received 520, trying to recover by doing a normal GET");
    }
    else if (lastRC > 399 || _error != 0)
    {
        Debug_printv("opening stream failed, httpCode=%d", lastRC);
        _error = lastRC;
        _is_open = false;
        // Only set _exists=true for successful responses (2xx)
        // For 404 and other errors, the file doesn't exist
        _exists = false;
        // Clear any pending POST body data
        postBuffer.clear();

        // Reset client on error
        init();

        return false;
    }

    _is_open = true;
    _exists = true;
    _position = position;

    // From now on a failure can just be the server closing an idle connection,
    // or one that had enough requests: connect again at once, without a pause.
    _reusedHandle = true;

    //Debug_printv("size[%lu] avail[%lu] isFriendlySkipper[%d] isText[%d] httpCode[%d] method[%d]", _size, available(), isFriendlySkipper, isText, lastRC, lastMethod);

    return true;
}


// void MeatHttpClient::cancel() {
//     if(_http != nullptr) {
//         if ( _is_open ) {
//             esp_http_client_cancel_request(_http);
//         }
//         Debug_printv("HTTP Cancel");
//     }
//     _is_open = false;
// }

void MeatHttpClient::close() {
    Debug_printv("Q2-DIAG close: http=%p is_open=%d postBuf=%u postResp=%u lastRC=%d _performPending=%d",
        _http, _is_open, (uint32_t)postBuffer.size(), (uint32_t)postResponse.size(), lastRC, _performPending);
    if(_http != nullptr) {
        if ( _is_open ) {
            if (!postBuffer.empty()) {
                Debug_printv("Sending POST body (%u bytes) from buffer", (uint32_t)postBuffer.size());
                esp_http_client_set_post_field(_http, (char*)postBuffer.data(), postBuffer.size());
                int performResult = esp_http_client_perform(_http);
                Debug_printv("Q2-DIAG perform: result=%d http=%p stCode=%d capBytes=%u",
                    performResult, _http,
                    esp_http_client_get_status_code(_http),
                    (uint32_t)postResponse.size());
                Debug_printv("esp_http_client_perform result: %d", performResult);
                Debug_printv("POST response captured via events: %u bytes", (uint32_t)postResponse.size());
                lastRC = esp_http_client_get_status_code(_http);
                if (performResult != 0) {
                    esp_http_client_close(_http);
                    esp_http_client_cleanup(_http);
                    _http = nullptr;
                    _httpOrigin.clear();
                    _size = (uint32_t)postResponse.size();
                    postBuffer.clear();
                    Debug_printv("HTTP Perform failed — handle destroyed");
                    return;
                }
                _size = (uint32_t)postResponse.size();
                postBuffer.clear();
            } else if (_performPending) {
                // GET with pending perform — fire perform() to capture the
                // response body into postResponse via HTTP_EVENT_ON_DATA.
                Debug_printv("Performing GET request...");
                int performResult = esp_http_client_perform(_http);
                Debug_printv("Q2-DIAG perform(GET): result=%d http=%p stCode=%d capBytes=%u",
                    performResult, _http,
                    esp_http_client_get_status_code(_http),
                    (uint32_t)postResponse.size());
                lastRC = esp_http_client_get_status_code(_http);
                if (performResult != 0) {
                    esp_http_client_close(_http);
                    esp_http_client_cleanup(_http);
                    _http = nullptr;
                    _httpOrigin.clear();
                    Debug_printv("GET perform failed — handle destroyed");
                    return;
                }
                _size = (uint32_t)postResponse.size();
            }
            esp_http_client_close(_http);
        }
        _performPending = false;
    }
    if (!postResponse.empty()) {
        uint32_t responseSize = (uint32_t)postResponse.size();
        preservedPostResponse = std::move(postResponse);
        // Also preserve _size for the next operation
        if (preservedPostResponseSize == 0) {
            preservedPostResponseSize = _size;
        }
        Debug_printv("PRESERVED: responseSize=%u, preservedPostResponse.size=%u, preservedPostResponseSize=%u",
            responseSize, (uint32_t)preservedPostResponse.size(), preservedPostResponseSize);
    } else {
        Debug_printv("NOT PRESERVED: postResponse is empty");
    }
    // Note: _is_open stays true if we have postResponse to read
    // It will be set to false when postResponse is exhausted
}

void MeatHttpClient::setOnHeader(const std::function<int(char*, char*)> &lambda) {
    onHeader = lambda;
}

bool MeatHttpClient::seek(uint32_t pos) {

    // Already sitting exactly where the caller wants to be, on a response that
    // still has data coming: there is nothing to do. Without this the
    // isFriendlySkipper path below drains the live response and re-requests
    // the same bytes — and re-using the handle for a fresh request right after
    // flushing the previous one desynchronises it, so the reads that follow
    // return the buffer UNWRITTEN (ESP-IDF heap canaries, 0xBAAD5678) while
    // still reporting a positive byte count.
    //
    // That is the "fails on the first attempt, works on the second" case: on a
    // freshly opened stream Archive::open()'s seek(0) is a seek to where the
    // stream already is, and the pointless re-request corrupted it. The second
    // attempt only worked because its re-request FAILED (httpCode=-1), and the
    // failure path tears the handle down and rebuilds it clean.
    //
    // _position is the offset of the next byte this response will yield
    // (processRedirectsAndOpen() sets it to the requested position, read()
    // advances it), so pos == _position means the caller's target is exactly
    // what a read would return next.
    // Restricted to OPEN-ENDED responses (_sequentialAccess, "bytes=N-"), which
    // run to the real EOF so being at pos means the next byte really is pos.
    //
    // For a BOUNDED range it is not safe: the response carries only
    // [reqPos.._rangeEnd], and matching _position says nothing about whether
    // those are the bytes at pos -- any drift in the paging arithmetic serves
    // the wrong part of the file with no error anywhere. That is what handed a
    // D81 directory read the BAM instead of the directory sector (entry bytes
    // FF FF FF FF 28 FF..., the 40-free-sectors BAM pattern), so the
    // next-sector link read FF FF and the listing stopped at one sector.
    //
    // The fast path was originally added because re-requesting on a reused
    // handle came back with unwritten buffers -- that was esp-idf#18359, which
    // patch_framework.py now fixes, so the re-request this skips is safe again.
    if ( _is_open && pos == _position && !complete() && _rangeEnd == UINT32_MAX )
        return true;

    // Not read in sequence: small ranges again
    _window = 0;

    if(isFriendlySkipper) {

        if (_is_open) {
            // Drain the current range response so the handle can be re-opened.
            //
            // If that does not complete, REBUILD the handle instead of reusing
            // it. esp_http_client_open() on a handle whose previous GET is
            // still outstanding does not regenerate the request line — ESP-IDF
            // leaves first_line_prepared set for GET/HEAD, which init() below
            // documents — so the client sends a stale request and then parses
            // whatever comes back as if it were the response it asked for.
            // That is the fault behind every archive failure seen over HTTPS:
            // read buffers returned unwritten (0xBAAD5678 heap canaries), a
            // gzip filter lost on re-open so a 174848-byte D64 was measured as
            // its 52223-byte compressed length, and finally a NULL-pointer
            // memcpy inside esp_http_client_read() during filter bidding.
            //
            // init() recreates the handle for a GET, which costs a fresh
            // connection but is the state the client actually works in — the
            // one time this path recovered on hardware was when the re-request
            // failed and the error path called init().
            if (!flush(0)) {
                Debug_printv("response not fully drained — rebuilding the client handle");
                init();
            }
        }

        // Make a single range request directly to the target position.
        // After this call we are positioned at exactly pos and ready to read.
        if ( processRedirectsAndOpen(pos) )
        {
            // 200 = range not supported per https://developer.mozilla.org/en-US/docs/Web/HTTP/Range_requests
            if( lastRC == 206 )
            {
                _position = pos;
                return true;
            }
            // Server returned 200 (doesn't support ranges) — the fresh response
            // starts at byte 0, so fall through to sequential skip from there.
            _position = 0;
        }
        else
        {
            // Range request refused (e.g. 416 from a server that sent 206 for an
            // earlier resource on this session but won't honor ranges on this one).
            // If the target is known to be past EOF there is nothing to seek to —
            // fail fast so callers (like the zip SEEK_END probe) don't trigger a
            // full download. Otherwise fall back to a sequential GET below.
            uint32_t knownSize = (_range_size > 0) ? _range_size : _size;
            if ( knownSize > 0 && pos >= knownSize )
                return false;

            isFriendlySkipper = false;
        }
    }

    if ( lastMethod == HTTP_METHOD_GET )
    {
        //Debug_printv("Server doesn't support resume, reading from start and discarding");
        // Cheap path: already open with the target ahead — read and discard
        // forward through the current response.
        if( _is_open && pos >= _position ) {
            if( pos == _position )
                return true;
            if( flush( pos - _position ) ) {
                _position = pos;
                return true;
            }
            // Ran off the end of the current response window — restart below.
        }

        // Restart from 0 with a range window that reaches the target, then
        // discard up to it. (reopen() only requests the default HTTP_BLOCK_SIZE
        // window, which could never be flushed past.)
        // The rest of the current response cannot be left on the connection, and
        // here it can be the whole file: use a new one.
        if ( _is_open && !complete() )
            init();
        if ( !processRedirectsAndOpen(0, pos + HTTP_BLOCK_SIZE) )
            return false;
        _position = 0;

        if( pos > 0 && !flush( pos ) )
            return false;

        _position = pos;
        Debug_printv("stream opened[%s]", url.c_str());

        return true;
    }
    else
        return false;
}

bool MeatHttpClient::flush(uint32_t numBytes) {
    //Debug_printv("flush called, numBytes=%u, _http=%p", numBytes, _http);
    if (_http == nullptr) {
        Debug_printv("flush: _http is null");
        return false;
    }

    // For POST/PUT, the buffered body must be sent before draining the response.
    // Let close() handle sending the POST body - flush() only drains the response here.
    if (numBytes == 0) {
        // Drain the remaining response body so the connection is clean.
        // The RESULT matters: re-opening a handle whose previous response was
        // not fully consumed is what corrupts this client (see seek()).
        int bytes = 0;
        esp_err_t e = esp_http_client_flush_response(_http, &bytes);
        //Debug_printv("Flushed %d bytes to complete response", bytes);
        return e == ESP_OK;
    }

    uint32_t flushed = 0;
    while (numBytes > 0) {
        char buf[HTTP_BLOCK_SIZE];
        uint32_t toRead = (numBytes < HTTP_BLOCK_SIZE) ? numBytes : HTTP_BLOCK_SIZE;
        int rc = esp_http_client_read(_http, buf, (int)toRead);
        if (rc < 0) {
            Debug_printv("flush: read error %d", rc);
            return false;
        }
        if (rc == 0) {
            // EOF before all requested bytes were flushed — bail out instead
            // of looping forever on a drained/closed response.
            Debug_printv("flush: EOF after %u bytes, %u still requested", flushed, numBytes);
            return false;
        }

        numBytes -= (uint32_t)rc;
        flushed += (uint32_t)rc;
    }
    return true;
}

bool MeatHttpClient::nextRange(uint32_t size, bool rebuild) {
    // The file is being read in sequence, and a request costs a round trip:
    // ask for more every time. There is no need to go to the end of the file at
    // once, as with _sequentialAccess: the reader may stop or seek at any time.
    _window = (_window == 0) ? HTTP_BLOCK_SIZE * 4 : _window * 4;
    if (_window > HTTP_MAX_WINDOW)
        _window = HTTP_MAX_WINDOW;
    if (size < _window)
        size = _window;

    const uint32_t position = _position;

    // The server closes a connection that is idle for some seconds, and it can
    // look idle while the C64 is still reading what was received.
    int status = 0;
    if (!rebuild && !_connectionClose)
        status = openAndFetchHeaders(lastMethod, position, size);

    if (status <= 0 || (status >= 300 && status <= 399)) {
        Debug_printv("new connection at pos[%lu]", (unsigned long)position);
        if (_http != nullptr) {
            esp_http_client_cleanup(_http);
            _http = nullptr;
        }
        _httpOrigin.clear();
        init();
        if (!processRedirectsAndOpen(position, size)) {
            _position = position;
            return false;
        }
        status = lastRC;
    }
    _position = position;

    if (status == 206)
        return true;

    // The whole file: go on from where we were
    if (status == 200 && (position == 0 || flush(position)))
        return true;

    Debug_printv("cannot go on at pos[%lu], httpCode=%d", (unsigned long)position, status);
    if (status >= 400)
        _error = status;
    else
        _error = 1;
    _is_open = false;
    return false;
}

uint32_t MeatHttpClient::read(uint8_t* buf, uint32_t size) {
    // Check if we have a POST response buffer to read from
    if (!postResponse.empty()) {
        uint32_t available = (uint32_t)postResponse.size() - _position;
        if (available == 0) {
            // All response data consumed, mark as complete
            _is_open = false;
            postResponse.clear();
            Debug_printv("POST response fully consumed");
            return 0;
        }
        uint32_t toRead = (size < available) ? size : available;
        memcpy(buf, postResponse.data() + _position, toRead);
        _position += toRead;
        Debug_printv("Read %u bytes from POST response buffer (pos=%u/%u)", toRead, _position, (uint32_t)postResponse.size());
        return toRead;
    }

    if (!_is_open) {
        // Reopen at the current consumed position, NOT 0. When a ranged
        // response body completes (or a SEEK_END probe 416'd during archive
        // format bidding) the stream closes mid-read; libarchive's next
        // cb_read expects the bytes at _position, so reopening at 0 would
        // feed it the file header again and corrupt the decompressor
        // (ZIP decompression failed -3/-5). On the first read _position is 0,
        // so the normal open path is unchanged.
        Debug_printv("Reopening HTTP Stream at pos[%u]", _position);
        processRedirectsAndOpen(_position, size);
    }

    if (_is_open) {
        //Debug_printv("Reading HTTP Stream!");

        // Never ask for more than the OPEN RANGE can serve. A bounded range
        // response holds bytes _position.._rangeEnd; asking past that returns
        // a full count made up partly of bytes the response never carried, so
        // the caller's buffer tail is left as it was. That is how a directory
        // sector read whose start landed near the end of a range came back
        // with its second half untouched (0xFF), which made the next-sector
        // link read FF FF and truncated a D64/D81 listing at exactly one
        // directory sector. Capping makes it a SHORT read instead, which the
        // re-page below turns into a fresh range, and readContainer()'s loop
        // then fills the remainder correctly.
        // The re-page test below must compare against what the CALLER asked
        // for, not the capped amount -- capped to the range, a full read looks
        // complete and never re-pages.
        uint32_t askedFor = size;
        if (_rangeEnd != UINT32_MAX && _rangeEnd >= _position)
        {
            uint32_t inRange = _rangeEnd - _position + 1;
            if (size > inRange)
                size = inRange;
        }

        auto bytesRead = esp_http_client_read(_http, (char *)buf, size);

        // If read returns negative (error), try to recover by reopening the stream
        if (bytesRead < 0) {
            Debug_printv("esp_http_client_read error %d, attempting to reopen", bytesRead);
            _is_open = false;
            if (nextRange(size, true)) {
                bytesRead = esp_http_client_read(_http, (char *)buf, size);
            }
            if (bytesRead < 0) {
                Debug_printv("Reopen failed, returning 0");
                if (_error == 0)
                    _error = 1;
                return 0;
            }
        }

        if (bytesRead >= 0) {
            _position+=bytesRead;

            // Only restart the request (for range-based paging) when:
            // - We got a partial read (bytesRead > 0 but < size), AND
            // - The response is NOT chunked (chunked has no fixed size; 0-byte
            //   read means EOF, not "range exhausted"), AND
            // - We haven't already consumed all expected bytes (guard against
            //   requesting a range past EOF, which causes a 416 response; the
            //   server may keep the keep-alive connection open without a
            //   Content-Length on the error body, causing esp_http_client_read()
            //   to block forever waiting for a body that never arrives).
            //   _range_size (from a 206's Content-Range ".../TOTAL") is the
            //   authoritative total once any ranged response has occurred —
            //   _size (Content-Length) on a 206 describes only that partial
            //   chunk, not the resource's total size, so it must never win
            //   once _range_size is known. _size is only the right fallback
            //   for a server that answers with a plain 200 (full body, no
            //   Content-Range) and never sends a 206 at all.
            // A 0-byte read counts as "range exhausted" too, but ONLY when the
            // total size is known and _position has not reached it -- without
            // that guard a genuine EOF would re-page forever. When the size is
            // unknown, 0 is still treated as EOF exactly as before.
            uint32_t totalSize = (_range_size > 0) ? _range_size : ((_size > 0) ? _size : 0);
            bool rangeExhausted = (bytesRead > 0 && bytesRead < askedFor) ||
                                  (bytesRead == 0 && totalSize > 0 && _position < totalSize);
            // Re-page only while a bounded 206 range is actually in force.
            // A 200 full-body response can return a short read without that
            // meaning the requested window ended; reopening then would issue
            // a new Range against a server that already ignored the first one.
            if (rangeExhausted && _rangeEnd != UINT32_MAX && !esp_http_client_is_chunked_response(_http)) {
                if (totalSize == 0 || _position < totalSize)
                    // Re-page with (at least) the caller's requested size, NOT the
                    // default HTTP_BLOCK_SIZE. Bulk sequential readers (archive
                    // extraction requests m_buffSize at a time) then get large
                    // ranges instead of ~262-byte windows — a 3.9MB entry drops
                    // from ~15000 range round-trips (which exhausted the
                    // connection mid-transfer) to a few hundred. For small
                    // callers (IEC drive block reads) nextRange() asks for more
                    // than that. Re-paging at _position continues the byte
                    // stream seamlessly.
                {
                    // (askedFor: 'size' was capped to the range that just ended)
                    // If the range did not end, the connection was lost or
                    // timed out: what is left of it cannot be skipped.
                    bool opened = nextRange(askedFor, _position <= _rangeEnd);

                    // A partial read has data to hand back and the caller will
                    // come round again, but a 0-byte read has nothing -- return
                    // it and the caller sees EOF, which is the very thing the
                    // old +5 lookahead margin existed to avoid. Read once from
                    // the range just opened instead.
                    if (bytesRead == 0 && opened)
                    {
                        int retry = esp_http_client_read(_http, (char *)buf, size);
                        if (retry > 0)
                        {
                            bytesRead = retry;
                            _position += (uint32_t)retry;
                        }
                    }
                }
            }
        }

        //Debug_printv("size[%d] bytesRead[%d] _position[%d]", size, bytesRead, _position);
        if (bytesRead < 0)
            return 0;

        // Not the end of the file: the rest of it cannot be had
        uint32_t fileSize = (_range_size > 0) ? _range_size : _size;
        if (bytesRead == 0 && size > 0 && _position < fileSize && _error == 0)
            _error = 1;

        return bytesRead;
    }

    // The server did not answer, which does not always raise an error event
    if (_error == 0)
        _error = 1;
    return 0;
};

uint32_t MeatHttpClient::write(const uint8_t* buf, uint32_t size) {
    Debug_printv("MeatHttpClient::write called, _is_open=%d, size=%u", _is_open, size);
    if (!_is_open)
    {
        Debug_printv("Client not open, trying header parsing");
        if ( setHeader( (char *)buf ) )
            return size;
    }
    else
    {
        // For POST/PUT, buffer the data for sending later
        // We'll send it all at once when close() is called
        postBuffer.insert(postBuffer.end(), buf, buf + size);
        Debug_printv("Buffered %u bytes, total buffer size: %u", size, (uint32_t)postBuffer.size());
        _position += size;
        return size;
    }
    return 0;
};

int MeatHttpClient::openAndFetchHeaders(esp_http_client_method_t method, uint32_t position, uint32_t size) {

    //Debug_printv("openAndFetchHeaders: method=%d, position=%u, size=%u, url=%s", method, position, size, url.c_str());

    if ( url.size() < 5)
        return 0;

    // init() leaves _http NULL when esp_http_client_init() can't parse the URL —
    // calling set_url/set_method on a NULL handle crashes (StoreProhibited).
    if ( _http == nullptr )
        return 0;

    // _error belongs to THIS attempt.  HTTP_EVENT_ERROR sets it from the event
    // handler and nothing else ever cleared it — not init(), which resets
    // _size/_position/lastRC and leaves _error alone.  So a keep-alive the
    // server had already dropped (an EXPECTED condition that
    // processRedirectsAndOpen() recovers from by reconnecting) left _error set
    // straight through the successful retry, and the
    // `lastRC > 399 || _error != 0` test there then failed a perfectly good
    // 200.  The caller saw _is_open == 0 and the C64 got a zero-byte LOAD.
    _error = 0;

    // Set URL and Method
    mstr::replaceAll(url, " ", "%20");
    //Debug_printv("method[%d] url[%s]", method, url.c_str());
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 5, 5)
    // Clear the response buffer before each new request to ensure raw_data == orig_raw_data.
    esp_http_client_clear_response_buffer(_http);
#endif
    esp_http_client_set_url(_http, url.c_str());
    esp_http_client_set_method(_http, method);

    // A reused handle keeps the previous GET's Range. HEAD/POST/PUT never
    // rewrite it, so an existence probe can inherit a range past the new
    // file's end and the server answers 416 — treated as FILE NOT FOUND
    // even though the file is there (LOAD "KERNEL" after a larger file on
    // the same host). Drop it here; GET sets a fresh Range below, and a
    // caller-supplied Range in `headers` is reapplied next.
    esp_http_client_delete_header(_http, "Range");

    // Set Headers
    for (const auto& pair : headers) {
        Debug_printv("%s:%s", pair.first.c_str(), pair.second.c_str());
        esp_http_client_set_header(_http, pair.first.c_str(), pair.second.c_str());
    }

    // What arrived of the last response is not the size of the file: it would
    // end the range too early, and the next response is counted from here.
    if (_sizeIsReceived) {
        _size = 0;
        _sizeIsReceived = false;
    }

    // Set Range Header — on EVERY GET, including position 0. The probe on the
    // first request is what detects range support: a range-capable server
    // answers 206, which sets isFriendlySkipper and _range_size (total size
    // from Content-Range). Without it the server answers 200 with the full
    // body, range support is never detected, and every seek in seek-heavy
    // media streaming (e.g. a D64 image over HTTP) degrades to
    // restart-and-flush over the whole body — with the restart reusing the
    // handle while the previous full-body response is still in flight,
    // desyncing the connection. A 416 from a server that can't satisfy
    // "bytes=0-N" (empty file, range-hostile server) is retried below
    // without the header.
    bool sentRange = false;
    if ( method == HTTP_METHOD_GET )
    {
        // The +5 past "size" is a deliberate lookahead margin: reading a
        // block at a time, it lets a same-connection follow-up read detect
        // whether more data exists without a fresh round-trip. That only
        // breaks for the final chunk of a resource, where position+size+5
        // overshoots the actual end — the server correctly answers 416 for
        // that chunk, and (unlike the position==0 probe) there was no
        // recovery for it. Once the real size is known from the initial
        // probe, clamp the requested end to it so the lookahead margin
        // never asks past EOF, while leaving it untouched everywhere else.
        char str[40];
        if ( _sequentialAccess )
        {
            // Bulk sequential read (archive extraction): request an open-ended
            // range so the ENTIRE remainder streams over ONE connection. Reading
            // a large file as ~N small ranges instead churns a new
            // esp_http_client_open() per 32KB block — latency degrades
            // exponentially and the stream eventually corrupts (ZIP -5). One
            // continuous response never re-pages (reads fill fully until the
            // real EOF), so it's both fast and reliable.
            snprintf(str, sizeof str, "bytes=%" PRIu32 "-", position);
            esp_http_client_set_header(_http, "Range", str);
            _rangeEnd = UINT32_MAX;   // open-ended: runs to the real EOF
            sentRange = true;
            Debug_printv("seeking range[%s] url[%s]", str, url.c_str());
        }
        else
        {
            // Request EXACTLY the bytes asked for. This used to add a +5
            // lookahead margin so that a follow-up read on the same connection
            // returned a short count, which is what the re-page test below
            // keyed on -- a range consumed exactly returns 0 next time, and 0
            // was indistinguishable from real EOF. The margin made every
            // request fetch size+6 bytes, and a caller that seeks rather than
            // reading straight through leaves those 6 behind, so successive
            // requests slide 6 bytes further out of alignment each time. That
            // is what truncated a D81 directory listing over HTTP: the sector
            // link came back as FF FF and the walk stopped after 8 entries.
            // read() now treats a 0-byte read as "range exhausted" whenever the
            // total size is known and _position has not reached it, so the
            // margin is no longer needed to keep paging alive.
            uint32_t rangeEnd = (size > 0) ? (position + size - 1) : position;
            // _range_size (from a prior 206's Content-Range ".../TOTAL") is the
            // authoritative total once any ranged response has occurred — on a
            // 206, _size (Content-Length) is only that partial chunk's length,
            // not the resource's total, so it must never win once _range_size
            // is known. _size is the right fallback only for a server that
            // answers with a plain 200 (full body) and never sends a 206.
            uint32_t knownSize = (_range_size > 0) ? _range_size : ((_size > 0) ? _size : 0);
            if (knownSize > 0 && rangeEnd >= knownSize)
                rangeEnd = knownSize - 1;
            snprintf(str, sizeof str, "bytes=%" PRIu32 "-%" PRIu32, position, rangeEnd);
            esp_http_client_set_header(_http, "Range", str);
            _rangeEnd = rangeEnd;
            sentRange = true;
            //Debug_printv("seeking range[%s] url[%s]", str, url.c_str());
        }
    }

    // POST
    // const char *post_data = "{\"field1\":\"value1\"}";
    // esp_http_client_set_post_field(client, post_data, strlen(post_data));

    //Debug_printv("--- PRE OPEN");
    int status = 0;
    esp_err_t rc;

    // For POST/PUT, skip esp_http_client_open() — that would send
    // Content-Length: 0 to the server.  Return 200 so the caller
    // knows the handle is configured.  close() will perform the full
    // HTTP cycle (connect, send headers+body, receive response).
    // The URL, method, and headers are already set on _http above.
    if (method == HTTP_METHOD_POST || method == HTTP_METHOD_PUT) {
        _is_open = true;
        return 200;
    }

    // Belongs to the response about to be read, not the one before it.
    _connectionClose = false;

    rc = esp_http_client_open(_http, 0);
    if (rc == ESP_OK)
    {
        // For GET/HEAD, fetch headers immediately
        int64_t lengthResp = esp_http_client_fetch_headers(_http);
        status = esp_http_client_get_status_code(_http);

        // Range not satisfiable on the position-0 probe (empty file or
        // range-hostile server): retry once without the Range header.
        // (position > 0 is NOT retried the same way: the retry drops Range
        // and gets the full body from byte 0, but _size/_position below are
        // only corrected when _size==0 — for a mid-transfer 416 that would
        // silently misalign the read instead of failing it cleanly. The
        // fix for that case is the corrected range-end math above, which
        // stops the overshoot-past-EOF that caused the 416 in the first
        // place.)
        // Status must be read BEFORE the _size assignment below so the 416
        // error body's length never pollutes _size.
        if (status == 416 && sentRange && position == 0)
        {
            Debug_printv("416 on range probe, retrying without Range header");
            int flushed = 0;
            esp_http_client_flush_response(_http, &flushed);
            esp_http_client_delete_header(_http, "Range");
            rc = esp_http_client_open(_http, 0);
            if (rc != ESP_OK) {
                Debug_printv("Connection failed on 416 retry...");
                return 0;
            }
            lengthResp = esp_http_client_fetch_headers(_http);
            status = esp_http_client_get_status_code(_http);
        }

        if (_size == 0 && lengthResp > 0 && status < 400) {
            _size = (uint32_t)lengthResp;
            _position = position;
        }
        // Range was requested before the status was known. A server may ignore
        // it and answer 200 with the full body (RFC 9110); 416 retry without
        // Range is also a full body. Leaving _rangeEnd bounded then caps the
        // next read and re-pages mid-response, which on a Range-ignoring
        // server restarts the file from byte 0 and duplicates the prefix.
        if (status != 206)
            _rangeEnd = UINT32_MAX;
        if (method != HTTP_METHOD_HEAD) {
            _is_open = true;
        }
        return status;
    }

    Debug_printv("Connection failed...");
    return 0;
}

// Parse filename from Content-Disposition header.
// Handles both RFC 5987 (filename*=UTF-8''name) and plain (filename="name" or filename=name).
// RFC 5987 form takes precedence when both are present.
static std::string parse_content_disposition_filename(const char *value)
{
    if (!value) return {};
    std::string v = value;
    std::string lower = v;
    std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);

    // Try filename*= (RFC 5987) first: charset'language'percent-encoded-value
    auto star = lower.find("filename*=");
    if (star != std::string::npos) {
        std::string rest = v.substr(star + 10); // skip "filename*="
        // Skip optional charset'language' prefix (e.g. "UTF-8''")
        auto q1 = rest.find('\'');
        if (q1 != std::string::npos) {
            auto q2 = rest.find('\'', q1 + 1);
            if (q2 != std::string::npos)
                rest = rest.substr(q2 + 1);
        }
        mstr::trim(rest);
        if (!rest.empty() && rest.front() == '"') rest = rest.substr(1);
        auto end = rest.find_first_of(";\"\r\n");
        if (end != std::string::npos) rest = rest.substr(0, end);
        // Percent-decode
        std::string out;
        for (size_t i = 0; i < rest.size(); ) {
            if (rest[i] == '%' && i + 2 < rest.size()) {
                char hex[3] = { rest[i+1], rest[i+2], '\0' };
                out += (char)strtol(hex, nullptr, 16);
                i += 3;
            } else {
                out += rest[i++];
            }
        }
        if (!out.empty()) return out;
    }

    // Fallback: plain filename=
    auto pos = lower.find("filename=");
    if (pos == std::string::npos) return {};
    std::string fname = v.substr(pos + 9); // skip "filename="
    mstr::trim(fname);
    if (!fname.empty() && fname.front() == '"') {
        fname = fname.substr(1);
        auto close = fname.find('"');
        if (close != std::string::npos) fname = fname.substr(0, close);
    } else {
        auto end = fname.find_first_of(";\r\n");
        if (end != std::string::npos) fname = fname.substr(0, end);
        mstr::trim(fname);
    }
    return fname;
}

// Defined further down, beside the rest of the TLS-failure state.
static void http_record_tls_error(esp_tls_error_handle_t h);

esp_err_t MeatHttpClient::_http_event_handler(esp_http_client_event_t *evt)
{
    MeatHttpClient* meatClient = (MeatHttpClient*)evt->user_data;

    switch(evt->event_id) {
        case HTTP_EVENT_ERROR: // This event occurs when there are any errors during execution
            Debug_printv("HTTP_EVENT_ERROR");
            meatClient->_error = 1;
            // evt->data is esp_transport_get_error_handle() -- the only place
            // the TLS handshake failure reason is exposed.  Do NOT print here:
            // this handler runs on whichever task drove the request, including
            // the IEC task, where console output over TCP corrupts the heap.
            http_record_tls_error((esp_tls_error_handle_t)evt->data);
            break;

        case HTTP_EVENT_ON_CONNECTED: // Once the HTTP has been connected to the server, no data exchange has been performed
            // Debug_printv("HTTP_EVENT_ON_CONNECTED");
            break;

        case HTTP_EVENT_HEADER_SENT: // After sending all the headers to the server
            // Debug_printv("HTTP_EVENT_HEADER_SENT");
            break;

        case HTTP_EVENT_ON_HEADER: // Occurs when receiving each header sent from the server
            // Does this server support resume?
            // Accept-Ranges: bytes

            // if (mstr::equals("Accept-Ranges", evt->header_key, false))
            // {
            //     if(meatClient != nullptr) {
            //         meatClient->isFriendlySkipper = mstr::equals("bytes", evt->header_value,false);
            //         Debug_printv("Accept-Ranges: %s",evt->header_value);
            //     }
            // }
            // A server that announces it is closing the connection makes the
            // handle unreusable — reusing it would write the next request into
            // a socket the peer has already torn down.
            if ( mstr::equals("Connection", evt->header_key, false) )
            {
                if ( meatClient != nullptr && mstr::contains(evt->header_value, (char *)"close", false) )
                    meatClient->_connectionClose = true;
            }

            if ( mstr::equals("DAV", evt->header_key, false) )
            {
                if ( mstr::contains(evt->header_value, (char *)"1") )
                {
                    Debug_printv("WebDAV support detected!");
                    if(meatClient != nullptr) {
                        meatClient->m_isWebDAV = true;
                    }
                }
            }
            else if (mstr::equals("Content-Range", evt->header_key, false))
            {
                //Debug_printv("Content-Range: %s",evt->header_value);
                if(meatClient != nullptr) {
                    meatClient->isFriendlySkipper = true;
                    auto cr = util_tokenize(evt->header_value, '/');
                    if( cr.size() > 1 )
                        meatClient->_range_size = std::stoul(cr[1]);
                }
                //Debug_printv("size[%lu] isFriendlySkipper[%d]", meatClient->_range_size, meatClient->isFriendlySkipper);
            }
            // what can we do UTF8<->PETSCII on this stream?
            else if (mstr::equals("Content-Type", evt->header_key, false))
            {
                std::string asString = evt->header_value;
                bool isText = mstr::isText(asString);

                if(meatClient != nullptr) {
                    meatClient->isText = isText;
                    //Debug_printv("* Content info present '%s', isText=%d!, type=%s", evt->header_value, isText, asString.c_str());
                }        
            }
            else if(mstr::equals("Last-Modified", evt->header_key, false))
            {
                // Last-Modified, value=Thu, 03 Dec 1992 08:37:20 - may be used to get file date
            }
            else if(mstr::equals("Content-Disposition", evt->header_key, false))
            {
                std::string value = evt->header_value;
                if ( mstr::contains( value, (char *)"index.prg" ) )
                {
                    meatClient->m_isDirectory = true;
                }
                std::string fname = parse_content_disposition_filename(evt->header_value);
                if (!fname.empty()) {
                    meatClient->contentDispositionFilename = fname;
                    Debug_printv("Content-Disposition filename: %s", fname.c_str());
                }
            }
            else if(mstr::equals("Content-Length", evt->header_key, false))
            {
                //Debug_printv("* Content len present '%s'", evt->header_value);
                meatClient->_size = atol(evt->header_value);
            }
            else if(mstr::equals("Location", evt->header_key, false))
            {
                //Debug_printv("* This page redirects from '%s' to '%s'", meatClient->url.c_str(), evt->header_value);
                //if ( mstr::compare(evt->header_value, "*://*") )
                if ( mstr::contains(evt->header_value, (char *)"://") )
                {
                    //Debug_printv("match");
                    auto origParsed = PeoplesUrlParser::parseURL(meatClient->url);
                    auto newParsed = PeoplesUrlParser::parseURL(evt->header_value);
                    // Re-inject credentials if the redirect URL has none but the original did,
                    // and both URLs target the same host (e.g. redirect strips user:pass@host).
                    if (newParsed->user.empty() && !origParsed->user.empty() && newParsed->host == origParsed->host) {
                        newParsed->user = origParsed->user;
                        newParsed->password = origParsed->password;
                        meatClient->url = newParsed->rebuildUrl();
                    } else {
                        meatClient->url = evt->header_value;
                    }
                }
                else
                {
                    //Debug_printv("no match");
                    if ( mstr::startsWith(evt->header_value, (char *)"/") )
                    {
                        // Absolute path redirect
                        auto u = PeoplesUrlParser::parseURL( meatClient->url );
                        meatClient->url = u->root() + evt->header_value;
                    }
                    else
                    {
                        // Relative path redirect
                        meatClient->url += evt->header_value;
                    }
                }

                //Debug_printv("new url '%s'", meatClient->url.c_str());
                meatClient->wasRedirected = true;
            }

            // Allow override in lambda
            meatClient->onHeader(evt->header_key, evt->header_value);

            break;

#if __cplusplus > 201703L
//#if ESP_IDF_VERSION > ESP_IDF_VERSION_VAL(5, 3, 0)
        case HTTP_EVENT_REDIRECT:

            Debug_printv("* This page redirects from '%s' to '%s'", meatClient->url.c_str(), evt->header_value);
            if ( mstr::startsWith(evt->header_value, (char *)"://") )
            {
                //Debug_printv("match");
                auto origParsed = PeoplesUrlParser::parseURL(meatClient->url);
                auto newParsed = PeoplesUrlParser::parseURL(evt->header_value);
                // Re-inject credentials if the redirect URL has none but the original did,
                // and both URLs target the same host (e.g. redirect strips user:pass@host).
                if (newParsed->user.empty() && !origParsed->user.empty() && newParsed->host == origParsed->host) {
                    newParsed->user = origParsed->user;
                    newParsed->password = origParsed->password;
                    meatClient->url = newParsed->rebuildUrl();
                } else {
                    meatClient->url = evt->header_value;
                }
            }
            else
            {
                //Debug_printv("no match");
                meatClient->url += evt->header_value;
            }
            meatClient->wasRedirected = true;
            break;
#endif

        case HTTP_EVENT_ON_DATA: // Occurs multiple times when receiving body data from the server. MAY BE SKIPPED IF BODY IS EMPTY!
            //Debug_printv("HTTP_EVENT_ON_DATA: len=%d", evt->data_len);
            if (evt->data_len > 0 && evt->data != nullptr) {
                // Append response data to postResponse buffer.
                // For POST/PUT (and deferred GET with _performPending) the
                // response is consumed post-facto from this buffer after
                // perform() completes.  For SIMPLE GET (openAndFetchHeaders)
                // the data is read directly via esp_http_client_read() —
                // buffering it here would cause a stale copy to be served
                // after the first _is_open=false return.
                if (meatClient->_performPending ||
                    meatClient->lastMethod == HTTP_METHOD_POST ||
                    meatClient->lastMethod == HTTP_METHOD_PUT) {
                    meatClient->postResponse.insert(
                        meatClient->postResponse.end(),
                        (uint8_t*)evt->data,
                        (uint8_t*)evt->data + evt->data_len
                    );
                    //Debug_printv("HTTP_EVENT_ON_DATA: saved %d bytes to postResponse (total %u)",
                    //    evt->data_len, (uint32_t)meatClient->postResponse.size());
                }
            }
            if (esp_http_client_is_chunked_response(evt->client)) {
                meatClient->_size += evt->data_len;
                meatClient->_sizeIsReceived = true;
                //Debug_printv("HTTP_EVENT_ON_DATA: chunked, added %d, total _size=%lu", evt->data_len, meatClient->_size);
            }
            break;

        case HTTP_EVENT_ON_FINISH:
            // Occurs when finish a HTTP session
            // This may get called more than once if esp_http_client decides to retry in order to handle a redirect or auth response
            //Debug_printv("HTTP_EVENT_ON_FINISH %u\r\n", uxTaskGetStackHighWaterMark(nullptr));
            // Keep track of how many times we "finish" reading a response from the server
            //Debug_printv("HTTP_EVENT_ON_FINISH");
            // If this response is a redirect, discard any body data
            // accumulated for it.  The next response (the actual 200)
            // will fill postResponse with the real body.
            {
                int stCode = esp_http_client_get_status_code(evt->client);
                if (stCode >= 300 && stCode < 400) {
                    meatClient->postResponse.clear();
                }
            }
            break;
        case HTTP_EVENT_DISCONNECTED: // The connection has been disconnected
            //Debug_printv("HTTP_EVENT_DISCONNECTED");
            //meatClient->m_bytesAvailable = 0;
            break;
    }
    return ESP_OK;
}

#include <fstream>
#include <sstream>
#include <sys/stat.h>


#include <esp_heap_caps.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>

static bool g_http_insecure = false;
static char *g_ca_cert = nullptr;
static size_t g_ca_cert_len = 0;
static bool g_ca_cert_loaded = false;

void http_set_insecure(bool v) { g_http_insecure = v; }

// --- TLS failure detail -----------------------------------------------------
// Set from _http_event_handler(), read by wget and iecDrive.  See http.h.
static bool g_tls_failed = false;
static int  g_tls_code = 0;    // esp_tls_error_code -- mbedTLS code, e.g. -0x3000
static int  g_tls_flags = 0;   // MBEDTLS_X509_BADCERT_* bits; 0 when unavailable

void http_clear_tls_error()
{
    g_tls_failed = false;
    g_tls_code = 0;
    g_tls_flags = 0;
}

bool http_had_tls_error() { return g_tls_failed; }

// Pull the reason out of the esp-tls error record attached to HTTP_EVENT_ERROR.
// Note esp_tls_get_and_clear_last_error() CLEARS the record, so this must run
// exactly once per failure -- which it does, from the event handler.
static void http_record_tls_error(esp_tls_error_handle_t h)
{
    if (h == nullptr) return;   // plain-HTTP errors reach the same event

    int code = 0, flags = 0;
    esp_err_t last = esp_tls_get_and_clear_last_error(h, &code, &flags);
    if (last == ESP_OK && code == 0 && flags == 0) return;  // nothing recorded

    // Only a handshake failure means "the certificate was rejected".  A read
    // timeout or a socket error also lands here and must not be reported as a
    // certificate problem.
    if (last != ESP_ERR_MBEDTLS_SSL_HANDSHAKE_FAILED && flags == 0) return;

    // Raw values before any interpretation -- the only way to tell which arm
    // of the mapping below a given server actually takes.
    Debug_printv("TLS failure: esp_err=0x%X mbedtls=-0x%04X verify_flags=0x%08X",
                 (unsigned)last, (unsigned)code, (unsigned)flags);

    g_tls_failed = true;
    g_tls_code = code;
    g_tls_flags = flags;
}

// Why the flag arms below are effectively dead with esp_crt_bundle, and why
// the error CODE is the usable signal instead:
//
// esp_tls_flags was 0x00000000 for every failure measured on hardware
// (www.c64.com, expired.badssl.com, wrong.host.badssl.com) -- a failed
// handshake never commits verify_result, so esp_mbedtls_verify_certificate()
// captures nothing.  The flag arms are kept because a build using cacert_buf
// or the global CA store can still populate them; they cost two compares.
//
// The code IS meaningful.  esp_crt_bundle hands mbedTLS an EMPTY CA chain and
// does all anchoring inside esp_crt_verify_callback(), so every chain reaches
// that callback with NOT_TRUSTED set at its top:
//   -0x3000  the callback itself failed -> no matching root in the bundle
//            (incomplete chain, or a CA the bundle does not carry)
//   -0x2700  the callback found the root and cleared NOT_TRUSTED, then
//            mbedTLS's own checks rejected the cert.  WHICH check is not
//            recoverable without flags, so the message must not guess.
static bool tls_untrusted() { return g_tls_code == -MBEDTLS_ERR_X509_FATAL_ERROR; }
static bool tls_bad_cert()  { return g_tls_code == -MBEDTLS_ERR_X509_CERT_VERIFY_FAILED; }

std::string http_last_tls_error()
{
    if (!g_tls_failed) return {};

    if (g_tls_flags & MBEDTLS_X509_BADCERT_EXPIRED)
        return "the server's certificate has expired";
    if (g_tls_flags & MBEDTLS_X509_BADCERT_FUTURE)
        return "the server's certificate is not valid yet - check this device's clock";
    if (g_tls_flags & MBEDTLS_X509_BADCERT_CN_MISMATCH)
        return "the server's certificate is for a different hostname";
    if (g_tls_flags & MBEDTLS_X509_BADCERT_REVOKED)
        return "the server's certificate has been revoked";
    if (g_tls_flags & MBEDTLS_X509_BADCERT_MISSING)
        return "the server presented no certificate";
    if (g_tls_flags & MBEDTLS_X509_BADCERT_NOT_TRUSTED)
        return "the server's certificate is not trusted - it sent an incomplete "
               "chain, or its CA is not in this device's bundle";

    if (tls_untrusted())
        return "the server's certificate could not be traced to a trusted CA - "
               "it sent an incomplete chain, or its CA is not in this device's bundle";
    if (tls_bad_cert())
        return "the server's certificate was rejected - it may be expired, not "
               "yet valid, or issued for a different hostname";

    return "the server's certificate could not be verified";
}

std::string http_last_tls_status()
{
    if (!g_tls_failed) return {};

    if (g_tls_flags & MBEDTLS_X509_BADCERT_EXPIRED)     return "CERT EXPIRED";
    if (g_tls_flags & MBEDTLS_X509_BADCERT_FUTURE)      return "CERT NOT YET VALID";
    if (g_tls_flags & MBEDTLS_X509_BADCERT_CN_MISMATCH) return "CERT NAME MISMATCH";
    if (g_tls_flags & MBEDTLS_X509_BADCERT_REVOKED)     return "CERT REVOKED";
    if (g_tls_flags & MBEDTLS_X509_BADCERT_MISSING)     return "NO CERT";
    if (g_tls_flags & MBEDTLS_X509_BADCERT_NOT_TRUSTED) return "CERT NOT TRUSTED";

    if (tls_untrusted()) return "CERT NOT TRUSTED";
    if (tls_bad_cert())  return "CERT REJECTED";
    return "CERT NOT VERIFIED";
}

static void load_ca_cert_from_flash()
{
    if (g_ca_cert_loaded) return;
    g_ca_cert_loaded = true;
    const char *ca_path = "/.sys/cert.pem";
    struct stat st;
    if (stat(ca_path, &st) != 0 || st.st_size <= 0) return;
    int fd = open(ca_path, O_RDONLY);
    if (fd < 0) return;
    g_ca_cert_len = (size_t)st.st_size;
    g_ca_cert = (char *)heap_caps_malloc(g_ca_cert_len + 1, MALLOC_CAP_SPIRAM);
    if (!g_ca_cert) g_ca_cert = (char *)malloc(g_ca_cert_len + 1);
    if (g_ca_cert) {
        ssize_t n = read(fd, g_ca_cert, g_ca_cert_len);
        g_ca_cert[n > 0 ? (size_t)n : 0] = '\0';
        Debug_printv("CA cert loaded from %s (%d bytes)", ca_path, (int)g_ca_cert_len);
    }
    close(fd);
}

void MeatHttpClient::init() {
    if (_http != nullptr) {
        // Reuse the handle when the origin (scheme://host) matches — avoids TCP
        // socket exhaustion after 3-4 fast POSTs (lwIP TIME_WAIT pool depletion).
        // Before reusing, flush ALL stale internal response state so redirect
        // bodies (e.g. Wikipedia's 303 "See Other") don't leak into the next
        // response.
        //
        // When the origin changes (different host or http↔https switch), the
        // handle must be destroyed and recreated because a TLS handle cannot
        // talk plain HTTP (and vice versa).
        size_t colon = url.find(':');
        std::string newOrigin;
        if (colon != std::string::npos) {
            size_t authEnd = url.find_first_of("/?#", colon + 3);
            newOrigin = url.substr(0, authEnd == std::string::npos ? url.size() : authEnd);
        }
        // Reuse requires clearing the handle's first_line_prepared flag, or
        // esp_http_client_open() skips regenerating the request line and the
        // server hangs waiting for a request that never arrives.  perform()
        // (POST/PUT) clears it internally; the GET/HEAD streaming path
        // (open() + fetch_headers()) historically did not, which is why
        // GET/HEAD used to rebuild the handle — and pay a fresh TLS
        // handshake — for every single request.
        //
        // From ESP-IDF 5.5.3 esp_http_client_connect() calls
        // esp_http_client_prepare() unconditionally, so the flag is cleared on
        // every open() and GET/HEAD are reusable too.  That version is also
        // where prepare() became public API, which is what lets the reuse path
        // below assert the requirement itself rather than depend on connect()
        // internals.  Older ESP-IDF keeps the rebuild-per-request behaviour.
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 5, 3)
        bool methodCanReuse = true;
#else
        bool methodCanReuse = (lastMethod == HTTP_METHOD_POST || lastMethod == HTTP_METHOD_PUT);
#endif
        // The connection is only reusable when the previous response was read
        // to its end — otherwise the unread remainder is still queued on the
        // socket and would be parsed as the next response.  A HEAD has to be
        // special-cased: it never carries a body, but is_complete_data_received()
        // compares data_process (0) against the Content-Length the headers
        // advertised and so reports false forever.
        //
        // Only a NON-ERROR HEAD though.  A server that generates an error
        // document sends it even in reply to a HEAD, and esp_http_client tells
        // the parser to skip a HEAD's body (http_on_headers_complete returns 1
        // for HTTP_METHOD_HEAD), so those bytes are never consumed by anything
        // — they stay in the socket and the next response would be read out of
        // them.  Nothing in the handle can drain them, so the only safe move is
        // to drop the connection.  It costs nothing: a failed HEAD is a
        // FILE NOT FOUND that ends the operation anyway.
        bool bodyDrained = (lastMethod == HTTP_METHOD_HEAD && lastRC > 0 && lastRC < 400)
                           || esp_http_client_is_complete_data_received(_http);

        if (!newOrigin.empty() && newOrigin == _httpOrigin &&
            methodCanReuse && bodyDrained && !_connectionClose) {
            // Same origin — clear stale response state and reuse.
            //
            // The handle's CACHED buffer (body bytes that arrived in the same
            // segment as the headers, held in orig_raw_data/raw_len) needs no
            // draining here: esp_http_client_connect() calls
            // esp_http_client_prepare() on every open(), and prepare() clears
            // that buffer — natively from ESP-IDF 5.5.5 / 6.1.3, and via
            // patch_framework.py's esp-idf#18359 backport before that.  Without
            // one of those in place the next response is parsed on top of the
            // previous one's leftovers, so REUSE DEPENDS ON THE PATCH BEING
            // APPLIED — patch_framework.py has to be in extra_scripts.
            //
            // flush_response() must not run after a HEAD: is_complete_data_received()
            // is false forever for one (see above) while get_data() returns 0
            // for one, so the loop inside it would spin.
            if (lastMethod != HTTP_METHOD_HEAD) {
                int flushed = 0;
                esp_http_client_flush_response(_http, &flushed);
            }

            esp_http_client_set_url(_http, url.c_str());
            esp_http_client_set_method(_http, HTTP_METHOD_GET);
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 5, 3)
            // Clears first_line_prepared so the request line is regenerated,
            // re-inits the response parser, and drops the previous response's
            // Location and auth headers.  Redundant with the call inside
            // esp_http_client_connect() on this version, and kept because it
            // is what makes reuse correct here rather than incidentally so.
            // Runs after set_url() so the auth header is rebuilt from the
            // credentials of the NEW url.
            esp_http_client_prepare(_http);
#endif
            // Clear any POST body state that the prior request left on the handle.
            // Without this, the ESP-IDF handle retains a dangling post_data_ pointer
            // (set by esp_http_client_set_post_field during the previous POST) and
            // the internal first_line_prepared flag stays true, which causes
            // esp_http_client_open() to skip regenerating the request line.
            esp_http_client_set_post_field(_http, NULL, 0);
            esp_http_client_reset_redirect_counter(_http);
            _is_open = false;
            postResponse.clear();
            preservedPostResponse.clear();
            preservedPostResponseSize = 0;
            _size = 0;
            _position = 0;
            lastRC = 0;
            _reusedHandle = true;
            Debug_printv("init: reused handle for %s", newOrigin.c_str());
            return;
        }
        // Not reusable (different origin, undrained body, or a server that
        // asked to close) — full cleanup.
        esp_http_client_cleanup(_http);
        _http = nullptr;
    }
    // Building a fresh handle: any close request belonged to the connection
    // just dropped and must not suppress reuse of the new one.
    _reusedHandle = false;
    _connectionClose = false;
    // Clear stale response data from prior requests regardless of origin.
    // Without this, a HEAD to a different origin preserves old POST
    // response data that the next GET restores, serving stale bytes
    // (e.g. chat JSON) as the first bytes of a LOADed file.
    preservedPostResponse.clear();
    preservedPostResponseSize = 0;
    postResponse.clear();
    _is_open = false;

    esp_http_client_config_t config;
    memset(&config, 0, sizeof(config));
    // Use the actual request URL so esp_http_client_init allocates the correct transport
    // (TCP for http://, TCP+TLS for https://) without a later scheme-switch in set_url.
    // Fall back to plain HTTP when url is not yet set (constructor call).
    config.url = url.empty() ? "http://localhost/" : url.c_str();
    config.auth_type = HTTP_AUTH_TYPE_BASIC;

    std::string user_agent = USER_AGENT;
    user_agent = mstr::format(USER_AGENT, ESP.getFirmwareVersion().c_str());
    config.user_agent = user_agent.c_str();

    config.method = HTTP_METHOD_GET;
    config.timeout_ms = 10000;
    config.disable_auto_redirect = disableAutoRedirect;
    config.max_redirection_count = 10;
    config.event_handler = _http_event_handler;
    config.user_data = this;
    config.keep_alive_enable = true;
    config.keep_alive_idle = 5;
    config.keep_alive_interval = 5;
    config.skip_cert_common_name_check = true;


    if (!g_http_insecure) {
        // Set CERT.PEM source here flash or bundled
        // load_ca_cert_from_flash();
        // if (g_ca_cert && g_ca_cert_len > 0) {
        //     config.cert_pem = g_ca_cert;
        // }
        // else 
        {
            config.crt_bundle_attach = esp_crt_bundle_attach;
        }
        config.skip_cert_common_name_check = false;
    }

    //Debug_printv("HTTP Init url[%s]", url.c_str());
    _http = esp_http_client_init(&config);
    if (_http != nullptr) {
        size_t c = url.find(':');
        if (c != std::string::npos) {
            size_t authEnd = url.find_first_of("/?#", c + 3);
            _httpOrigin = url.substr(0, authEnd == std::string::npos ? url.size() : authEnd);
        }
    }
}
