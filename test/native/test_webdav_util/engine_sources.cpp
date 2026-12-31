// Pulls in the unit under test by #include-ing the real .cpp by relative path
// (see test/native/test_console_dos/engine_sources.cpp for why). dav_util.cpp
// depends on nothing but the C++ standard library; body_capture.cpp calls
// esp_http_server, which test_webdav_util.cpp fakes.

// private_files.cpp looks for its files at the root of the internal flash. A
// test points flashRoot at a scratch folder to stand in for it.
#include <string>
#include <sys/stat.h>
std::string flashRoot;
static int flashStat(const char *path, struct stat *st)
{
    std::string p = path;
    if (p.compare(0, 5, "/.sys") == 0)
        p = flashRoot + p;
    return stat(p.c_str(), st);
}
#define stat(path, st) flashStat(path, st)
#include "../../../lib/utils/private_files.cpp"
#undef stat
#include "../../../lib/www/webdav/dav_util.cpp"
#include "../../../lib/www/webdav/body_capture.cpp"
