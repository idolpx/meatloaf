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

// MEATLOAF-GATE
#if !defined(DISABLE_CAST) && !defined(MIN_CONFIG)

#include "cast_ssdp.h"

#include <cstdlib>

#ifndef TEST_NATIVE
#include <cerrno>
#include <esp_timer.h>
#include <lwip/inet.h>
#include <lwip/sockets.h>
#endif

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

#ifndef TEST_NATIVE
void ssdpSearch(const std::vector<std::string> &sts, uint32_t timeout_ms, std::vector<SsdpResponse> &out)
{
    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock < 0) return;

    struct sockaddr_in local = {};
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = htonl(INADDR_ANY);
    local.sin_port = 0;
    if (bind(sock, (struct sockaddr *)&local, sizeof(local)) < 0)
    {
        closesocket(sock);
        return;
    }
    uint8_t ttl = 2;
    setsockopt(sock, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof(ttl));

    struct sockaddr_in dest = {};
    dest.sin_family = AF_INET;
    dest.sin_port = htons(1900);
    dest.sin_addr.s_addr = inet_addr("239.255.255.250");

    // MX must not exceed the time we are willing to wait.
    int mx = (int)(timeout_ms / 1000);
    if (mx < 1) mx = 1;
    for (const auto &st : sts)
    {
        std::string req = ssdpSearchRequest(st, mx);
        sendto(sock, req.data(), req.size(), 0, (struct sockaddr *)&dest, sizeof(dest));
    }

    const int64_t deadline = esp_timer_get_time() + (int64_t)timeout_ms * 1000;
    char buf[1024];
    for (;;)
    {
        int64_t left = deadline - esp_timer_get_time();
        if (left <= 0) break;
        struct timeval tv;
        tv.tv_sec = (time_t)(left / 1000000);
        tv.tv_usec = (suseconds_t)(left % 1000000);
        if (tv.tv_sec == 0 && tv.tv_usec < 1000) tv.tv_usec = 1000;
        setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

        int n = recvfrom(sock, buf, sizeof(buf) - 1, 0, nullptr, nullptr);
        if (n <= 0)
        {
            if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) break;
            continue; // timeout: the loop re-checks the deadline
        }
        SsdpResponse r;
        if (!ssdpParseResponse(std::string(buf, (size_t)n), r)) continue;
        bool dup = false;
        for (const auto &o : out)
            if (o.ip == r.ip && o.st == r.st) { dup = true; break; }
        if (!dup) out.push_back(r);
    }
    closesocket(sock);
}
#endif // TEST_NATIVE

#endif // DISABLE_CAST
