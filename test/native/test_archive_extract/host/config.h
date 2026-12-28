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

/*
 * libarchive config for the NATIVE test host.
 *
 * libarchive's archive_platform.h does #include "config.h", so putting this
 * directory first on the include path swaps in this file. It defers to the
 * real ESP32 config so the two builds agree on everything that matters to the
 * code under test (which formats and filters are registered, and how they
 * bid), then switches off only the pieces the host cannot provide.
 *
 * Each #undef below removes a dependency this repo vendors for the ESP32 but
 * that isn't built for the host. libarchive compiles a documented
 * "unsupported" fallback for each - the same code an upstream build without
 * that library produces - so the archive/filter set stays honest rather than
 * being faked. None of them affect ZIP/TAR/raw bidding, which is what these
 * tests exercise.
 */
#include "../../../../components/libarchive/config.h"

/* The ESP32 config #defines intmax_t/uintmax_t to int64_t/uint64_t (a FreeBSD 4
 * workaround left unconditional). Every host libc has the real typedefs, and on
 * macOS they are a different type from int64_t, so the macro turns the SDK's
 * own typedef into a conflicting redefinition. */
#undef intmax_t
#undef uintmax_t

/* mingw's struct stat has st_atime, not the st_atim/st_atimespec timespec
 * members newlib exposes. */
#undef HAVE_STRUCT_STAT_ST_ATIM
#undef HAVE_STRUCT_STAT_ST_MTIM
#undef HAVE_STRUCT_STAT_ST_CTIM
#undef HAVE_STRUCT_STAT_ST_BIRTHTIM
#undef HAVE_STRUCT_STAT_ST_BIRTHTIME
#undef HAVE_STRUCT_STAT_ST_MTIMESPEC
#undef HAVE_STRUCT_STAT_ST_MTIM_TV_NSEC
#undef HAVE_STRUCT_STAT_ST_MTIMESPEC_TV_NSEC

/* Vendored for the firmware, not built for the host. */
#undef HAVE_LZMA_H   /* components/liblzma  */
#undef HAVE_ZSTD_H   /* components/zstd     */
#undef HAVE_EXPAT_H  /* components/expat    */

/* mingw has no fork/exec; the filters that shell out to external
 * lrzip/lzop/grzip binaries use filter_fork_windows.c there. A POSIX host
 * (Linux, macOS) keeps them and builds filter_fork_posix.c, which supplies
 * __archive_create_child for the program filter - the tests never call it. */
#ifdef _WIN32
#undef HAVE_FORK
#undef HAVE_VFORK
#endif
