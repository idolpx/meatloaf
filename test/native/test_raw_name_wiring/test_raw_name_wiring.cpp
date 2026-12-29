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

// Fast-loader raw filename lookup wiring.
//
// Fishbomb Side B asks for the literal directory entry ": .*". The path cleanup
// must stay off for raw names, and both MFSOwner::FileRawName() and the drive
// raw-open branch must reach that literal lookup. These tests compile the real
// wrappers and resolver, then stub mfsFileLookup() to observe the flag they
// pass. Reverting either call to the normal lookup or MFile::cd() fails here
// without hardware. The normalization itself is covered by
// test/native/test_archive_extract.

#include <unity.h>

#include <cctype>
#include <cstdio>
#include <string>
#include <vector>

#include "meatloaf.h"
#include "mfs_lookup.h"
#include "../../../lib/device/iec/drive/dos/open_raw.h"

class FakeMFile : public MFile
{
public:
    explicit FakeMFile(const std::string& fullUrl, bool directory = false)
    {
        url = fullUrl;
        is_dir = directory ? 1 : 0;
    }

    std::shared_ptr<MStream> getDecodedStream(std::shared_ptr<MStream>) override
    {
        return nullptr;
    }
};

struct LookupCall
{
    std::string path;
    bool default_fs;
    bool literal_name;
};

static FakeMFile g_lookupResult("");
static FakeMFile g_cdResult("");
static std::vector<LookupCall> g_lookups;
static std::vector<std::string> g_cds;

static void resetCalls()
{
    g_lookups.clear();
    g_cds.clear();
}

// Stub for the real mfsFileLookup() in meatloaf.cpp. The test observes the
// path and literal_name flag passed into the lookup.
MFile* mfsFileLookup(std::string path, bool default_fs, bool literal_name)
{
    LookupCall call;
    call.path = path;
    call.default_fs = default_fs;
    call.literal_name = literal_name;
    g_lookups.push_back(call);
    return &g_lookupResult;
}

MFile* MFile::cd(std::string newDir)
{
    g_cds.push_back(newDir);
    return &g_cdResult;
}

void setUp(void)
{
    resetCalls();
}

void tearDown(void) {}

// The public FileRawName() entry point must call the lookup with literal_name
// true. Reverting it to File() or to literal_name=false fails here.
void test_file_raw_name_uses_literal_lookup(void)
{
    const std::string raw = "/sd/loaders/transwarp/fishbomb_sideb.d64/: .*";

    MFile* f = MFSOwner::FileRawName(raw);

    TEST_ASSERT_EQUAL_PTR(&g_lookupResult, f);
    TEST_ASSERT_EQUAL_size_t(1, g_lookups.size());
    TEST_ASSERT_EQUAL_STRING(raw.c_str(), g_lookups[0].path.c_str());
    TEST_ASSERT_FALSE(g_lookups[0].default_fs);
    TEST_ASSERT_TRUE_MESSAGE(g_lookups[0].literal_name,
        "MFSOwner::FileRawName() must pass literal_name=true");
}

// The normal lookup must pass default_fs through and keep literal_name false.
// This keeps FileRawName() a distinct entry point rather than a synonym for
// File().
void test_normal_lookup_keeps_cbm_cleanup(void)
{
    MFile* f = MFSOwner::File("/settings/:components.t", true);

    TEST_ASSERT_EQUAL_PTR(&g_lookupResult, f);
    TEST_ASSERT_EQUAL_size_t(1, g_lookups.size());
    TEST_ASSERT_EQUAL_STRING("/settings/:components.t",
                             g_lookups[0].path.c_str());
    TEST_ASSERT_TRUE(g_lookups[0].default_fs);
    TEST_ASSERT_FALSE_MESSAGE(g_lookups[0].literal_name,
        "MFSOwner::File() must not use literal_name");
}

// The drive's raw-open branch must call FileRawName(base + name), not
// File() or MFile::cd(), and must not double the directory separator.
void test_drive_raw_open_uses_file_raw_name_literal_lookup(void)
{
    FakeMFile cwd("/sd/loaders/transwarp/fishbomb_sideb.d64");

    MFile* f = iecResolveOpenFilename(&cwd, ": .*", true);

    TEST_ASSERT_EQUAL_PTR(&g_lookupResult, f);
    TEST_ASSERT_EQUAL_size_t(1, g_lookups.size());
    TEST_ASSERT_EQUAL_STRING("/sd/loaders/transwarp/fishbomb_sideb.d64/: .*",
                             g_lookups[0].path.c_str());
    TEST_ASSERT_FALSE(g_lookups[0].default_fs);
    TEST_ASSERT_TRUE_MESSAGE(g_lookups[0].literal_name,
        "drive raw-open branch must pass literal_name=true");
    TEST_ASSERT_TRUE_MESSAGE(g_cds.empty(),
        "raw-open branch must not call MFile::cd()");
}

