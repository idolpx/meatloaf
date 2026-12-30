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

#ifndef MIN_CONFIG
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"

#include "handler.h"
#include "../web_server.h"

#include "../../../include/debug.h"

#include "webdav_server.h"
#include "request.h"
#include "response.h"
#include "body_capture.h"

#include <cstring>
#include <cstdlib>
#include <string>
#include <sys/stat.h>

// A non-ESP_OK return makes esp_http_server close the socket, required when the
// request body was not read to its end: a chunked body has no Content-Length
// for the server to skip by, so the leftover bytes would be parsed as the next
// request. connectionReusable() is false in exactly that case (an unterminated
// or errored chunked body). A response that broke off can only be ended by
// closing it too.
static esp_err_t finish(WebDav::Request &req, const WebDav::Response &resp)
{
    if (resp.sendFailed())
        return ESP_FAIL;
    req.finishBody();
    return req.connectionReusable() ? ESP_OK : ESP_FAIL;
}

static esp_err_t serve_get(httpd_req_t *httpd_req)
{
    auto *server = static_cast<WebDav::Server *>(httpd_req->user_ctx);
    WebDav::Request req(httpd_req);
    WebDav::Response resp(httpd_req);
    struct CaptureReset
    {
        httpd_req_t *r;
        ~CaptureReset() { WebDav::body_capture_reset(r); }
    } captureReset{httpd_req};

    int ret = server->doGet(req, resp);
    if (ret == 200 || ret == 206 || ret == 416)
        return finish(req, resp);   // response already sent (raw)
    if (ret < 0)
        return ESP_FAIL;      // failed mid-body: drop the connection
    resp.setStatus(ret);
    HttpServer::send_http_error(httpd_req, ret);
    return finish(req, resp);
}

static esp_err_t serve_dav(httpd_req_t *httpd_req)
{
    WebDav::Server *server = (WebDav::Server *)httpd_req->user_ctx;
    WebDav::Request req(httpd_req);
    WebDav::Response resp(httpd_req);
    int ret;

    // Mark this request's captured body prefix consumed on every exit path, so
    // the next request on a kept-alive connection starts with a fresh buffer.
    struct CaptureReset
    {
        httpd_req_t *r;
        ~CaptureReset() { WebDav::body_capture_reset(r); }
    } captureReset{httpd_req};


    if ( !req.parseRequest() )
    {
        resp.setStatus(400);
        resp.flushHeaders();
        resp.closeBody();
        return ESP_OK;
    }

    Debug_printv("%d %s[%s]", httpd_req->method, http_method_str((enum http_method)httpd_req->method), httpd_req->uri);

    switch (httpd_req->method)
    {
    case HTTP_COPY:
        ret = server->doCopy(req, resp);
        break;
    case HTTP_DELETE:
        ret = server->doDelete(req, resp);
        break;
    case HTTP_GET:
        ret = server->doGet(req, resp);
        if ( ret == 200 || ret == 206 || ret == 416 )
            return finish(req, resp);
        if ( ret < 0 )
            return ESP_FAIL;
        break;
    case HTTP_HEAD:
        ret = server->doHead(req, resp);
        if ( ret == 200 )
            return finish(req, resp);
        break;
    case HTTP_LOCK:
        ret = server->doLock(req, resp);
        if ( ret == 200 )
            return finish(req, resp);
        break;
    case HTTP_MKCOL:
        ret = server->doMkcol(req, resp);
        break;
    case HTTP_MOVE:
        ret = server->doMove(req, resp);
        break;
    case HTTP_OPTIONS:
        ret = server->doOptions(req, resp);
        break;
    case HTTP_PROPFIND:
        ret = server->doPropfind(req, resp);
        if (ret == 207)
            return finish(req, resp);
        break;
    case HTTP_PROPPATCH:
        ret = server->doProppatch(req, resp);
        if (ret == 207)
            return finish(req, resp);
        break;
    case HTTP_PUT:
        ret = server->doPut(req, resp);
        break;
    case HTTP_UNLOCK:
        ret = server->doUnlock(req, resp);
        break;
    default:
        return ESP_ERR_HTTPD_INVALID_REQ;
    }

    // The method already sent its own response (e.g. an error with a body).
    if ( resp.wasSent() )
        return finish(req, resp);

    // .config cache invalidation happens inside the methods themselves
    // (Server::configTouched): only they know whether a folder or a .config
    // file was involved. Clearing it after every PUT/DELETE made each file of
    // a Finder copy or delete re-probe every parent folder on the SD card.

    resp.setStatus(ret);

    if ( (ret > 399) && (httpd_req->method == HTTP_GET) )
    {
        // Browser-facing GET errors get the HTML error page.
        HttpServer::send_http_error(httpd_req, ret);
    }
    else
    {
        // WebDAV clients only need the status line. Building the HTML error
        // page costs several flash opens per miss, and bulk transfers hit
        // this path with a PROPFIND 404 for every file before its PUT.
        resp.flushHeaders();
        resp.closeBody();
    }

    return finish(req, resp);
}

