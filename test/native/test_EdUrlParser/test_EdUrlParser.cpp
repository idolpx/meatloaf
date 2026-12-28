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

#include "unity.h"
#include <iostream>

#include "EdUrlParser.h"

void setUp(void)
{
}

void tearDown(void)
{
}

void test_EdUrlParser_parse_all_url_formats(void)
{
    EdUrlParser *url = EdUrlParser::parseUrl("http://user:password@domain.com:80/filepath/file.ext?query#fragment");

    // HTTP
    TEST_ASSERT_TRUE(url->scheme == "http");
    TEST_ASSERT_TRUE(url->hostName == "domain.com");
    TEST_ASSERT_TRUE(url->port == "80");
    TEST_ASSERT_TRUE(url->path == "/filepath/file.ext");
    TEST_ASSERT_TRUE(url->query == "query");
    TEST_ASSERT_TRUE(url->fragment == "fragment");

    delete(url);
}


void process()
{
    UNITY_BEGIN();

    RUN_TEST(test_EdUrlParser_parse_all_url_formats);

    UNITY_END();
}

int main(int argc, char **argv)
{
    process();
}