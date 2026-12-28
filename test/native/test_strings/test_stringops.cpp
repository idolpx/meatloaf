// Meatloaf - A Commodore 64/128 multi-device emulator
// https://github.com/idolpx/meatloaf
// Copyright(C) 2023 James Johnston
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

#include "punycode.h"
#include "../../../lib/utils/U8Char.h"
#include <string>
#include "../../../lib/utils/punycode.cpp"
#undef min
#include "../../../lib/utils/U8Char.cpp"
#include "../../../lib/utils/string_utils.cpp"

void setUp(void)
{
}

void tearDown(void)
{
}

void test_PetsciiUtf() {
    //petscii b0 -> 250c should be E2 94 8C
    //petscii b1 -> 2534 should be E2 94 B4
    std::string petchar = "\xb0";
    std::string utf8char = mstr::toUTF8(petchar);
    // print hex representation of utf8char
    // Debug_printv("Petscii b0 as UTF8: %x %x %x (should be e2 94 8c)\r\n", utf8char[0],utf8char[1],utf8char[2]);


    // should give:                        0x250c,0x2534,0x252c,0x2524,
    //std::string petscii = "Hello world! Some PETSCII: 1:\xb0 2:\xb1 3:\xb2 4:\xb3";
    std::string petscii = "fb64";
    std::string utf8 = mstr::toUTF8(petscii);
    std::string petscii2 = mstr::toPETSCII2(utf8);
    std::string utf8again = mstr::toUTF8(petscii2);
    // Debug_printv("Petscii: [%s]\r\n", petscii.c_str());
    // Debug_printv("UTF8: [%s] - should be: [\u250c\u2534\u252c\u2524]\r\n", utf8.c_str());
    // Debug_printv("And back to petscii: [%s]\r\n", petscii2.c_str());
    // Debug_printv("And back to utf8: [%s]\r\n", utf8again.c_str());
}

void test_Punycode() {
    // Canonical decode for known label "bücher" -> "bcher-kva"
    TEST_ASSERT_EQUAL_STRING("bücher", U8Char::fromPunycode("bcher-kva").c_str());

    // Strict encode should match canonical punycode
    TEST_ASSERT_EQUAL_STRING("bcher-kva", U8Char::toPunycode(u8"bücher").c_str());

    // Chinese round-trip (should round-trip; failure indicates a decode bug)
    std::string chinese = u8"文件档案名";
    std::string puny = U8Char::toPunycode(chinese);
    TEST_ASSERT_TRUE(puny.size() > 0);
    std::string decoded = U8Char::fromPunycode(puny);
    TEST_ASSERT_EQUAL_STRING(chinese.c_str(), decoded.c_str());

    // ASCII-only basic label should preserve value (note: punycode may append delimiter)
    TEST_ASSERT_EQUAL_STRING("example-", U8Char::toPunycode("example").c_str());
    TEST_ASSERT_EQUAL_STRING("example", U8Char::fromPunycode("example-").c_str());

    // Mixed Latin-1 (ñ) strict round-trip and canonical punycode
    TEST_ASSERT_EQUAL_STRING("maana-pta", U8Char::toPunycode(u8"mañana").c_str());
    TEST_ASSERT_EQUAL_STRING(u8"mañana", U8Char::fromPunycode(U8Char::toPunycode(u8"mañana")).c_str());

    // Long string of repeated non-ASCII characters should round-trip
    std::string long_e;
    for (int i = 0; i < 200; ++i) long_e += u8"é";
    std::string long_puny = U8Char::toPunycode(long_e);
    TEST_ASSERT_TRUE(long_puny.size() > 0);
    std::string long_dec = U8Char::fromPunycode(long_puny);
    TEST_ASSERT_EQUAL_STRING(long_e.c_str(), long_dec.c_str());

    // Non-BMP characters (emoji) are not representable by the current U8Char implementation;
    // invalid bytes are skipped, so the result is deterministic and contains no embedded NUL
    std::string emoji = "\xF0\x9F\x98\x8A"; // U+1F60A
    TEST_ASSERT_EQUAL_STRING("", U8Char::toPunycode(emoji).c_str());
    TEST_ASSERT_EQUAL_STRING("", U8Char::fromPunycode("-").c_str());

    // Invalid bytes should be rejected by decoder
    TEST_ASSERT_EQUAL_STRING("", U8Char::fromPunycode("\xFF").c_str());

    // Empty handling
    TEST_ASSERT_EQUAL_STRING("", U8Char::toPunycode("").c_str());
    TEST_ASSERT_EQUAL_STRING("", U8Char::fromPunycode("").c_str());
}

