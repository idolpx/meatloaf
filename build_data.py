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

# Build the data folder for the filesystem image, 
# and set PROJECT_DATA_DIR to the correct path for the build

import sys, os, configparser, json, shutil, re, subprocess, pprint
from os.path import join
from datetime import datetime
from zipfile import ZipFile

Import("env")

# print(pprint.pformat(env.Dictionary()))
# exit(0)

#platform = env.PioPlatform()
config = env.GetProjectConfig()
board = env['BOARD']

print("Build data for filesystem image")

environment_name = env['PIOENV']
build_platform = config.get("meatloaf", "build_platform")

# Get flash size from {board}.json
flasher = json.load(open(env.subst("boards/" + board + ".json")))
flash_size = flasher["upload"]["flash_size"].replace("MB", "m")
data_flash_size = env.GetProjectOption("custom_data_flash_size", flash_size).strip()

print(f"Building data for environment: {environment_name} [{build_platform}][{board}][{flash_size}] from {data_flash_size} data")

# Set data_dir for building the filesystem image
# print(f"PROJECT_DATA_DIR before: {env['PROJECT_DATA_DIR']}")
env["PROJECT_DATA_DIR"] = join(env["PROJECT_DIR"],"data", build_platform+"."+data_flash_size)
# print(f"PROJECT_DATA_DIR after: {env['PROJECT_DATA_DIR']}")
