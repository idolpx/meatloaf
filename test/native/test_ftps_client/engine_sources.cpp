// The FTP client under test, #include'd because PlatformIO's LDF is off for
// this env (see test_disk_write/engine_sources.cpp).
#include "../../../lib/utils/punycode.cpp"
#undef min
#include "../../../lib/utils/U8Char.cpp"
#include "../../../lib/utils/string_utils.cpp"
#include "../../../lib/utils/peoples_url_parser.cpp"
#define NATIVE_STUBS_REAL_UTILS 1
#include "../../../lib/utils/utils.cpp"
#include "../test_disk_write/native_stubs.cpp"

extern "C" {
#include "../../../lib/compat/compat_inet.c"
}
#include "../../../lib/tcpip/fnDNS.cpp"
#include "../../../lib/tcpip/fnTcpClient.cpp"
#include "../../../lib/tcpip/fnTcpServer.cpp"

// The TLS half of the client is only compiled for the ESP32. The other headers
// have been read by now, so ESP_PLATFORM only reaches fnFTP.cpp.
#include "../../../lib/ftp/fnFTP.h"
#undef FTP_TIMEOUT
#define FTP_TIMEOUT 2000 // the test of a silent server waits this long
#define ESP_PLATFORM 1
#include "../../../lib/ftp/fnFTP.cpp"
#undef ESP_PLATFORM
