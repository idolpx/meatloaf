#include <cerrno>
#include <cstring>
#include <sys/socket.h>
#include <unistd.h>

#include <esp_crt_bundle.h>
#include <esp_tls.h>
#include <mbedtls/ssl.h>

#include "fake_esp_tls.h"

struct esp_tls
{
    int fd = -1;
};

static ssize_t tls_result(ssize_t count)
{
    bool blocked = count < 0 && (errno == EAGAIN || errno == EWOULDBLOCK);
    return blocked ? ESP_TLS_ERR_SSL_WANT_READ : count;
}

esp_tls_t *esp_tls_init() { return new esp_tls_t(); }

esp_err_t esp_tls_set_conn_sockfd(esp_tls_t *tls, int fd)
{
    tls->fd = fd;
    return ESP_OK;
}

esp_err_t esp_tls_set_conn_state(esp_tls_t *, esp_tls_conn_state_t) { return ESP_OK; }

// Like the real one, this waits in recv() and leaves the socket as it is.
int esp_tls_conn_new_sync(const char *, int, int, const esp_tls_cfg_t *, esp_tls_t *tls)
{
    char reply[sizeof(FAKE_TLS_HELLO)] = {};
    if (send(tls->fd, FAKE_TLS_HELLO, strlen(FAKE_TLS_HELLO), MSG_NOSIGNAL) < 0)
        return -1;
    if (recv(tls->fd, reply, strlen(FAKE_TLS_HELLO), MSG_WAITALL) < 0)
        return -1;
    return strcmp(reply, FAKE_TLS_HELLO) == 0 ? 1 : -1;
}

int esp_tls_conn_destroy(esp_tls_t *tls)
{
    int result = close(tls->fd);
    delete tls;
    return result;
}

ssize_t esp_tls_get_bytes_avail(esp_tls_t *) { return 0; }

ssize_t esp_tls_conn_read(esp_tls_t *tls, void *buf, size_t len)
{
    return tls_result(recv(tls->fd, buf, len, 0));
}

ssize_t esp_tls_conn_write(esp_tls_t *tls, const void *buf, size_t len)
{
    return tls_result(send(tls->fd, buf, len, MSG_NOSIGNAL));
}

void *esp_tls_get_ssl_context(esp_tls_t *tls) { return tls; }

int mbedtls_ssl_close_notify(mbedtls_ssl_context *ssl)
{
    int fd = reinterpret_cast<esp_tls_t *>(ssl)->fd;
    return send(fd, FAKE_TLS_CLOSE, strlen(FAKE_TLS_CLOSE), MSG_NOSIGNAL) < 0 ? -1 : 0;
}

esp_err_t esp_crt_bundle_attach(void *) { return ESP_OK; }
