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

// The cipher under test. It lives under components/ rather than lib/, so it is
// #include'd here for the same reason the other native suites include their
// engine sources: PlatformIO's LDF does not reach outside lib/ for this env.
//
// cast5.c is C89 plus GNU statement expressions; g++ accepts both.
#include "../../../components/afpfs-ng/esp32/cast5.c"