// ---- Big transfers in the background ----------------------------------------
// esp_http_server runs every handler on its one task, so a 20 MB GET held up
// every other request for its whole duration (a Depth 1 PROPFIND waited 106 s).

static const size_t DAV_ASYNC_MIN = 65536;

static std::string req_header(httpd_req_t *req, const char *name)
{
    size_t len = httpd_req_get_hdr_value_len(req, name);
    if (len == 0)
        return "";
    std::string v(len, '\0');
    if (httpd_req_get_hdr_value_str(req, name, &v[0], len + 1) != ESP_OK)
        return "";
    return v;
}

static bool put_is_big(httpd_req_t *req)
{
    if (req->content_len > DAV_ASYNC_MIN)
        return true;
    std::string te = req_header(req, "Transfer-Encoding");
    if (te.find("chunked") == std::string::npos)
        return false;
    // Chunked (Finder): use the length it announces; unknown counts as big.
    std::string x = req_header(req, "X-Expected-Entity-Length");
    if (x.empty())
        return true;
    return strtoull(x.c_str(), nullptr, 10) > DAV_ASYNC_MIN;
}

static bool get_is_big(const std::string &path)
{
    struct stat st;
    return !path.empty() && stat(path.c_str(), &st) == 0 && (size_t)st.st_size > DAV_ASYNC_MIN;
}

// FatFs is built without file locking (CONFIG_FATFS_FS_LOCK=0), so nothing else
// keeps this task from deleting or rewriting the file a transfer has open.
static void wait_for_file_in_use(httpd_req_t *httpd_req, WebDav::Server &server)
{
    auto running = server.transfers.current();
    WebDav::Request req(httpd_req);
    if (running && server.interferes(req, httpd_req->method, running->path, running->writes))
        server.transfers.waitUntilIdle();
}

esp_err_t webdav_get(httpd_req_t *httpd_req)
{
    auto *server = static_cast<WebDav::Server *>(httpd_req->user_ctx);
    wait_for_file_in_use(httpd_req, *server);
    std::string path = server->uriToPath(httpd_req->uri);
    if (get_is_big(path)
        && server->transfers.start({httpd_req, path, false}, serve_get).is_success())
        return ESP_OK;
    return serve_get(httpd_req);
}

esp_err_t webdav_handler(httpd_req_t *httpd_req)
{
    auto *server = static_cast<WebDav::Server *>(httpd_req->user_ctx);
    wait_for_file_in_use(httpd_req, *server);
    if (httpd_req->method == HTTP_PUT && put_is_big(httpd_req))
    {
        std::string path = server->uriToPath(httpd_req->uri);
        if (server->transfers.start({httpd_req, path, true}, serve_dav).is_success())
            return ESP_OK;
    }
    return serve_dav(httpd_req);
}

std::unique_ptr<WebDav::Server> webdav_register(httpd_handle_t server, const char *root_uri,
                                                const char *root_path)
{
    auto webDavServer = std::make_unique<WebDav::Server>(root_uri, root_path);

    static std::string dav_uri_pattern;
    if (strlen(root_uri) > 1)
        dav_uri_pattern = std::string(root_uri) + "/*";
    else
        dav_uri_pattern = "/*";

    httpd_uri_t uri_dav = {
        .uri = dav_uri_pattern.c_str(),
        .method = http_method(0),
        .handler = webdav_handler,
        .user_ctx = webDavServer.get(),
        .is_websocket = false
    };

    http_method methods[] = {
        HTTP_COPY,
        HTTP_DELETE,
        HTTP_HEAD,
        HTTP_LOCK,
        HTTP_MKCOL,
        HTTP_MOVE,
        HTTP_OPTIONS,
        HTTP_PROPFIND,
        HTTP_PROPPATCH,
        HTTP_PUT,
        HTTP_UNLOCK,
    };

    for (int i = 0; i < (int)(sizeof(methods) / sizeof(methods[0])); i++)
    {
        uri_dav.method = methods[i];
        httpd_register_uri_handler(server, &uri_dav);
    }
    return webDavServer;
}

#endif // MIN_CONFIG
