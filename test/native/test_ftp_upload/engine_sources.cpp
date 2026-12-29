// The FTP client and file system under test, #include'd because PlatformIO's
// LDF is off for this env (see test_disk_write/engine_sources.cpp). FileCache
// is replaced in test_ftp_upload.cpp.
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
#include "../../../lib/ftp/fnFTP.cpp"
#include "../../../lib/FileSystem/fnFS.cpp"
#include "../../../lib/FileSystem/fnFile.cpp"
#include "../../../lib/FileSystem/fnDirCache.cpp"
#include "../../../lib/FileSystem/fnFileFTP.cpp"
#include <esp_heap_caps.h> // fnFileMem.cpp names it in a message
#include "../../../lib/FileSystem/fnFileMem.cpp"
#include "../../../lib/FileSystem/fnFsFTP.cpp"
#include "../../../lib/meatloaf/meat_session.cpp"
#include "../../../lib/meatloaf/network/ftp.cpp"

// Only FTPMFile needs these, and the tests never make one.
MFile::MFile(std::string) { abort(); }
std::string MFile::buildRequestUrl() const { abort(); }
std::shared_ptr<MStream> MFile::openStreamWithCache(
    const std::string &, std::ios_base::openmode,
    const std::function<std::shared_ptr<MStream>(const std::string &, std::ios_base::openmode)> &,
    const CacheOptions *)
{
    abort();
}