void test_toHex() {
    const uint8_t bytes[] = {0x00, 0x0F, 0xA5, 0xFF};
    TEST_ASSERT_EQUAL_STRING("000FA5FF", mstr::toHex(bytes, sizeof(bytes)).c_str());
    TEST_ASSERT_EQUAL_STRING("0102", mstr::toHex(std::string("\x01\x02", 2)).c_str());
    TEST_ASSERT_EQUAL_STRING("", mstr::toHex(std::string("")).c_str());
}

void test_urlEncode() {
    TEST_ASSERT_EQUAL_STRING("", mstr::urlEncode("").c_str());
    TEST_ASSERT_EQUAL_STRING("abc-_.~/+", mstr::urlEncode("abc-_.~/+").c_str());
    TEST_ASSERT_EQUAL_STRING("a%20b%26c%3Dd", mstr::urlEncode("a b&c=d").c_str());
    TEST_ASSERT_EQUAL_STRING("%25%3F", mstr::urlEncode("%?").c_str());
    TEST_ASSERT_EQUAL_STRING("%80", mstr::urlEncode(std::string("\x80", 1)).c_str());
}
void test_urlDecode() {
    TEST_ASSERT_EQUAL_STRING("a b", mstr::urlDecode("a+b").c_str());
    std::string input = "a+b";
    std::string plus = mstr::urlDecode(input, false);
    TEST_ASSERT_EQUAL_STRING("a+b", plus.c_str());
    TEST_ASSERT_EQUAL_STRING("a%zzb", mstr::urlDecode("a%zzb").c_str());
    TEST_ASSERT_EQUAL_STRING("A%", mstr::urlDecode("A%").c_str());
    TEST_ASSERT_EQUAL_STRING("a", mstr::urlDecode("a%00b").c_str());
}

void test_toLowerCopy() {
    TEST_ASSERT_EQUAL_STRING("hello", mstr::toLowerCopy("HeLLo").c_str());
    TEST_ASSERT_EQUAL_STRING("", mstr::toLowerCopy("").c_str());
    TEST_ASSERT_EQUAL_STRING("already", mstr::toLowerCopy("already").c_str());
    TEST_ASSERT_EQUAL_STRING(std::string("\xc1", 1).c_str(), mstr::toLowerCopy(std::string("\xc1", 1)).c_str());
}
void test_trim() {
    std::string s = " \t\r\nhello world\r\n\t ";
    mstr::trim(s);
    TEST_ASSERT_EQUAL_STRING("hello world", s.c_str());
}

void test_mstrHelpers() {
    TEST_ASSERT_TRUE(mstr::startsWith("hello.txt", "hel"));
    TEST_ASSERT_FALSE(mstr::startsWith("hello.txt", "txt"));
    TEST_ASSERT_TRUE(mstr::endsWith("hello.txt", ".txt"));
    TEST_ASSERT_EQUAL_STRING("llo", mstr::drop("hello", 2).c_str());
    TEST_ASSERT_EQUAL_STRING("hel", mstr::dropLast("hello", 2).c_str());
    std::vector<std::string> p = mstr::split("a,b,c", ',');
    TEST_ASSERT_EQUAL(3, (int)p.size());
    TEST_ASSERT_EQUAL_STRING("b", p[1].c_str());
    TEST_ASSERT_EQUAL_STRING("/a", mstr::parent("/a/b").c_str());
}

void test_mstrSplitEdgeCases() {
    std::vector<std::string> p = mstr::split("", ',');
    TEST_ASSERT_EQUAL(1, (int)p.size());
    TEST_ASSERT_EQUAL_STRING("", p[0].c_str());

    p = mstr::split("a,", ',');
    TEST_ASSERT_EQUAL(2, (int)p.size());
    TEST_ASSERT_EQUAL_STRING("a", p[0].c_str());
    TEST_ASSERT_EQUAL_STRING("", p[1].c_str());

    p = mstr::split("a,b,c", ',', 2);
    TEST_ASSERT_EQUAL(2, (int)p.size());
    TEST_ASSERT_EQUAL_STRING("a", p[0].c_str());
    TEST_ASSERT_EQUAL_STRING("b,c", p[1].c_str());

    p = mstr::split("a,b,c", ',', 1);
    TEST_ASSERT_EQUAL(1, (int)p.size());
    TEST_ASSERT_EQUAL_STRING("a,b,c", p[0].c_str());

    p = mstr::split("a,b,c", ',', 0);
    TEST_ASSERT_EQUAL(1, (int)p.size());
    TEST_ASSERT_EQUAL_STRING("a,b,c", p[0].c_str());

    p = mstr::split(",a", ',');
    TEST_ASSERT_EQUAL(2, (int)p.size());
    TEST_ASSERT_EQUAL_STRING("", p[0].c_str());
    TEST_ASSERT_EQUAL_STRING("a", p[1].c_str());
}

