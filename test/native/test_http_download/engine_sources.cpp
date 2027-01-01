// The HTTP file system, #include'd because PlatformIO's LDF is off for this env
// (see test_disk_write/engine_sources.cpp).
#include "../../../lib/utils/punycode.cpp"
#undef min
#include "../../../lib/utils/U8Char.cpp"
#include "../../../lib/utils/string_utils.cpp"
#include "../../../lib/utils/peoples_url_parser.cpp"
#define NATIVE_STUBS_REAL_UTILS 1
#include "../../../lib/utils/utils.cpp"
#include "../../../lib/compat/compat_gettimeofday.c"
#include "../../../lib/meatloaf/meat_media.cpp"
#include "../../../lib/meatloaf/media/disk/d64.cpp"
#include "../../../lib/meatloaf/media/file/rel.cpp"
#include "../../../lib/meatloaf/meat_session.cpp"
#include "../test_disk_write/native_stubs.cpp"

#include "http_download.h"
#include "../../../lib/meatloaf/network/http.cpp"

// Nothing here opens a stream through an MFile, or uses TLS
std::string MFile::buildRequestUrl() const { return url; }
std::shared_ptr<MStream> MFile::openStreamWithCache(
    const std::string &, std::ios_base::openmode,
    const std::function<std::shared_ptr<MStream>(const std::string &, std::ios_base::openmode)> &,
    const CacheOptions *)
{
    return nullptr;
}
esp_err_t esp_crt_bundle_attach(void *) { return ESP_OK; }
