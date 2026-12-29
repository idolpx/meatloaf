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

#include "body_capture.h"

#include <cctype>
#include <cstdlib>
#include <strings.h>
#include <cstring>
#include <esp_heap_caps.h>

#include "../../include/debug.h"

// Exported by esp_http_server but not in its public header: httpd_recv() is in
// no header, the other two are in the private esp_httpd_priv.h. Wrapping
// httpd_default_recv() (rather than calling recv() directly) keeps the
// component's timeout and control-socket semantics intact.
extern "C" int httpd_default_recv(httpd_handle_t hd, int sockfd, char *buf, size_t buf_len, int flags);
extern "C" int httpd_recv(httpd_req_t *r, char *buf, size_t buf_len);
extern "C" int httpd_default_send(httpd_handle_t hd, int sockfd, const char *buf, size_t buf_len, int flags);

namespace WebDav
{
    namespace
    {
        struct BodyCapture
        {
            char  *buf;
            size_t cap;
            size_t len;
            bool   overflow;       // grew past cap: buffer no longer complete
            bool   reset_pending;  // clear on the next byte (new request)
            bool   expect_checked; // header block of this request inspected
            bool   continue_sent;  // "100 Continue" already sent for it
            bool   dropping;       // reads end here instead of at the socket
        };

        // esp_http_server calls the URI handler only after it has parsed the
        // FIRST BODY BYTE (cb_on_body sets PARSING_COMPLETE), so a handler can
        // never answer "Expect: 100-continue" in time: the client waits out
        // its own expect timeout (1 s for curl) before sending the body. The
        // recv override sees the raw header block, so answer it here.
        void maybe_send_continue(httpd_handle_t hd, int sockfd, BodyCapture *cap)
        {
            if (cap->expect_checked || cap->overflow)
                return;
            const char *b = cap->buf;
            size_t end = 0;
            for (size_t i = 3; i < cap->len; ++i)
                if (b[i - 3] == '\r' && b[i - 2] == '\n' && b[i - 1] == '\r' && b[i] == '\n')
                {
                    end = i + 1;
                    break;
                }
            if (end == 0)
                return;                 // header block not complete yet
            cap->expect_checked = true;
            static const char key[] = "\r\nexpect:";
            const size_t klen = sizeof(key) - 1;
            for (size_t i = 0; i + klen <= end; ++i)
            {
                size_t k = 0;
                while (k < klen && tolower((unsigned char)b[i + k]) == key[k])
                    ++k;
                if (k != klen)
                    continue;
                size_t v = i + klen;
                while (v < end && (b[v] == ' ' || b[v] == '\t'))
                    ++v;
                if (v + 12 <= end && strncasecmp(b + v, "100-continue", 12) == 0)
                {
                    static const char resp[] = "HTTP/1.1 100 Continue\r\n\r\n";
                    if (httpd_default_send(hd, sockfd, resp, sizeof(resp) - 1, 0) == (int)(sizeof(resp) - 1))
                        cap->continue_sent = true;
                }
                return;
            }
        }

        void *cap_malloc(size_t n)
        {
            void *p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
            return p ? p : malloc(n);   // fall back to internal RAM
        }

        void body_capture_free(void *ctx)
        {
            BodyCapture *cap = (BodyCapture *)ctx;
            if (!cap)
                return;
            free(cap->buf);
            free(cap);
        }

