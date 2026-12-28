// Pulls in the unit under test by #include-ing the real .cpp by relative path
// (see test/native/test_console_dos/engine_sources.cpp for why). dav_util.cpp
// depends on nothing but the C++ standard library.
#include "../../../lib/utils/private_files.cpp"
#include "../../../lib/www/webdav/dav_util.cpp"
