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

#include "unity.h"

#include "meatloaf.h"
#include "device/volume_factory.h"
#include "device/sd.h"
#include "device/usb.h"

#include "../../../lib/utils/punycode.cpp"
#undef min
#include "../../../lib/utils/U8Char.cpp"
#include "../../../lib/utils/string_utils.cpp"
#include "../../../lib/meatloaf/device/volume_factory.cpp"

MFileSystem::MFileSystem(const char* s) { symbol = s; }
MFileSystem::~MFileSystem() {}

MFile::MFile(std::string path)
{
    this->path = path;
    url = path;
}

#include "../test_disk_write/native_stubs.cpp"

class VolumeTestFile : public MFile {
public:
    explicit VolumeTestFile(std::string path) : MFile(path) {}

    std::shared_ptr<MStream> getDecodedStream(std::shared_ptr<MStream> src) override
    {
        return src;
    }
};

void setUp(void)
{
}

void tearDown(void)
{
}

static MFile* fake_sd(const std::string& path) {
    return new VolumeTestFile(path);
}

static void test_sd_without_factory_returns_null() {
    set_sd_volume_factory(nullptr);
    SDFileSystem fs;
    MFile* file = fs.getFile("sd:/games/readme.txt");
    TEST_ASSERT_TRUE(file == nullptr);
    delete file;
}

static void test_sd_factory_receives_the_path() {
    set_sd_volume_factory(fake_sd);
    SDFileSystem fs;
    MFile* file = fs.getFile("sd:/games/readme.txt");
    TEST_ASSERT_NOT_NULL(file);
    TEST_ASSERT_EQUAL_STRING("sd:/games/readme.txt", file->url.c_str());
    delete file;
    set_sd_volume_factory(nullptr);
}

static void test_usb_is_a_different_scheme() {
    set_usb_volume_factory(fake_sd);
    USBFileSystem fs;
    TEST_ASSERT_TRUE(fs.handles("usb:"));
    TEST_ASSERT_FALSE(fs.handles("sd:"));
    MFile* file = fs.getFile("usb:/stick/file.prg");
    TEST_ASSERT_NOT_NULL(file);
    TEST_ASSERT_EQUAL_STRING("usb:/stick/file.prg", file->url.c_str());
    delete file;
    set_usb_volume_factory(nullptr);
}

int main(int argc, char **argv)
{
    UNITY_BEGIN();

    RUN_TEST(test_sd_without_factory_returns_null);
    RUN_TEST(test_sd_factory_receives_the_path);
    RUN_TEST(test_usb_is_a_different_scheme);

    UNITY_END();
}