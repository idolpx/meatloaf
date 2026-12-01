// MEATLOAF-GATE
#ifndef DISABLE_CAST

#include "cast_ssdp.h"

#include <cstdlib>

static std::string trimWs(const std::string &s)
{
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t')) a++;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r')) b--;
    return s.substr(a, b - a);
}

static std::string lowerStr(std::string s)
{
    for (auto &c : s)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}

std::string ssdpSearchRequest(const std::string &st, int mx)
{
    return "M-SEARCH * HTTP/1.1\r\n"
           "HOST: 239.255.255.250:1900\r\n"
           "MAN: \"ssdp:discover\"\r\n"
           "ST: " + st + "\r\n"
           "MX: " + std::to_string(mx) + "\r\n"
           "\r\n";
}

bool ssdpParseResponse(const std::string &msg, SsdpResponse &out)
{
    SsdpResponse r;
    size_t pos = msg.find("\r\n");
    if (pos == std::string::npos || msg.compare(0, 5, "HTTP/") != 0) return false;
    pos += 2;
    while (pos < msg.size())
    {
        size_t eol = msg.find("\r\n", pos);
        if (eol == std::string::npos) eol = msg.size();
        std::string line = msg.substr(pos, eol - pos);
        pos = eol + 2;
        size_t c = line.find(':');
        if (c == std::string::npos) continue;
        std::string k = lowerStr(trimWs(line.substr(0, c)));
        std::string v = trimWs(line.substr(c + 1));
        if (k == "st") r.st = v;
        else if (k == "usn") r.usn = v;
        else if (k == "location") r.location = v;
        else if (k == "server") r.server = v;
    }
    // ip/port from LOCATION: http://host[:port]/...
    size_t s = r.location.find("://");
    if (s == std::string::npos) return false;
    s += 3;
    size_t e = r.location.find_first_of(":/", s);
    if (e == std::string::npos) e = r.location.size();
    r.ip = r.location.substr(s, e - s);
    if (r.ip.empty()) return false;
    r.port = 80;
    if (e < r.location.size() && r.location[e] == ':')
    {
        char *end = nullptr;
        long p = strtol(r.location.c_str() + e + 1, &end, 10);
        if (end == r.location.c_str() + e + 1 || p <= 0 || p > 65535) return false;
        r.port = (uint16_t)p;
    }
    out = r;
    return true;
}

std::string ssdpFriendlyName(const std::string &xml)
{
    const std::string open = "<friendlyName>", close = "</friendlyName>";
    size_t a = xml.find(open);
    if (a == std::string::npos) return "";
    a += open.size();
    size_t b = xml.find(close, a);
    if (b == std::string::npos) return "";
    return xml.substr(a, b - a);
}

#endif // DISABLE_CAST
