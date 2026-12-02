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