        // Session recv override: read as the stock server would, then tee the
        // bytes into the capture buffer.
        int body_capture_recv(httpd_handle_t hd, int sockfd, char *buf, size_t buf_len, int flags)
        {
            BodyCapture *cap = (BodyCapture *)httpd_sess_get_transport_ctx(hd, sockfd);
            if (cap && cap->dropping)
                return 0;
            int r = httpd_default_recv(hd, sockfd, buf, buf_len, flags);
            if (cap && r > 0)
            {
                if (cap->reset_pending)
                {
                    cap->len = 0;
                    cap->overflow = false;
                    cap->reset_pending = false;
                    cap->expect_checked = false;
                    cap->continue_sent = false;
                }
                if (!cap->overflow)
                {
                    if (cap->len + (size_t)r <= cap->cap)
                    {
                        memcpy(cap->buf + cap->len, buf, (size_t)r);
                        cap->len += (size_t)r;
                    }
                    else
                    {
                        cap->overflow = true;
                    }
                }
                maybe_send_continue(hd, sockfd, cap);
            }
            return r;
        }

        // Session recv override of a connection whose input is over.
        int ended_recv(httpd_handle_t, int, char *, size_t, int)
        {
            return 0;
        }
    } // namespace

    void body_capture_install(httpd_handle_t hd, int sockfd)
    {
        BodyCapture *cap = (BodyCapture *)cap_malloc(sizeof(BodyCapture));
        if (!cap)
            return;
        cap->buf = (char *)cap_malloc(BODY_CAPTURE_CAP);
        if (!cap->buf)
        {
            free(cap);
            return;
        }
        cap->cap = BODY_CAPTURE_CAP;
        cap->len = 0;
        cap->overflow = false;
        cap->reset_pending = false;
        cap->expect_checked = false;
        cap->continue_sent = false;
        cap->dropping = false;

        httpd_sess_set_transport_ctx(hd, sockfd, cap, body_capture_free);
        httpd_sess_set_recv_override(hd, sockfd, body_capture_recv);
    }

    void body_capture_reset(httpd_req_t *req)
    {
        if (!req)
            return;
        BodyCapture *cap = (BodyCapture *)httpd_sess_get_transport_ctx(req->handle,
                                                                       httpd_req_to_sockfd(req));
        if (cap)
            cap->reset_pending = true;
    }

    bool body_capture_continue_sent(httpd_req_t *req)
    {
        if (!req)
            return false;
        BodyCapture *cap = (BodyCapture *)httpd_sess_get_transport_ctx(req->handle,
                                                                       httpd_req_to_sockfd(req));
        return cap && cap->continue_sent;
    }

    void body_capture_end_input(httpd_req_t *req)
    {
        if (!req)
            return;
        httpd_sess_set_recv_override(req->handle, httpd_req_to_sockfd(req), ended_recv);
        // The server serves the bytes it read ahead before it calls the
        // override, and one short request fits in them.
        char drop[32];
        while (httpd_recv(req, drop, sizeof(drop)) > 0)
            ;
    }

    bool body_capture_get(httpd_req_t *req, const char **body, size_t *body_len)
    {
        if (!req)
            return false;
        BodyCapture *cap = (BodyCapture *)httpd_sess_get_transport_ctx(req->handle,
                                                                       httpd_req_to_sockfd(req));
        if (!cap || cap->overflow)
            return false;

        // Locate the CRLFCRLF that ends the headers; the body follows it.
        for (size_t i = 3; i < cap->len; ++i)
        {
            if (cap->buf[i - 3] == '\r' && cap->buf[i - 2] == '\n' &&
                cap->buf[i - 1] == '\r' && cap->buf[i] == '\n')
            {
                *body = cap->buf + i + 1;
                *body_len = cap->len - (i + 1);
                return true;
            }
        }
        return false;
    }

    void body_capture_drop_read_ahead(httpd_req_t *req)
    {
        if (!req)
            return;
        BodyCapture *cap = (BodyCapture *)httpd_sess_get_transport_ctx(req->handle,
                                                                       httpd_req_to_sockfd(req));
        if (!cap)
            return;
        // httpd_recv() serves the bytes read ahead first, then calls the
        // session's recv override
        char drop[32];
        cap->dropping = true;
        while (httpd_recv(req, drop, sizeof(drop)) > 0)
            ;
        cap->dropping = false;
    }
} // namespace WebDav
