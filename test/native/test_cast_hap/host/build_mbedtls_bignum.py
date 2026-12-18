# Meatloaf - A Commodore 64/128 multi-device emulator
# https://github.com/idolpx/meatloaf
# Copyright(C) 2026 James Johnston
#
# Meatloaf is free software : you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# Meatloaf is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with Meatloaf. If not, see <http://www.gnu.org/licenses/>.

# Builds the few mbedTLS 3.6 sources the SRP client needs (mbedtls_mpi) for the
# NATIVE test host, from the ESP-IDF framework package, with mbedTLS's stock
# host configuration (no ESP32 hardware acceleration). Modelled on
# test/native/test_archive_extract/host/build_libarchive.py.
#
# Wired in from [env:native] extra_scripts. The C++ include path
# ($PROJECT_PACKAGES_DIR/.../mbedtls/include) is in [env:native] build_flags,
# since a CPPPATH appended here never reaches the test translation units.
import os

Import("env")  # noqa: F821  (injected by SCons/PlatformIO)

MBEDTLS = os.path.join(env.subst("$PROJECT_PACKAGES_DIR"), "framework-espidf",
                       "components", "mbedtls", "mbedtls")
LIB = os.path.join(MBEDTLS, "library")
SOURCES = ("bignum.c", "bignum_core.c", "constant_time.c", "platform_util.c")

if os.path.isdir(LIB):
    c_env = env.Clone()
    c_env.Append(CPPPATH=[os.path.join(MBEDTLS, "include"), LIB],
                 CFLAGS=["-w"])
    objs = [c_env.Object(os.path.join("$BUILD_DIR", "mbedtls_host", os.path.splitext(s)[0]),
                         os.path.join(LIB, s)) for s in SOURCES]
    lib = env.StaticLibrary(os.path.join("$BUILD_DIR", "mbedtls_host", "mbedtls_host"), objs)
    env.Prepend(LIBS=[lib])
