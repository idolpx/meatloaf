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

// The TNFS client and its sockets, #include'd because PlatformIO's LDF is off
// for this env (see test_disk_write/engine_sources.cpp).
//
// Fortified headers send recvfrom() to __recvfrom_chk(), past the counter in
// test_tnfs_wait.cpp.
#undef _FORTIFY_SOURCE
#include "../../../lib/utils/cbuf.cpp"
#include "../../../lib/tcpip/fnDNS.cpp"
#include "../../../lib/tcpip/fnTcpClient.cpp"
#include "../../../lib/tcpip/fnUDP.cpp"
extern "C" {
#include "../../../lib/compat/compat_inet.c"
}
#include "../../../lib/TNFSlib/tnfslibMountInfo.cpp"
#include "../../../lib/TNFSlib/tnfslib.cpp"
