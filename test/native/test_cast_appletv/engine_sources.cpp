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

// Translation units for test_cast_appletv, included by relative path.
extern "C" {
#include "../../../components/monocypher/monocypher.c"
#include "../../../components/monocypher/monocypher-ed25519.c"
}
#include "../../../lib/meatloaf/service/cast/cast_hap_crypto.cpp"
#include "../../../lib/meatloaf/service/cast/cast_bplist.cpp"
#include "../../../lib/meatloaf/service/cast/cast_opack.cpp"
#include "../../../lib/meatloaf/service/cast/cast_companion_proto.cpp"
#include "../../../lib/meatloaf/service/cast/cast_airplay2_proto.cpp"
#include "../../../lib/meatloaf/service/cast/cast_mrp_proto.cpp"
#include "../../../lib/utils/punycode.cpp"
#undef min
#include "../../../lib/utils/U8Char.cpp"
#include "../../../lib/utils/string_utils.cpp"
#include "../../../lib/meatloaf/service/cast/cast_command.cpp"
#include "../test_disk_write/native_stubs.cpp"
