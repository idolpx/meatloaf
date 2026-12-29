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

// Translation units for test_cast, included by relative path (see
// test/native/test_console_dos/engine_sources.cpp for why).
#include "../../../lib/utils/punycode.cpp"
#undef min
#include "../../../lib/utils/U8Char.cpp"
#include "../../../lib/utils/string_utils.cpp"
#include "../../../lib/meatloaf/service/cast/cast_command.cpp"
#include "../../../lib/meatloaf/service/cast/cast_stream.cpp"
#include "../../../lib/meatloaf/service/cast/cast_ssdp.cpp"
#include "../../../lib/meatloaf/service/cast/cast_roku_xml.cpp"
#include "../../../lib/meatloaf/service/cast/cast_sonos_xml.cpp"
#include "../../../lib/meatloaf/service/cast/cast_sonos_ws.cpp"
#include "../../../lib/meatloaf/service/cast/cast_v2.cpp"
#include "../../../lib/meatloaf/service/cast/cast_chromecast_json.cpp"
#include "../../../lib/encoding/base64.cpp"
#include "../../../lib/meatloaf/service/cast/cast_adb.cpp"
#include "../../../lib/meatloaf/service/cast/cast_airplay_proto.cpp"
#include "../../../lib/meatloaf/service/cast/cast_youtube_lounge.cpp"
#include "../test_disk_write/native_stubs.cpp"

