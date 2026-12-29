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

#pragma once

#include <string>
#include <vector>
#include <map>
#include <cstdio>
#include <cstring>

#include <esp_http_server.h>

#include "../../include/debug.h"

/* Some commonly used status codes */
#define HTTPD_200      "200 OK"                     /*!< HTTP Response 200 */
#define HTTPD_201      "201 Created"
#define HTTPD_204      "204 No Content"             /*!< HTTP Response 204 */
#define HTTPD_207      "207 Multi-Status"           /*!< HTTP Response 207 */
#define HTTPD_400      "400 Bad Request"            /*!< HTTP Response 400 */
#define HTTPD_403      "403 Forbidden"
#define HTTPD_404      "404 Not Found"              /*!< HTTP Response 404 */
#define HTTPD_405      "405 Method Not Allowed"
#define HTTPD_408      "408 Request Timeout"        /*!< HTTP Response 408 */
#define HTTPD_409      "409 Conflict"
#define HTTPD_412      "412 Precondition Failed"
#define HTTPD_415      "415 Unspported Media Type"
#define HTTPD_500      "500 Internal Server Error"  /*!< HTTP Response 500 */
#define HTTPD_501      "501 Not Implemented"
#define HTTPD_507      "507 Insufficient Storage"

namespace WebDav
{

    class MultiStatusResponse
    {
    public:
        std::string href;
        std::string status;
        std::map<std::string, std::string> props;
        bool isCollection;
    };

    class Response
    {
    public:
        Response(httpd_req_t *httpd_req) {
            req = httpd_req;
        }
        ~Response() {}

        void setDavHeaders();
        void setHeader(std::string header, std::string value);
        void setHeader(std::string header, size_t value);
        void flushHeaders();

        // Functions that depend on the underlying web server implementation
        // Status line text for every code the server produces. Anything else
        // is logged and reported as 500 - httpd_resp_set_status(NULL) crashes.
        static const char *statusText(int code)
        {
            switch (code)
            {
                case 200: return "200 OK";
                case 201: return "201 Created";
                case 204: return "204 No Content";
                case 206: return "206 Partial Content";
                case 207: return "207 Multi-Status";
                case 302: return "302 Found";
                case 304: return "304 Not Modified";
                case 400: return "400 Bad Request";
                case 403: return "403 Forbidden";
                case 404: return "404 Not Found";
                case 405: return "405 Method Not Allowed";
                case 408: return "408 Request Timeout";
                case 409: return "409 Conflict";
                case 412: return "412 Precondition Failed";
                case 415: return "415 Unsupported Media Type";
                case 416: return "416 Range Not Satisfiable";
                case 423: return "423 Locked";
                case 500: return "500 Internal Server Error";
                case 501: return "501 Not Implemented";
                case 502: return "502 Bad Gateway";
                case 503: return "503 Service Unavailable";
                case 507: return "507 Insufficient Storage";
                default:
                    Debug_printv("unhandled status [%d], sending 500", code);
                    return "500 Internal Server Error";
            }
        }

        void setStatus(int ret)
        {
            statusCode = ret;
            httpd_resp_set_status(req, statusText(ret));
            setDavHeaders();
        }

        // Every WebDAV response is written by hand in as few writes as
        // possible. httpd_resp_send()/_send_chunk() put the status line,
        // each header and each chunk's framing in separate writes, and with
        // TCP_NODELAY each became its own WiFi packet: ~55 ms per response
        // even with no body, and a Finder copy makes ~12 requests per file.
        void setContentType(const char *ct)
        {
            headers["Content-Type"] = ct;
        }

        // Status line + headers (+ body, when given) in one write. With
        // hasLength false the body follows as chunks via sendChunk().
        // Nothing may be sent through httpd_resp_* afterwards.
        bool sendHeadersRaw(int status, uint64_t contentLength, bool hasLength,
                            const char *body = nullptr, size_t bodyLen = 0)
        {
            setDavHeaders();
            std::string h = "HTTP/1.1 ";
            h += statusText(status);
            h += "\r\n";
            for (const auto &kv : headers)
                h += kv.first + ": " + kv.second + "\r\n";
            if (hasLength)
                h += "Content-Length: " + std::to_string(contentLength) + "\r\n";
            else
                h += "Transfer-Encoding: chunked\r\n";
            h += "\r\n";
            if (body && bodyLen)
                h.append(body, bodyLen);
            headersSent = true;
            return sendRaw(h.data(), h.size());
        }

        bool sendRaw(const char *buf, size_t len)
        {
            sent = true;
            // After a gap the client would take what follows for something else
            if (failed)
                return false;
            while (len > 0)
            {
                int n = httpd_send(req, buf, len);
                if (n <= 0)
                {
                    failed = true;
                    return false;
                }
                buf += n;
                len -= (size_t)n;
            }
            return true;
        }

        // One chunk of a chunked body, framing and data in one write. The
        // first call sends the status line and headers.
        bool sendChunk(const char *buf, ssize_t len = -1)
        {
            if (len == -1)
                len = strlen(buf);
            if (!headersSent && !sendHeadersRaw(statusCode, 0, false))
                return false;
            if (len == 0)
                return true;   // an empty chunk would end the body
            char hex[16];
            int hl = snprintf(hex, sizeof(hex), "%x\r\n", (unsigned)len);
            std::string c;
            c.reserve(hl + len + 2);
            c.append(hex, hl);
            c.append(buf, len);
            c.append("\r\n", 2);
            return sendRaw(c.data(), c.size());
        }

        void closeChunk()
        {
            if (!headersSent)
                sendHeadersRaw(statusCode, 0, false);
            sendRaw("0\r\n\r\n", 5);
        }

        void sendBody(const char *buf, ssize_t len = -1)
        {
            if (len == -1)
                len = strlen(buf);
            sendHeadersRaw(statusCode, len, true, buf, len);
        }

        void closeBody()
        {
            sendHeadersRaw(statusCode, 0, true);
        }

        // True once any part of the response has gone out; the handler then
        // must not send a status of its own.
        bool wasSent() const { return sent; }

        // True once a send has failed. Only closing the connection tells the
        // client that the response is not complete.
        bool sendFailed() const { return failed; }

private:
        bool sent = false;
        bool failed = false;
        bool headersSent = false;
        int statusCode = 200;
        void writeHeader(const char *header, const char *value)
        {
            httpd_resp_set_hdr(req, header, value);
            //Debug_printv("%s: %s", header, value);
        }

        httpd_req_t *req;
        bool chunked = false;

        std::map<std::string, std::string> headers;
    };

} // namespace