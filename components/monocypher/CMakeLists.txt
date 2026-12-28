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

idf_component_register(SRCS "monocypher.c" "monocypher-ed25519.c"
                       INCLUDE_DIRS ".")

# Size: build the vendored library for size. The firmware sdkconfig selects
# CONFIG_COMPILER_OPTIMIZATION_DEBUG, so debug and release builds compile
# monocypher with -Og; -Os overrides it per target (see compile_commands.json).
target_compile_options(${COMPONENT_LIB} PRIVATE -Os)
