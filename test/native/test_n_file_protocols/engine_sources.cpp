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

// The N: file protocols and the N: device's command channel, #include'd because
// PlatformIO's LDF is off for this env (see test_disk_write/engine_sources.cpp).
// What they call to reach a server (libsmb2, tnfslib, fnFTP) is faked in
// test_n_file_protocols.cpp.
#include "../../../lib/utils/punycode.cpp"
#undef min
#include "../../../lib/utils/U8Char.cpp"
#include "../../../lib/utils/string_utils.cpp"
#include "../../../lib/utils/peoples_url_parser.cpp"
#define NATIVE_STUBS_REAL_UTILS 1
#include "../../../lib/utils/utils.cpp"
#include "../test_disk_write/native_stubs.cpp"

#include "../../../lib/utils/cbuf.cpp"
#include "../../../lib/tcpip/fnDNS.cpp"
#include "../../../lib/tcpip/fnTcpClient.cpp"
#include "../../../lib/tcpip/fnTcpServer.cpp"
extern "C" {
#include "../../../lib/compat/compat_inet.c"
}
#include "../../../lib/TNFSlib/tnfslibMountInfo.cpp"

#include "../../../lib/network-protocol/Protocol.cpp"
#include "../../../lib/network-protocol/FS.cpp"
#include "../../../lib/network-protocol/SMB.cpp"
#include "../../../lib/network-protocol/FTP.cpp"
#include "../../../lib/network-protocol/TNFS.cpp"

#include "../../../lib/FileSystem/fnFS.cpp"
#include "../../../lib/FileSystem/fnDirCache.cpp"
#include "../../../lib/FileSystem/fnFile.cpp"
#include "../../../lib/FileSystem/fnFileSMB.cpp"
#include "../../../lib/FileSystem/fnFsSMB.cpp"
