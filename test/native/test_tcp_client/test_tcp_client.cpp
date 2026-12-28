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

// fnTcpClient::connect() by host name.
//
// A name that does not resolve used to be dialled as 255.255.255.255, the value
// the resolver returns for "no address", so the caller waited for that connect
// to time out. gethostbyname() and connect() are replaced here; the client and
// the resolver wrapper are the real ones.

#include <unity.h>

#include <cerrno>
#include <cstring>

#include "../../../lib/tcpip/fnTcpClient.h"

static in_addr_t resolved_ip; // what the name resolves to
static bool resolves;
static int connect_calls;
static in_addr_t connect_ip;

extern "C" struct hostent *gethostbyname(const char *)
{
    static char *addrs[2];
    static struct hostent ent;
    addrs[0] = (char *)&resolved_ip;
    ent.h_addrtype = AF_INET;
    ent.h_length = sizeof(resolved_ip);
    ent.h_addr_list = addrs;
    return resolves ? &ent : nullptr;
}

extern "C" int connect(int, const struct sockaddr *addr, socklen_t)
{
    connect_calls++;
    connect_ip = ((const struct sockaddr_in *)addr)->sin_addr.s_addr;
    errno = ECONNREFUSED;
    return -1;
}

// fnTcpClient.cpp and fnDNS.cpp log through this in a debug build
void util_debug_printf(const char *, ...) {}

void setUp()
{
    resolves = false;
    resolved_ip = htonl(INADDR_LOOPBACK);
    connect_calls = 0;
    connect_ip = 0;
    errno = 0;
}
void tearDown() {}

void test_unresolved_name_fails_without_dialling()
{
    fnTcpClient client;
    int res = client.connect("no-such-host.invalid", 21, 1000);
    int err = errno;
    TEST_ASSERT_EQUAL(0, res);
    TEST_ASSERT_EQUAL(0, connect_calls);
    TEST_ASSERT_EQUAL(EHOSTUNREACH, err);
}

void test_resolved_name_is_dialled()
{
    resolves = true;
    fnTcpClient client;
    int res = client.connect("host.example", 21, 1000);
    int err = errno;
    TEST_ASSERT_EQUAL(0, res);
    TEST_ASSERT_EQUAL(1, connect_calls);
    TEST_ASSERT_EQUAL_HEX32(htonl(INADDR_LOOPBACK), connect_ip);
    TEST_ASSERT_EQUAL(ECONNREFUSED, err);
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_unresolved_name_fails_without_dialling);
    RUN_TEST(test_resolved_name_is_dialled);
    return UNITY_END();
}
