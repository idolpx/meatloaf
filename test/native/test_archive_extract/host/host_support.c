// Meatloaf - A Commodore 64/128 multi-device emulator
// https://github.com/idolpx/meatloaf
// Copyright(C) 2020 James Johnston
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

/* Host-only support for the native archive harness. */
/* mingw only: PlatformIO's test builder compiles every source in the test
 * folder, so this must compile to nothing where localtime_r/gmtime_r exist. */
#ifdef _WIN32
#include <time.h>
struct tm *localtime_r(const time_t *t, struct tm *out) { localtime_s(out, t); return out; }
struct tm *gmtime_r(const time_t *t, struct tm *out) { gmtime_s(out, t); return out; }
#endif