void test_joinToStringBehavior() {
    std::vector<std::string> two = {"a", "b"};
    TEST_ASSERT_EQUAL_STRING("a/b", mstr::joinToString(two, "/").c_str());

    std::vector<std::string> one = {"a"};
    auto oneBegin = one.begin();
    auto oneEnd = one.end();
    TEST_ASSERT_EQUAL_STRING("a", mstr::joinToString(&oneBegin, &oneEnd, "/").c_str());

    std::vector<std::string> emptyParts = {"", ""};
    TEST_ASSERT_EQUAL_STRING("/", mstr::joinToString(emptyParts, "/").c_str());

    // Current single-empty-part behavior: the one separator is kept because
    // the trailing erase only runs when the result is longer than one char.
    std::vector<std::string> singleEmpty = {""};
    TEST_ASSERT_EQUAL_STRING("/", mstr::joinToString(singleEmpty, "/").c_str());

    std::vector<std::string> none;
    TEST_ASSERT_EQUAL_STRING("", mstr::joinToString(none, "/").c_str());

    std::vector<std::string> withEmpty = {"a", "", "b"};
    TEST_ASSERT_EQUAL_STRING("a//b", mstr::joinToString(withEmpty, "/").c_str());

    std::vector<std::string> multiSep = {"a", "b"};
    TEST_ASSERT_EQUAL_STRING("a--b-", mstr::joinToString(multiSep, "--").c_str());
}

void test_mstrPrefixSuffixContainsEdges() {
    TEST_ASSERT_FALSE(mstr::startsWith("", ""));
    TEST_ASSERT_FALSE(mstr::endsWith("", ""));
    TEST_ASSERT_TRUE(mstr::startsWith("abc", ""));
    TEST_ASSERT_TRUE(mstr::endsWith("abc", ""));
    TEST_ASSERT_FALSE(mstr::startsWith("abc", nullptr));
    TEST_ASSERT_FALSE(mstr::endsWith("abc", nullptr));
    TEST_ASSERT_TRUE(mstr::startsWith("", nullptr));
    TEST_ASSERT_TRUE(mstr::endsWith("", nullptr));

    TEST_ASSERT_FALSE(mstr::startsWith("abc", "abcd"));
    TEST_ASSERT_FALSE(mstr::endsWith("abc", "abcd"));
    TEST_ASSERT_TRUE(mstr::startsWith("abc", "ab"));
    TEST_ASSERT_TRUE(mstr::endsWith("abc", "bc"));

    TEST_ASSERT_TRUE(mstr::startsWith("AbC", "abc", false));
    TEST_ASSERT_FALSE(mstr::startsWith("AbC", "abc", true));
    TEST_ASSERT_TRUE(mstr::endsWith("hello.TXT", ".txt", false));
    TEST_ASSERT_FALSE(mstr::endsWith("hello.TXT", ".txt", true));
    TEST_ASSERT_FALSE(mstr::startsWith("abc", "abd"));
    TEST_ASSERT_FALSE(mstr::endsWith("abc", "abd"));

    std::string empty;
    std::string abc = "abc";
    TEST_ASSERT_FALSE(mstr::contains(empty, ""));
    TEST_ASSERT_TRUE(mstr::contains(abc, ""));
    TEST_ASSERT_FALSE(mstr::contains(abc, "d"));
    TEST_ASSERT_TRUE(mstr::contains(abc, "b"));
    TEST_ASSERT_FALSE(mstr::contains(abc, "B"));
    TEST_ASSERT_TRUE(mstr::contains(abc, "B", false));
    TEST_ASSERT_FALSE(mstr::contains(abc, "abcd"));

    TEST_ASSERT_FALSE(mstr::contains("", ""));
    TEST_ASSERT_TRUE(mstr::contains("abc", ""));
    TEST_ASSERT_TRUE(mstr::contains("abc", "bc"));
    TEST_ASSERT_FALSE(mstr::contains("abc", "d"));
    TEST_ASSERT_FALSE(mstr::contains("abc", "B"));
    TEST_ASSERT_TRUE(mstr::contains("abc", "B", false));
    TEST_ASSERT_FALSE(mstr::contains("abc", "abcd"));
}

