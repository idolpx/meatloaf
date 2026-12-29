// Meatloaf - A Commodore 64/128 multi-device emulator
// https://github.com/idolpx/meatloaf
// Copyright(C) 2026 James Johnston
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

// Host stub: only what lib/tcpip/fnTcpClientSecure.cpp uses (test_n_protocols has
// the functions) and lib/ftp/fnFTP.cpp (test_ftps_client has them).
#ifndef TEST_N_HTTP_ESP_TLS_H
#define TEST_N_HTTP_ESP_TLS_H

#include <sys/types.h>

#include "esp_err.h"

#define ESP_TLS_ERR_SSL_WANT_READ -0x6900
#define ESP_TLS_ERR_SSL_WANT_WRITE -0x6880

typedef struct esp_tls esp_tls_t;
typedef struct
{
    esp_err_t (*crt_bundle_attach)(void *conf);
    bool skip_common_name;
    int timeout_ms;
} esp_tls_cfg_t;

esp_tls_t *esp_tls_init();
int esp_tls_conn_new_sync(const char *hostname, int hostlen, int port, const esp_tls_cfg_t *cfg, esp_tls_t *tls);
esp_err_t esp_tls_get_conn_sockfd(esp_tls_t *tls, int *sockfd);
ssize_t esp_tls_conn_read(esp_tls_t *tls, void *data, size_t datalen);
ssize_t esp_tls_conn_write(esp_tls_t *tls, const void *data, size_t datalen);
int esp_tls_conn_destroy(esp_tls_t *tls);

// For lib/ftp/fnFTP.cpp
typedef enum
{
    ESP_TLS_CONNECTING,
} esp_tls_conn_state_t;

esp_err_t esp_tls_set_conn_sockfd(esp_tls_t *tls, int sockfd);
esp_err_t esp_tls_set_conn_state(esp_tls_t *tls, esp_tls_conn_state_t state);
ssize_t esp_tls_get_bytes_avail(esp_tls_t *tls);
void *esp_tls_get_ssl_context(esp_tls_t *tls);
#endif
