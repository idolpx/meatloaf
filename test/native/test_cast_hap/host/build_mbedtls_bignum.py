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
# Wired in from [env:native] extra_scripts as a "pre:" script, so the include path it
# adds to BUILD_FLAGS reaches the test translation units. Only test_cast_hap gets it.
import os
import sys

Import("env")  # noqa: F821  (injected by SCons/PlatformIO)

TEST_NAME = os.path.basename(env.subst("$PIOTEST_RUNNING_NAME").replace("\\", "/"))
if TEST_NAME in ("test_cast_hap", "test_cast"):
    MBEDTLS = os.path.join(env.subst("$PROJECT_PACKAGES_DIR"), "framework-espidf",
                           "components", "mbedtls", "mbedtls")
    LIB = os.path.join(MBEDTLS, "library")
    INC = os.path.join(MBEDTLS, "include")
    SOURCES = ("bignum.c", "bignum_core.c", "constant_time.c", "platform_util.c")
    if not os.path.isdir(LIB):
        sys.stderr.write("test_cast_hap needs the ESP-IDF framework package for mbedTLS: %s is "
                         "missing. Build any ESP32 board once to install it.\n" % LIB)
        env.Exit(1)
    env.Append(CPPPATH=[INC])
    if TEST_NAME == "test_cast_hap":
        c_env = env.Clone()
        c_env.Append(CPPPATH=[INC, LIB], CFLAGS=["-w"])
        objs = [c_env.Object(os.path.join("$BUILD_DIR", "mbedtls_host", os.path.splitext(s)[0]),
                             os.path.join(LIB, s)) for s in SOURCES]
        lib = env.StaticLibrary(os.path.join("$BUILD_DIR", "mbedtls_host", "mbedtls_host"), objs)
        env.Prepend(LIBS=[lib])
