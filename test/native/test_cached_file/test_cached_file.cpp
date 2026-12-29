// CachedFile::loadFromStream() with a download that breaks off. The part that had
// arrived was kept as the file, so every later open got the short copy.

#include <unity.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

#include "../../../lib/meatloaf/meat_session.h"
#include "../../../lib/meatloaf/meatloaf.h"

static const char *CACHE_FOLDER = "test_cached_file.tmp";
static const std::string CACHE_PATH = std::string(CACHE_FOLDER) + "/game.d64";
static const std::string PART_PATH = std::string(CACHE_FOLDER) + "/.part";
static const uint32_t FILE_SIZE = 5000;

// Serves `sent` bytes, then read() answers 0
class FakeDownload : public MStream
{
public:
    FakeDownload(uint32_t size, uint32_t sent, uint8_t error = 0)
        : MStream("ftp://server/game.d64"), _sent(sent), _errorAtEnd(error)
    {
        _size = size;
    }

    bool isOpen() override { return true; }
    bool open(std::ios_base::openmode) override { return true; }
    void close() override {}
    bool seek(uint32_t) override { return false; }
    uint32_t write(const uint8_t *, uint32_t) override { return 0; }

    uint32_t read(uint8_t *buf, uint32_t count) override
    {
        uint32_t chunk = std::min(count, _sent - _position);
        if (chunk == 0)
            _error = _errorAtEnd;
        memset(buf, 'M', chunk);
        _position += chunk;
        return chunk;
    }

private:
    uint32_t _sent;
    uint8_t _errorAtEnd;
};

static long file_size(const std::string &path)
{
    struct stat info;
    return stat(path.c_str(), &info) == 0 ? static_cast<long>(info.st_size) : -1;
}

static void clean_folder()
{
    remove(CACHE_PATH.c_str());
    remove(PART_PATH.c_str());
    rmdir(CACHE_FOLDER);
}

void setUp() { clean_folder(); }
void tearDown() { clean_folder(); }

static bool load_to_card(FakeDownload &source)
{
    return MSession::CachedFile::forSD(CACHE_PATH)->loadFromStream(&source, 0);
}

static void test_whole_file_is_cached()
{
    FakeDownload source(FILE_SIZE, FILE_SIZE);
    TEST_ASSERT_TRUE(load_to_card(source));
    TEST_ASSERT_EQUAL(FILE_SIZE, file_size(CACHE_PATH));
    TEST_ASSERT_EQUAL(-1, file_size(PART_PATH));
}

static void test_broken_off_file_is_not_cached()
{
    FakeDownload source(FILE_SIZE, 3000, EIO);
    TEST_ASSERT_FALSE(load_to_card(source));
    TEST_ASSERT_EQUAL(-1, file_size(CACHE_PATH));
    TEST_ASSERT_EQUAL(-1, file_size(PART_PATH));
}

// Not every protocol sets an error
static void test_short_file_without_error_is_not_cached()
{
    FakeDownload source(FILE_SIZE, 3000);
    TEST_ASSERT_FALSE(load_to_card(source));
    TEST_ASSERT_EQUAL(-1, file_size(CACHE_PATH));
}

static void test_unknown_size_is_cached()
{
    FakeDownload source(0, 3000);
    TEST_ASSERT_TRUE(load_to_card(source));
    TEST_ASSERT_EQUAL(3000, file_size(CACHE_PATH));
}

static void test_unknown_size_with_error_is_not_cached()
{
    FakeDownload source(0, 3000, EIO);
    TEST_ASSERT_FALSE(load_to_card(source));
    TEST_ASSERT_EQUAL(-1, file_size(CACHE_PATH));
}

// A refresh that fails leaves the copy there was, one that works replaces it
static void test_refresh_replaces_only_with_a_whole_file()
{
    FakeDownload old_file(4000, 4000);
    TEST_ASSERT_TRUE(load_to_card(old_file));

    FakeDownload broken(FILE_SIZE, 3000, EIO);
    TEST_ASSERT_FALSE(load_to_card(broken));
    TEST_ASSERT_EQUAL(4000, file_size(CACHE_PATH));

    FakeDownload whole(FILE_SIZE, FILE_SIZE);
    TEST_ASSERT_TRUE(load_to_card(whole));
    TEST_ASSERT_EQUAL(FILE_SIZE, file_size(CACHE_PATH));
}

// #cache=ram
static void test_broken_off_file_is_not_kept_in_memory()
{
    FakeDownload broken(FILE_SIZE, 3000, EIO);
    TEST_ASSERT_FALSE(std::make_shared<MSession::CachedFile>(0u)->loadFromStream(&broken, 0));

    FakeDownload whole(FILE_SIZE, FILE_SIZE);
    TEST_ASSERT_TRUE(std::make_shared<MSession::CachedFile>(0u)->loadFromStream(&whole, 0));
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_whole_file_is_cached);
    RUN_TEST(test_broken_off_file_is_not_cached);
    RUN_TEST(test_short_file_without_error_is_not_cached);
    RUN_TEST(test_unknown_size_is_cached);
    RUN_TEST(test_unknown_size_with_error_is_not_cached);
    RUN_TEST(test_refresh_replaces_only_with_a_whole_file);
    RUN_TEST(test_broken_off_file_is_not_kept_in_memory);
    return UNITY_END();
}
