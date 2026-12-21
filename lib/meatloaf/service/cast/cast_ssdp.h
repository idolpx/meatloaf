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

// SSDP request/response parsing (pure) and the device-only multicast search.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

struct SsdpResponse
{
    std::string st, usn, location, server, ip;
    uint16_t port = 0;
};

std::string ssdpSearchRequest(const std::string &st, int mx);
bool ssdpParseResponse(const std::string &msg, SsdpResponse &out);
std::string ssdpFriendlyName(const std::string &description_xml);

// Send one M-SEARCH per ST to 239.255.255.250:1900 from a single UDP socket and collect the
// parsed replies until timeout_ms has elapsed. Device only (not built under TEST_NATIVE).
void ssdpSearch(const std::vector<std::string> &sts, uint32_t timeout_ms, std::vector<SsdpResponse> &out);
