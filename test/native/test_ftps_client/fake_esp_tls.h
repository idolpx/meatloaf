// What fake_esp_tls.cpp sends in place of TLS. Nothing is encrypted: the
// handshake is a line each way and the TLS close is a line, which the test
// server can check for.
#pragma once

#define FAKE_TLS_HELLO "hello\r\n"
#define FAKE_TLS_CLOSE "close notify\r\n"
