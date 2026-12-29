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

#include "request.h"
#include "body_capture.h"

#include <esp_http_server.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <cctype>
#include <cstring>
#include <string>

// Real socket read behind the session recv function (see body_capture.cpp).
extern "C" int httpd_default_recv(httpd_handle_t hd, int sockfd, char *buf, size_t buf_len, int flags);

using namespace WebDav;

bool Request::parseRequest() {
    std::string s;

    s = getHeader("Overwrite");
    if (!s.empty()) {
        if (s == "F")
            overwrite = false;
        else if (s != "T")
            return false;
    }

    s = getHeader("Depth");
    if (!s.empty()) {
        if (s == "0")
            depth = DEPTH_0;
        else if (s == "1")
            depth = DEPTH_1;
        else if (s != "infinity")
            return false;
    }

    return true;
}

std::string Request::getDestination() {
    return localPath(getHeader("Destination"));
}

std::string Request::localPath(const std::string &uri) {
    std::string host = getHeader("Host");

    // RFC 4918 10.3 allows an absolute path as well as an absolute URI.
    if (!uri.empty() && uri[0] == '/')
        return uri;

    if (uri.empty() || host.empty())
        return "";

    size_t pos = uri.find(host);
    if (pos == std::string::npos)
        return "";

    return uri.substr(pos + host.length());
}

bool Request::isChunked() {
    if (!chunkedKnown) {
        std::string te = getHeader("Transfer-Encoding");
        for (auto &c : te)
            c = tolower((unsigned char)c);
        chunkedFlag = te.find("chunked") != std::string::npos;
        chunkedKnown = true;
    }
    return chunkedFlag;
}

size_t Request::expectedEntityLength() {
    if (!expectedKnown) {
        std::string v = getHeader("X-Expected-Entity-Length");
        expectedLen = 0;
        for (size_t i = 0; i < v.size(); ++i) {
            if (v[i] < '0' || v[i] > '9') {
                expectedLen = 0;        // not a plain number: ignore it
                break;
            }
            expectedLen = expectedLen * 10 + (v[i] - '0');
        }
        expectedKnown = true;
    }
    return expectedLen;
}

// A client that sent "Expect: 100-continue" holds the body back until we
// answer; esp_http_server never does, so we must (macOS Finder stalls its PUT
// body without this).
void Request::handleExpect() {
    if (continueSent)
        return;
    if (getHeader("Expect").empty())
        return;
    if (body_capture_continue_sent(req)) {   // already sent by the recv override
        continueSent = true;
        return;
    }
    sendContinue();
    continueSent = true;
}

// Point the raw-body reader at the prefix the session recv override captured:
// everything after the request's CRLFCRLF. Anything past this prefix is read
// straight from the socket by recvRaw. Failure here means the prefix was
// unavailable (no capture ctx / overflow / header terminator not found), so a
// chunked body cannot be reconstructed and the read is failed rather than
// silently truncated.
void Request::initCapture() {
    capInit = true;
    if (!body_capture_get(req, &capBuf, &capEnd)) {
        captureFailed = true;
        capBuf = nullptr;
        capEnd = 0;
    }
    capPos = 0;
}

// Raw body bytes: first drain the captured prefix, then read the socket for the
// remainder. httpd_default_recv reads the socket directly (not the parser's
// pending buffer), and the prefix already holds every byte the parser took off
// the socket, so the two sources never overlap.
int Request::recvRaw(char *buf, size_t len) {
    if (!capInit)
        initCapture();

    if (capPos < capEnd) {
        size_t n = capEnd - capPos;
        if (n > len)
            n = len;
        memcpy(buf, capBuf + capPos, n);
        capPos += n;
        return (int)n;
    }

    if (captureFailed)
        return -1;      // no reliable prefix: cannot continue the chunked body

    for (int tries = 0; tries < recvTries; ++tries) {
        int r = httpd_default_recv(req->handle, httpd_req_to_sockfd(req), buf, len, 0);
        if (r != HTTPD_SOCK_ERR_TIMEOUT)
            return r;   // data, peer close (0), or a genuine error
    }
    Debug_printv("recv timed out %d times, giving up len[%d]", recvTries, (int)len);
    return -1;
}

