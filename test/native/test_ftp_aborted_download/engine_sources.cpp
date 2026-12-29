// Meatloaf - A Commodore 64/128 multi-device emulator
// https://github.com/idolpx/meatloaf
// Copyright(C) 2026 James Johnston
//
// Meatloaf is free software : you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// Meatloaf is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with Meatloaf. If not, see <http://www.gnu.org/licenses/>.

// The FTP client and file system under test, #include'd because PlatformIO's
// LDF is off for this env (see test_disk_write/engine_sources.cpp). FileCache
// is replaced in test_ftp_aborted_download.cpp.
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
#include "../../../lib/ftp/fnFTP.h"
#undef FTP_TIMEOUT
#define FTP_TIMEOUT 3000 // the tests of a server that stalls wait this long
#include "../../../lib/ftp/fnFTP.cpp"
#include "../../../lib/FileSystem/fnFS.cpp"
#include "../../../lib/FileSystem/fnFile.cpp"
#include "../../../lib/FileSystem/fnDirCache.cpp"
#include "../../../lib/FileSystem/fnFileFTP.cpp"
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
