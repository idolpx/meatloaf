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
Links the timed IEC code as an overlay (lib/bus/iec/iec_overlay.ld), and stores
the images in flash after the link (tools/iec_image_store.py).

Only for the ESP32 and the ESP32-S3; the other chips keep the code resident.
Wired in from [esp32_base] in platformio.ini as a post extra_script: as a pre
script its link flags come too late in the command line.
"""

Import("env")  # noqa: F821  (injected by SCons/PlatformIO)

import os
import shutil
import subprocess

PROJECT_DIR = env.subst("$PROJECT_DIR")
LINKER_SCRIPT = os.path.join(PROJECT_DIR, "lib", "bus", "iec", "iec_overlay.ld")
STORE = os.path.join(PROJECT_DIR, "tools", "iec_image_store.py")
ELF = "$BUILD_DIR/${PROGNAME}.elf"


def store_images(target, source, env):  # noqa: ARG001
    elf = str(target[0])
    # The stored images have no code left in the ELF; this copy is for disassembly
    shutil.copy(elf, elf + ".pre")
    return subprocess.call([env.subst("$PYTHONEXE"), STORE, elf, "iec_image_store", "4096",
                            ".iec_img.std", ".iec_img.jiffy", ".iec_img.host",
                            ".iec_img.fast"])


if env.BoardConfig().get("build.mcu") in ("esp32", "esp32s3"):
    env.Prepend(LINKFLAGS=["-T", LINKER_SCRIPT])
    env.Depends(ELF, [LINKER_SCRIPT, STORE])
    env.AddPostAction(ELF, store_images)
