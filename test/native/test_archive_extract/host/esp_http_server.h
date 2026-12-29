// Host stub: the few esp_http_server names lib/www/webdav/body_capture.cpp uses.
// The test that compiles it provides the functions.
#ifndef ML_STUB_ESP_HTTP_SERVER_H
#define ML_STUB_ESP_HTTP_SERVER_H

#include <stddef.h>
#include "esp_err.h"

typedef void *httpd_handle_t;
typedef struct httpd_req { httpd_handle_t handle; } httpd_req_t;
typedef int (*httpd_recv_func_t)(httpd_handle_t hd, int sockfd, char *buf, size_t buf_len, int flags);
typedef void (*httpd_free_ctx_fn_t)(void *ctx);

int httpd_req_to_sockfd(httpd_req_t *r);
void *httpd_sess_get_transport_ctx(httpd_handle_t hd, int sockfd);
void httpd_sess_set_transport_ctx(httpd_handle_t hd, int sockfd, void *ctx, httpd_free_ctx_fn_t free_fn);
esp_err_t httpd_sess_set_recv_override(httpd_handle_t hd, int sockfd, httpd_recv_func_t recv_func);

#endif