void test_mstrWildcardCompare() {
    TEST_ASSERT_TRUE(mstr::compare("abc", "abc"));
    TEST_ASSERT_FALSE(mstr::compare("abc", "abd"));
    TEST_ASSERT_TRUE(mstr::compare("abc", "*"));
    TEST_ASSERT_TRUE(mstr::compare("", "*"));
    TEST_ASSERT_FALSE(mstr::compare("", "?"));
    TEST_ASSERT_TRUE(mstr::compare("", ""));
    TEST_ASSERT_TRUE(mstr::compare("abc", "a*"));
    TEST_ASSERT_TRUE(mstr::compare("abc", "*c"));
    TEST_ASSERT_TRUE(mstr::compare("abc", "*b*"));
    TEST_ASSERT_TRUE(mstr::compare("abc", "a*c"));
    TEST_ASSERT_TRUE(mstr::compare("ac", "a*c"));
    TEST_ASSERT_FALSE(mstr::compare("ab", "a*c"));
    TEST_ASSERT_TRUE(mstr::compare("ab", "a**b"));
    TEST_ASSERT_TRUE(mstr::compare("axxb", "a**b"));
    TEST_ASSERT_TRUE(mstr::compare("abc", "a?c"));
    TEST_ASSERT_FALSE(mstr::compare("ac", "a?c"));
    TEST_ASSERT_FALSE(mstr::compare("abbc", "a?c"));
    TEST_ASSERT_TRUE(mstr::compare("AbC", "a*c", false));
    TEST_ASSERT_FALSE(mstr::compare("AbC", "a*c", true));
    TEST_ASSERT_TRUE(mstr::compare("AbC", "A?c", false));
    TEST_ASSERT_FALSE(mstr::compare("AbC", "A?c", true));
    TEST_ASSERT_TRUE(mstr::compare("AbC", "abc", false));
    TEST_ASSERT_FALSE(mstr::compare("AbC", "abc", true));
}

void test_mstrCompareFilename() {
    std::string entry = "file.d64";
    std::string wanted = "*.d64";
    TEST_ASSERT_TRUE(mstr::compareFilename(entry, wanted, true));
    TEST_ASSERT_EQUAL_STRING("file.d64", wanted.c_str());

    const std::string other = "FILE.D64";
    std::string wantedCase = "*.d64";
    TEST_ASSERT_FALSE(mstr::compareFilename(other, wantedCase, true, true));
    TEST_ASSERT_EQUAL_STRING("*.d64", wantedCase.c_str());
    TEST_ASSERT_TRUE(mstr::compareFilename(other, wantedCase, true, false));
    TEST_ASSERT_EQUAL_STRING("FILE.D64", wantedCase.c_str());

    std::string star = "*";
    TEST_ASSERT_TRUE(mstr::compareFilename(entry, star, true));
    TEST_ASSERT_EQUAL_STRING("file.d64", star.c_str());

    std::string exact = "file.d64";
    TEST_ASSERT_TRUE(mstr::compareFilename(entry, exact, false));
    std::string nonMatch = "*.d64";
    TEST_ASSERT_FALSE(mstr::compareFilename(entry, nonMatch, false));
}

void process()
{
    UNITY_BEGIN();

    RUN_TEST(test_PetsciiUtf);
    RUN_TEST(test_Punycode);
    RUN_TEST(test_toHex);
    RUN_TEST(test_urlEncode);
    RUN_TEST(test_urlDecode);
    RUN_TEST(test_toLowerCopy);
    RUN_TEST(test_trim);
    RUN_TEST(test_mstrHelpers);
    RUN_TEST(test_mstrSplitEdgeCases);
    RUN_TEST(test_joinToStringBehavior);
    RUN_TEST(test_mstrPrefixSuffixContainsEdges);
    RUN_TEST(test_mstrWildcardCompare);
    RUN_TEST(test_mstrCompareFilename);

    UNITY_END();
}

int main(int argc, char **argv)
{
    process();
}