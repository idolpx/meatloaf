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

#include "volume_factory.h"

static VolumeFactory g_sd = nullptr;
static VolumeFactory g_usb = nullptr;

void set_sd_volume_factory(VolumeFactory factory) { g_sd = factory; }
void set_usb_volume_factory(VolumeFactory factory) { g_usb = factory; }
VolumeFactory sd_volume_factory() { return g_sd; }
VolumeFactory usb_volume_factory() { return g_usb; }