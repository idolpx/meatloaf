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

// Native test for the IEC device identity parser: the answer to "UI" on a
// device's command channel. The parser has no device includes, so it is
// compiled straight into this suite the way test_dos_parse builds open_spec.

#include <unity.h>
#include <cstring>

#include "../../../lib/bus/iec/iec_device_identity.cpp"

void setUp(void) {}
void tearDown(void) {}

// Parse into a zeroed record so a failure is visible as "nothing was set".
static bool P(const char* status, IECDeviceIdentity& out)
{
    memset(&out, 0xAA, sizeof(out));
    return iecParseIdentity(status, &out);
}

void test_drive_1541(void)
{
    IECDeviceIdentity id;
    TEST_ASSERT_TRUE(P("73,CBM DOS V2.6 1541,00,00", id));
    TEST_ASSERT_EQUAL_UINT8(73, id.code);
    TEST_ASSERT_EQUAL_UINT8(IEC_KIND_DRIVE, id.kind);
    TEST_ASSERT_EQUAL_STRING("CBM DOS V2.6 1541", id.name);
}

void test_drive_cmd_hd(void)
{
    IECDeviceIdentity id;
    TEST_ASSERT_TRUE(P("73,CMD HD,00,00", id));
    TEST_ASSERT_EQUAL_UINT8(73, id.code);
    TEST_ASSERT_EQUAL_UINT8(IEC_KIND_DRIVE, id.kind);
    TEST_ASSERT_EQUAL_STRING("CMD HD", id.name);
}

void test_drive_sd2iec(void)
{
    IECDeviceIdentity id;
    TEST_ASSERT_TRUE(P("73,SD2IEC V0.10.3,00,00", id));
    TEST_ASSERT_EQUAL_STRING("SD2IEC V0.10.3", id.name);
}

// A command channel that answers with a number and no name tells us nothing
// about the device, so the kind stays unknown rather than claiming a drive.
void test_no_name(void)
{
    IECDeviceIdentity id;
    TEST_ASSERT_TRUE(P("73,", id));
    TEST_ASSERT_EQUAL_UINT8(73, id.code);
    TEST_ASSERT_EQUAL_UINT8(IEC_KIND_UNKNOWN, id.kind);
    TEST_ASSERT_EQUAL_STRING("", id.name);
}

void test_ok_status(void)
{
    IECDeviceIdentity id;
    TEST_ASSERT_TRUE(P("00, OK,00,00", id));
    TEST_ASSERT_EQUAL_UINT8(0, id.code);
    TEST_ASSERT_EQUAL_STRING("OK", id.name);   // the padding spaces are trimmed
    TEST_ASSERT_EQUAL_UINT8(IEC_KIND_DRIVE, id.kind);
}

void test_name_spaces_trimmed(void)
{
    IECDeviceIdentity id;
    TEST_ASSERT_TRUE(P("73,  CMD FD  ,00,00", id));
    TEST_ASSERT_EQUAL_STRING("CMD FD", id.name);
}

void test_empty(void)
{
    IECDeviceIdentity id;
    TEST_ASSERT_FALSE(P("", id));
}

void test_null(void)
{
    IECDeviceIdentity id;
    TEST_ASSERT_FALSE(iecParseIdentity(nullptr, &id));
}

void test_no_comma(void)
{
    IECDeviceIdentity id;
    TEST_ASSERT_FALSE(P("73", id));
}

void test_not_a_number(void)
{
    IECDeviceIdentity id;
    TEST_ASSERT_FALSE(P("XX,CBM DOS", id));
    TEST_ASSERT_FALSE(P(",CBM DOS", id));
    TEST_ASSERT_FALSE(P("7A,CBM DOS", id));
}

void test_code_range(void)
{
    IECDeviceIdentity id;
    TEST_ASSERT_FALSE(P("256,CBM DOS", id));
    TEST_ASSERT_TRUE(P("255,CBM DOS", id));
    TEST_ASSERT_EQUAL_UINT8(255, id.code);
}

// A long name is cut to fit; the record is never left unterminated.
void test_long_name_truncated(void)
{
    IECDeviceIdentity id;
    TEST_ASSERT_TRUE(P("73,01234567890123456789012345678901234567890123456789,00,00", id));
    TEST_ASSERT_EQUAL_UINT(39, strlen(id.name));
    TEST_ASSERT_EQUAL_MEMORY("012345678901234567890123456789012345678", id.name, 39);
}

int main(int, char**)
{
    UNITY_BEGIN();
    RUN_TEST(test_drive_1541);
    RUN_TEST(test_drive_cmd_hd);
    RUN_TEST(test_drive_sd2iec);
    RUN_TEST(test_no_name);
    RUN_TEST(test_ok_status);
    RUN_TEST(test_name_spaces_trimmed);
    RUN_TEST(test_empty);
    RUN_TEST(test_null);
    RUN_TEST(test_no_comma);
    RUN_TEST(test_not_a_number);
    RUN_TEST(test_code_range);
    RUN_TEST(test_long_name_truncated);
    return UNITY_END();
}
