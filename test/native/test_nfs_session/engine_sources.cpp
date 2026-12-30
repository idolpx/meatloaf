// The NFS file system under test, #include'd because PlatformIO's LDF is off
// for this env (see test_disk_write/engine_sources.cpp).
#include "../../../lib/utils/punycode.cpp"
#undef min
#include "../../../lib/utils/U8Char.cpp"
#include "../../../lib/utils/string_utils.cpp"
#include "../../../lib/utils/peoples_url_parser.cpp"
#define NATIVE_STUBS_REAL_UTILS 1
#include "../../../lib/utils/utils.cpp"
#include "../test_disk_write/native_stubs.cpp"
#include "../../../lib/meatloaf/meat_session.cpp"

#include "mdns_stub.h"
#include <sys/statvfs.h>
#include "../../../lib/meatloaf/network/nfs.cpp"

// As in meatloaf.cpp, which needs every other file system
MFile::MFile(std::string path)
{
    resetURL(path, true);
}
std::string MFile::buildRequestUrl() const
{
    return url;
}
std::shared_ptr<MStream> MFile::openStreamWithCache(
    const std::string &openUrl, std::ios_base::openmode mode,
    const std::function<std::shared_ptr<MStream>(const std::string &, std::ios_base::openmode)> &opener,
    const CacheOptions *)
{
    return opener(openUrl, mode);
}
