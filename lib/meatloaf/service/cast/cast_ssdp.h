// SSDP request/response parsing (pure; socket search lives elsewhere).
#pragma once
#include <cstdint>
#include <string>

struct SsdpResponse
{
    std::string st, usn, location, server, ip;
    uint16_t port = 0;
};

std::string ssdpSearchRequest(const std::string &st, int mx);
bool ssdpParseResponse(const std::string &msg, SsdpResponse &out);
std::string ssdpFriendlyName(const std::string &description_xml);
