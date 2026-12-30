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
#include <sys/socket.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <esp_heap_caps.h>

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

static WebDav::Server *s_dav_server = nullptr;

static esp_err_t serve_get(httpd_req_t *httpd_req)
{
    if (!s_dav_server)
        return ESP_FAIL;
    WebDav::Request req(httpd_req);
    WebDav::Response resp(httpd_req);
    struct CaptureReset
    {
        httpd_req_t *r;
        ~CaptureReset() { WebDav::body_capture_reset(r); }
    } captureReset{httpd_req};

    int ret = s_dav_server->doGet(req, resp);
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

// ---- Big transfers on a worker task -----------------------------------------
// esp_http_server runs every handler on its one task, so a 20 MB GET held up
// every other request for its whole duration (a Depth 1 PROPFIND waited
// 106 s). GETs and PUTs larger than DAV_ASYNC_MIN are handed to one worker
// task with httpd_req_async_handler_begin(); the httpd task then goes back to
// listings and small requests while the transfer runs (it skips a socket that
// an async request owns, for select() and LRU purge alike). One big transfer
// runs on the worker; one that arrives meanwhile runs on the httpd task. The worker is created on first use and exits after
// DAV_WORKER_IDLE_MS with nothing to do: its stack is internal DRAM (no PSRAM
// fallback for task stacks), and a resident one split the largest free
// internal block from 32 KB to 11 KB. Offloading is skipped when internal
// DRAM is tight, since the worker plus request state would otherwise leave
// too little DMA RAM for SDSPI's bounce/private buffers and lwIP; the transfer
// then runs inline on the existing httpd stack. s_dav_mu makes "queue a job"
// and "the worker decides to exit" mutually exclusive, so no job is left behind.

static const size_t   DAV_ASYNC_MIN = 65536;
static const int      DAV_QUEUE_LEN = 1;   // the worker takes a job only when idle
static const uint32_t DAV_WORKER_IDLE_MS = 30000;
static const size_t   DAV_WORKER_STACK = 8192;
// Below this much free/largest 8-bit internal DRAM, serve the transfer inline
// even if a worker already exists. Measured on fujiloaf-rev0: creating the
// worker and serving one request takes about 9 KB of DRAM; 16 KB free leaves
// room for the SD bounce/SPI DMA buffers and lwIP state. The largest-block
// check rejects fragmented heaps even when their total free size looks
// adequate.
static const size_t   DAV_WORKER_MIN_FREE = 16384;
static const size_t   DAV_WORKER_MIN_LARGEST = DAV_WORKER_STACK + 3072;

struct DavJob
{
    httpd_req_t *req;     // async copy, owned by the worker until complete()
    bool get;
};

static QueueHandle_t s_dav_jobs = nullptr;
static SemaphoreHandle_t s_dav_mu = nullptr;
static TaskHandle_t s_dav_worker = nullptr;
// webdav_shutdown(): set while the server stops. The worker then completes
// queued jobs without touching their sockets, and the running job's socket is
// shut down so it ends at once. Guarded by s_dav_mu.
static bool s_dav_stopping = false;
static bool s_dav_busy = false;
static bool s_dav_ending = false;   // busy, but the transfer itself is over
static int s_dav_current_fd = -1;
static std::string s_dav_path;      // the file the busy worker moves
static bool s_dav_writes = false;   // to that file

static void dav_worker(void *)
{
    DavJob job;
    for (;;)
    {
        if (xQueueReceive(s_dav_jobs, &job, pdMS_TO_TICKS(DAV_WORKER_IDLE_MS)) != pdTRUE)
        {
            xSemaphoreTake(s_dav_mu, portMAX_DELAY);
            if (uxQueueMessagesWaiting(s_dav_jobs) == 0)
            {
                s_dav_worker = nullptr;
                xSemaphoreGive(s_dav_mu);
                vTaskDelete(NULL);
            }
            xSemaphoreGive(s_dav_mu);
            continue;
        }
        int fd = httpd_req_to_sockfd(job.req);
        xSemaphoreTake(s_dav_mu, portMAX_DELAY);
        bool stopping = s_dav_stopping;
        s_dav_busy = true;
        s_dav_current_fd = stopping ? -1 : fd;
        xSemaphoreGive(s_dav_mu);

        esp_err_t r = stopping ? ESP_FAIL : (job.get ? serve_get(job.req) : serve_dav(job.req));

        xSemaphoreTake(s_dav_mu, portMAX_DELAY);
        s_dav_current_fd = -1;
        s_dav_ending = true;
        xSemaphoreGive(s_dav_mu);
        // The handler asked for the connection to close (a body left unread,
        // or a failed transfer). End its input before complete(): the response
        // has been sent, httpd sees end-of-stream when it resumes and closes
        // the session itself. Triggering a close instead races either way -
        // before complete() httpd can reuse the slot while for_async_req is
        // still set; after it, httpd parses the leftover body first.
        // shutdown() alone is not enough: lwIP still hands out the data it had
        // queued, and httpd ran a refused upload's body as requests. It is what
        // wakes httpd's select() when nothing is queued.
        if (r != ESP_OK)
        {
            WebDav::body_capture_end_input(job.req);
            shutdown(fd, SHUT_RD);
        }
        httpd_req_async_handler_complete(job.req);

        xSemaphoreTake(s_dav_mu, portMAX_DELAY);
        s_dav_busy = false;
        s_dav_ending = false;
        xSemaphoreGive(s_dav_mu);
    }
}

// flag is one of the worker's, guarded by s_dav_mu
static void dav_wait_while(const bool &flag)
{
    for (;;)
    {
        xSemaphoreTake(s_dav_mu, portMAX_DELAY);
        bool isSet = flag;
        xSemaphoreGive(s_dav_mu);
        if (!isSet)
            return;
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

// True when the request was handed to the worker; false means serve it here.
static bool dav_offload(httpd_req_t *req, bool get)
{
    if (!s_dav_jobs || !s_dav_mu)
    {
        // Both or neither: a queue without its mutex would be taken as ready
        // on the next call and the null mutex dereferenced.
        if (!s_dav_jobs)
            s_dav_jobs = xQueueCreate(DAV_QUEUE_LEN, sizeof(DavJob));
        if (!s_dav_mu)
            s_dav_mu = xSemaphoreCreateMutex();
        if (!s_dav_jobs || !s_dav_mu)
            return false;
    }
    // The worker gives a connection back just before it is idle again, so the
    // client's next transfer can get here first.
    dav_wait_while(s_dav_ending);
    xSemaphoreTake(s_dav_mu, portMAX_DELAY);
    bool ok = !s_dav_stopping;
    bool created = false;
    if (ok)
    {
        size_t freeInt = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        size_t largestInt = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        if (freeInt < DAV_WORKER_MIN_FREE || largestInt < DAV_WORKER_MIN_LARGEST)
        {
            Debug_printv("webdav_io: heap tight (free %u, largest %u), serving inline",
                         (unsigned)freeInt, (unsigned)largestInt);
            ok = false;
        }
        else if (!s_dav_worker)
        {
            if (xTaskCreatePinnedToCore(dav_worker, "webdav_io", DAV_WORKER_STACK, nullptr, 11, &s_dav_worker, 0) != pdPASS)
            {
                s_dav_worker = nullptr;
                Debug_printv("webdav_io: no task (free %u, largest %u)",
                             (unsigned)freeInt, (unsigned)largestInt);
                ok = false;
            }
            else
                created = true;
        }
    }
    // Only an IDLE worker takes a job. A transfer queued behind a running
    // one would send nothing until that one ended - a 20 MB transfer is
    // ~100 s, longer than client timeouts - so a second big transfer runs
    // here instead, at the cost of holding up listings while it does.
    // Checked BEFORE begin(): once begin() succeeds the original request can
    // no longer read its body, so falling back is impossible.
    httpd_req_t *copy = nullptr;
    if (ok && (s_dav_busy || uxQueueMessagesWaiting(s_dav_jobs) != 0 ||
               httpd_req_async_handler_begin(req, &copy) != ESP_OK))
        ok = false;
    if (ok)
    {
        DavJob job{copy, get};
        // Busy from now on, not from when the worker dequeues it: in between
        // the queue is empty and a second job would be queued behind this one.
        s_dav_busy = true;
        s_dav_path = s_dav_server->uriToPath(req->uri);
        s_dav_writes = !get;
        xQueueSend(s_dav_jobs, &job, 0);   // cannot fail: queue empty, checked under s_dav_mu
    }
    else if (created)
    {
        // Do not leave a fresh 8 KB worker idle for 30 s after a failed begin()
        // or busy-queue race; the inline fallback needs that DRAM. Yield so the
        // idle task can reclaim the deleted task's stack before serve_get().
        vTaskDelete(s_dav_worker);
        s_dav_worker = nullptr;
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    xSemaphoreGive(s_dav_mu);
    return ok;
}

// Call before httpd_stop(): httpd_stop() frees every session and the server
// state without waiting for async requests, so a transfer still running on the
// worker would use freed memory or a recycled socket. Ends the running job (its
// socket is shut down, so recv/send fail at once), lets queued ones complete
// without serving them, and waits for the worker to be idle.
void webdav_shutdown()
{
    if (!s_dav_jobs || !s_dav_mu)
        return;
    xSemaphoreTake(s_dav_mu, portMAX_DELAY);
    s_dav_stopping = true;
    int fd = s_dav_current_fd;
    xSemaphoreGive(s_dav_mu);
    if (fd >= 0)
        shutdown(fd, SHUT_RDWR);
    for (int waited = 0; waited < 10000; waited += 10)
    {
        xSemaphoreTake(s_dav_mu, portMAX_DELAY);
        bool idle = !s_dav_busy && uxQueueMessagesWaiting(s_dav_jobs) == 0;
        xSemaphoreGive(s_dav_mu);
        if (idle)
            return;
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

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

static bool get_is_big(httpd_req_t *req)
{
    if (!s_dav_server)
        return false;
    std::string path = s_dav_server->uriToPath(req->uri);
    struct stat st;
    return !path.empty() && stat(path.c_str(), &st) == 0 && (size_t)st.st_size > DAV_ASYNC_MIN;
}

// FatFs is built without file locking (CONFIG_FATFS_FS_LOCK=0), so nothing else
// keeps this task from deleting or rewriting the file the worker has open.
static void wait_for_file_in_use(httpd_req_t *httpd_req)
{
    if (!s_dav_mu)
        return;
    xSemaphoreTake(s_dav_mu, portMAX_DELAY);
    bool busy = s_dav_busy;
    std::string inUse = s_dav_path;
    bool beingWritten = s_dav_writes;
    xSemaphoreGive(s_dav_mu);

    WebDav::Request req(httpd_req);
    if (!busy || !s_dav_server->interferes(req, httpd_req->method, inUse, beingWritten))
        return;
    // Only this task hands the worker its transfers, so no other one starts meanwhile
    dav_wait_while(s_dav_busy);
}

esp_err_t webdav_get(httpd_req_t *httpd_req)
{
    wait_for_file_in_use(httpd_req);
    if (get_is_big(httpd_req) && dav_offload(httpd_req, true))
        return ESP_OK;
    return serve_get(httpd_req);
}

esp_err_t webdav_handler(httpd_req_t *httpd_req)
{
    wait_for_file_in_use(httpd_req);
    if (httpd_req->method == HTTP_PUT && put_is_big(httpd_req) && dav_offload(httpd_req, false))
        return ESP_OK;
    return serve_dav(httpd_req);
}

void webdav_register(httpd_handle_t server, const char *root_uri, const char *root_path)
{
    WebDav::Server *webDavServer = new WebDav::Server(root_uri, root_path);
    s_dav_server = webDavServer;
    if (s_dav_mu)
    {
        xSemaphoreTake(s_dav_mu, portMAX_DELAY);
        s_dav_stopping = false;   // a new server instance accepts offloads again
        xSemaphoreGive(s_dav_mu);
    }

    static std::string dav_uri_pattern;
    if (strlen(root_uri) > 1)
        dav_uri_pattern = std::string(root_uri) + "/*";
    else
        dav_uri_pattern = "/*";

    httpd_uri_t uri_dav = {
        .uri = dav_uri_pattern.c_str(),
        .method = http_method(0),
        .handler = webdav_handler,
        .user_ctx = webDavServer,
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
}

#endif // MIN_CONFIG
