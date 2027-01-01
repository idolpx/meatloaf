// The real AFP file system, lib/afp, session broker and URL parser, plus what
// they need from the rest of the library. meatloaf.cpp is not built here, so the
// few functions of MFile and MFileSystem used here are defined below.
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
#include "../../../lib/meatloaf/network/afp.cpp"
#include "../../../lib/afp/AFPClient.cpp"
#include "../../../lib/afp/AFPFile.cpp"
#include "../../../lib/afp/AFPPath.cpp"
#include "../../../lib/afp/AFPSession.cpp"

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
MFileSystem::MFileSystem(const char *name) : symbol(name) {}
MFileSystem::~MFileSystem() {}
