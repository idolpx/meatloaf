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

"""
Force-include include/os_optimize.h for the selected source directories
(config-ml, cast, media and IEC device sources, plus lib/vdrive, lib/console,
lib/meatloaf/network and lib/www), so their translation units use -Os even
when the app build type selects -Og.

The ESP-IDF framework compiles lib/ sources through the CMake target __idf_src
instead of PlatformIO's SCons library path, so a build middleware does not see
them. This pre script adds an SCons command-variable hook to both compiler
commands; the hook returns the force-include flags only when the source path is
under the selected directories.

Vendored lib/meatloaf/media/disk/gcr and everything outside the selected
directories are left unchanged. Wired in from [esp32_base] in platformio.ini
as a pre extra_script.
"""

Import("env")  # noqa: F821  (injected by SCons/PlatformIO)

import os

PROJECT_DIR = env.subst("$PROJECT_DIR")
HEADER = os.path.join(PROJECT_DIR, "include", "os_optimize.h").replace("\\", "/")

SELECTED = (
    os.path.join(PROJECT_DIR, "lib", "config-ml"),
    os.path.join(PROJECT_DIR, "lib", "device", "iec"),
    os.path.join(PROJECT_DIR, "lib", "meatloaf", "media"),
    os.path.join(PROJECT_DIR, "lib", "meatloaf", "service", "cast"),
    os.path.join(PROJECT_DIR, "lib", "meatloaf", "service", "cast.cpp"),
    os.path.join(PROJECT_DIR, "lib", "vdrive"),
    os.path.join(PROJECT_DIR, "lib", "console"),
    os.path.join(PROJECT_DIR, "lib", "meatloaf", "network"),
    os.path.join(PROJECT_DIR, "lib", "www"),
)
EXCLUDED = (
    os.path.join(PROJECT_DIR, "lib", "meatloaf", "media", "disk", "gcr"),
)


def _norm(path):
    return os.path.normcase(os.path.realpath(os.path.abspath(path)))


_NORM_SELECTED = tuple(_norm(p) for p in SELECTED)
_NORM_EXCLUDED = tuple(_norm(p) for p in EXCLUDED)


def _is_selected(path):
    path = _norm(path)
    for root in _NORM_EXCLUDED:
        if path == root or path.startswith(root + os.sep):
            return False
    for root in _NORM_SELECTED:
        if path == root or path.startswith(root + os.sep):
            return True
    return False


def os_optimize_flags(target, source, env, for_signature):  # noqa: ARG001
    if isinstance(source, str):
        nodes = [source]
    else:
        try:
            nodes = list(source)
        except TypeError:
            nodes = [source]
    for node in nodes:
        try:
            path = node.get_abspath()
        except AttributeError:
            path = str(node)
        if _is_selected(path):
            return ["-include", HEADER]
    return []


env.Replace(OS_OPTIMIZE_FLAGS=os_optimize_flags)
for _com in ("CCCOM", "CXXCOM"):
    _command = env.get(_com)
    if _command and "$SOURCES" in _command:
        env.Replace(**{_com: _command.replace("$SOURCES", "$OS_OPTIMIZE_FLAGS $SOURCES", 1)})