void test_drive_raw_open_keeps_literal_t_colon_and_single_slash(void)
{
    FakeMFile cwd("/sd/loaders/transwarp/fishbomb_sideb.d64/");

    MFile* f = iecResolveOpenFilename(&cwd, "T:", true);

    TEST_ASSERT_EQUAL_PTR(&g_lookupResult, f);
    TEST_ASSERT_EQUAL_size_t(1, g_lookups.size());
    TEST_ASSERT_EQUAL_STRING("/sd/loaders/transwarp/fishbomb_sideb.d64/T:",
                             g_lookups[0].path.c_str());
    TEST_ASSERT_TRUE(g_lookups[0].literal_name);
    TEST_ASSERT_TRUE(g_cds.empty());
}

// The non-raw path must still go through MFile::cd().
void test_drive_normal_open_uses_cd(void)
{
    FakeMFile cwd("/sd/loaders/transwarp/fishbomb_sideb.d64", true);

    MFile* f = iecResolveOpenFilename(&cwd, "GAME.PRG", false);

    TEST_ASSERT_EQUAL_PTR(&g_cdResult, f);
    TEST_ASSERT_EQUAL_size_t(1, g_cds.size());
    TEST_ASSERT_EQUAL_STRING("GAME.PRG", g_cds[0].c_str());
    TEST_ASSERT_TRUE(g_lookups.empty());
}

// "*" on a file (rather than a directory) still uses the normal lookup.
void test_drive_star_on_a_file_uses_normal_lookup(void)
{
    FakeMFile cwd("/sd/disk.d64/game.prg", false);

    MFile* f = iecResolveOpenFilename(&cwd, "*", false);

    TEST_ASSERT_EQUAL_PTR(&g_lookupResult, f);
    TEST_ASSERT_EQUAL_size_t(1, g_lookups.size());
    TEST_ASSERT_EQUAL_STRING("/sd/disk.d64/game.prg", g_lookups[0].path.c_str());
    TEST_ASSERT_FALSE(g_lookups[0].literal_name);
    TEST_ASSERT_TRUE(g_cds.empty());
}

static std::string readProjectFile(const char* path)
{
    FILE* fp = fopen(path, "rb");
    TEST_ASSERT_NOT_NULL_MESSAGE(fp, path);
    std::string contents;
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), fp)) > 0)
        contents.append(buf, n);
    fclose(fp);
    return contents;
}

// Return source with comments removed and all whitespace outside string/char
// literals dropped. This makes the wiring check independent of formatting and
// comments while rejecting a commented-out call.
static std::string compactCode(const std::string& src)
{
    std::string out;
    out.reserve(src.size());
    bool inString = false, inChar = false;
    bool lineComment = false, blockComment = false;
    for (size_t i = 0; i < src.size(); ++i)
    {
        const char c = src[i];
        const char next = (i + 1 < src.size()) ? src[i + 1] : '\0';

        if (lineComment)
        {
            if (c == '\n')
                lineComment = false;
            continue;
        }
        if (blockComment)
        {
            if (c == '*' && next == '/')
            {
                blockComment = false;
                ++i;
            }
            continue;
        }
        if (inString || inChar)
        {
            out.push_back(c);
            if (c == '\\' && i + 1 < src.size())
                out.push_back(src[++i]);
            else if (inString && c == '"')
                inString = false;
            else if (inChar && c == '\'')
                inChar = false;
            continue;
        }
        if (c == '/' && next == '/')
        {
            lineComment = true;
            ++i;
            continue;
        }
        if (c == '/' && next == '*')
        {
            blockComment = true;
            ++i;
            continue;
        }
        if (c == '"')
        {
            inString = true;
            out.push_back(c);
            continue;
        }
        if (c == '\'')
        {
            inChar = true;
            out.push_back(c);
            continue;
        }
        if (!std::isspace(static_cast<unsigned char>(c)))
            out.push_back(c);
    }
    return out;
}

// drive.cpp itself needs ESP-IDF, so it is not part of this native build. Pin
// the call site so restoring the old inline branch (which bypassed the tested
// resolver) breaks the native suite.
void test_drive_open_calls_tested_resolver(void)
{
    const std::string code = compactCode(readProjectFile("lib/device/iec/drive.cpp"));
    const std::string call =
        "iecResolveOpenFilename(m_cwd.get(),name,rawFilenameOpen)";

    TEST_ASSERT_TRUE_MESSAGE(code.find(call) != std::string::npos,
        "drive.cpp must resolve the opened name through iecResolveOpenFilename()");
}

int main(int, char**)
{
    UNITY_BEGIN();
    RUN_TEST(test_file_raw_name_uses_literal_lookup);
    RUN_TEST(test_normal_lookup_keeps_cbm_cleanup);
    RUN_TEST(test_drive_raw_open_uses_file_raw_name_literal_lookup);
    RUN_TEST(test_drive_raw_open_keeps_literal_t_colon_and_single_slash);
    RUN_TEST(test_drive_normal_open_uses_cd);
    RUN_TEST(test_drive_star_on_a_file_uses_normal_lookup);
    RUN_TEST(test_drive_open_calls_tested_resolver);
    return UNITY_END();
}