bool Request::recvByte(char *c) {
    return recvRaw(c, 1) == 1;
}

// Read one CRLF-terminated framing line (chunk-size line or trailer) into
// line[], NUL-terminated, CR/LF stripped. False on socket error, a stray CR,
// or an overlong line.
bool Request::readChunkLine(char *line, size_t cap) {
    size_t n = 0;
    for (;;) {
        char c;
        if (!recvByte(&c))
            return false;
        if (c == '\r') {
            if (!recvByte(&c) || c != '\n')
                return false;
            break;
        }
        if (c == '\n')      // tolerate bare LF
            break;
        if (n + 1 >= cap)
            return false;
        line[n++] = c;
    }
    line[n] = 0;
    return true;
}

void Request::finishBody() {
    if (unterminated)
        readEnding();
    // httpd still holds the start of a chunked body and would run it as the
    // next request.
    if (isChunked() && connectionReusable())
        body_capture_drop_read_ahead(req);
}

void Request::readEnding() {
    // Closing with these bytes unread resets the connection, and the client
    // can lose the response. Wait half a second at most: some never send them.
    int fd = httpd_req_to_sockfd(req);
    struct timeval usual = {};
    socklen_t size = sizeof(usual);
    if (getsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &usual, &size) != 0)
        return;
    struct timeval brief = {};
    brief.tv_usec = 500000;
    if (setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &brief, sizeof(brief)) != 0)
        return;
    recvTries = 1;

    char line[128];
    if (readChunkLine(line, sizeof(line)) && !line[0]) {
        chunksDone = false;
        if (readBodyChunked(line, 1) == 0)      // the 0-chunk and its trailer
            unterminated = false;
    }

    // A connection stuck with the brief timeout must not be used again.
    if (setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &usual, sizeof(usual)) != 0)
        broken = true;
}

int Request::readBodyChunked(char *buf, int len) {
    if (broken)
        return -1;
    if (chunksDone || len <= 0)
        return 0;

    if (chunkLeft == 0) {
        // chunk-size line: hex digits, then optional ";ext" up to CRLF
        char line[128];
        if (!readChunkLine(line, sizeof(line))) {
            Debug_printv("bad chunk-size line");
            return chunkFail();
        }
        size_t size = 0;
        int i = 0;
        bool any = false;
        for (; line[i]; ++i) {
            char c = line[i];
            unsigned d;
            if (c >= '0' && c <= '9')      d = c - '0';
            else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
            else break;
            if (size > 0x0FFFFFFF)         // absurd chunk size: bail out
                return chunkFail();
            size = (size << 4) | d;
            any = true;
        }
        if (!any)
            return chunkFail();
        if (line[i] && line[i] != ';' && line[i] != ' ' && line[i] != '\t')
            return chunkFail();
        if (size == 0) {
            // trailer section: header lines until an empty line
            for (;;) {
                if (!readChunkLine(line, sizeof(line)))
                    return chunkFail();
                if (!line[0])
                    break;
            }
            chunksDone = true;
            return 0;
        }
        chunkLeft = size;
    }

    int want = (size_t)len < chunkLeft ? len : (int)chunkLeft;
    int r = recvRaw(buf, want);
    if (r <= 0)
        return chunkFail();
    chunkLeft -= r;
    bodyDone += r;

    if (chunkLeft == 0) {
        // Stop here if the client told us the body length and we now have it.
        // macOS webdavfs holds back the CRLF + 0-chunk that close the body until
        // it has seen a response, so reading on would deadlock: it waits for our
        // reply, we wait for its framing. finishBody() reads the rest once the
        // response is out.
        size_t expected = expectedEntityLength();
        if (expected > 0 && bodyDone >= expected) {
            chunksDone = true;
            unterminated = true;
            return r;
        }

        // consume the CRLF that closes the chunk data
        char c;
        if (!recvByte(&c))
            return chunkFail();
        if (c == '\r' && !recvByte(&c))
            return chunkFail();
        if (c != '\n')
            return chunkFail();
    }
    return r;
}
