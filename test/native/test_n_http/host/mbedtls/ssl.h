// Host stub: only what lib/ftp/fnFTP.cpp uses. test_ftps_client has the function.
#pragma once

struct mbedtls_ssl_context;

int mbedtls_ssl_close_notify(mbedtls_ssl_context *ssl);
