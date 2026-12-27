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

// The QR error correction level: a level that is asked for is a minimum the
// automatic version search must keep, and a plain qr: link still gets the
// smallest code.

#include <unity.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

#include "../../../lib/qrcode/qrcode.h"
#include "../../../lib/meatloaf/codec/qr.h"

void setUp() {}
void tearDown() {}

static void check(uint8_t version, uint8_t ecc, const char *text, uint8_t want_version, uint8_t want_ecc)
{
    QRCode qr{};
    qr.version = version;
    qr.ecc = ecc;
    uint8_t err = qrcode_initText(&qr, text);
    free(qr.modules);
    TEST_ASSERT_EQUAL_UINT8(0, err);
    TEST_ASSERT_EQUAL_UINT8(want_version, qr.version);
    TEST_ASSERT_EQUAL_UINT8(want_ecc, qr.ecc);
}

// Version of the code a qr: link produces, 0 when it produces none.
// The PETSCII output has a leading CR and one line per two rows of modules.
static int link_version(std::string path)
{
    QRMStream stream(path, std::ios_base::in);
    std::vector<uint8_t> out(stream.size());
    if (out.empty())
        return 0;
    stream.read(out.data(), out.size());
    int lines = std::count(out.begin(), out.end(), 13) - 1;
    return (lines * 2 - 1 - 17) / 4;
}

void test_automatic_version_keeps_the_level_asked_for()
{
    // 11 characters: 1-H holds 10, 1-Q holds 16
    check(VERSION_AUTO, ECC_HIGH, "HELLO WORLD", 2, ECC_HIGH);
    check(VERSION_AUTO, ECC_QUARTILE, "HELLO WORLD", 1, ECC_QUARTILE);
}

void test_automatic_version_raises_the_level_when_it_fits()
{
    check(VERSION_AUTO, ECC_LOW, "HELLO", 1, ECC_HIGH);
    check(VERSION_AUTO, ECC_LOW, "HELLO WORLD", 1, ECC_QUARTILE);
}

void test_fixed_version_keeps_the_level_asked_for()
{
    check(1, ECC_QUARTILE, "HELLO WORLD", 1, ECC_QUARTILE);
}

void test_level_above_high_is_refused()
{
    QRCode qr{};
    qr.ecc = 4;
    TEST_ASSERT_EQUAL_UINT8(2, qrcode_initText(&qr, "HELLO"));
}

void test_link_without_a_level_gives_the_smallest_code()
{
    TEST_ASSERT_EQUAL_INT(1, link_version("qr:/HELLO WORLD"));
    TEST_ASSERT_EQUAL_INT(1, link_version("qr:/0/HELLO WORLD"));
}

void test_link_with_a_level_keeps_it()
{
    TEST_ASSERT_EQUAL_INT(1, link_version("qr:/0/2/HELLO WORLD"));
    TEST_ASSERT_EQUAL_INT(2, link_version("qr:/0/3/HELLO WORLD"));
}

void test_link_with_only_a_version_uses_high()
{
    TEST_ASSERT_EQUAL_INT(0, link_version("qr:/1/HELLO WORLD")); // does not fit 1-H
    TEST_ASSERT_EQUAL_INT(2, link_version("qr:/2/HELLO WORLD"));
}

// The PETSCII output of a qr: link, and of the encoder given its parts directly.
struct Url : PeoplesUrlParser {};

static std::vector<uint8_t> link_output(std::string link)
{
    // Through the URL parser, as QRMFile does
    Url url;
    url.resetURL(link);
    std::string path = url.url;
    QRMStream stream(path, std::ios_base::in);
    std::vector<uint8_t> out(stream.size());
    if (!out.empty())
        stream.read(out.data(), out.size());
    return out;
}

static std::vector<uint8_t> text_output(uint8_t version, qr_ecc_t ecc, const char *text)
{
    QRManager qr(version, ecc, QR_OUTPUT_MODE_PETSCII);
    qr.data = text;
    return qr.encode();
}

static void check_link(const char *link, uint8_t version, qr_ecc_t ecc, const char *text)
{
    auto want = text_output(version, ecc, text);
    TEST_ASSERT_FALSE_MESSAGE(want.empty(), link);
    TEST_ASSERT_TRUE_MESSAGE(want == link_output(link), link);
}

void test_link_text_keeps_its_slashes()
{
    const char *web = "https://meatloaf.cc/a/b?q=1/2#c";
    check_link("qr:https://meatloaf.cc/a/b?q=1/2#c", 0, QR_ECC_LOW, web);
    check_link("qr:0/https://meatloaf.cc/a/b?q=1/2#c", 0, QR_ECC_LOW, web);
    check_link("qr:0/3/https://meatloaf.cc/a/b?q=1/2#c", 0, QR_ECC_HIGH, web);
    check_link("qr:6/https://meatloaf.cc/a/b?q=1/2#c", 6, QR_ECC_HIGH, web);
    check_link("qr:6/1/https://meatloaf.cc/a/b?q=1/2#c", 6, QR_ECC_MEDIUM, web);
    check_link("qr:0/2/A/B/", 0, QR_ECC_QUARTILE, "A/B/");
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_automatic_version_keeps_the_level_asked_for);
    RUN_TEST(test_automatic_version_raises_the_level_when_it_fits);
    RUN_TEST(test_fixed_version_keeps_the_level_asked_for);
    RUN_TEST(test_level_above_high_is_refused);
    RUN_TEST(test_link_without_a_level_gives_the_smallest_code);
    RUN_TEST(test_link_with_a_level_keeps_it);
    RUN_TEST(test_link_with_only_a_version_uses_high);
    RUN_TEST(test_link_text_keeps_its_slashes);
    return UNITY_END();
}
