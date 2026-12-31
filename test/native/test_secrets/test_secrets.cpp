#include <unity.h>

#include <cstdio>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <utime.h>

#include "secrets.h"

#define DIR_ "secrets_scratch"
#define FILE_ DIR_ "/sub/wifi.json"
#define TMP_ FILE_ ".tmp"

static SecretsStore store(DIR_ "/sub"); // neither folder exists at first

void setUp(void)
{
    remove(FILE_);
    rmdir(TMP_);
    remove(TMP_);
    rmdir(DIR_ "/sub");
    rmdir(DIR_);
}
void tearDown(void) { setUp(); }

static void put(const std::string &text)
{
    mkdir(DIR_, 0775);
    mkdir(DIR_ "/sub", 0775);
    FILE *f = fopen(FILE_, "wb");
    TEST_ASSERT_NOT_NULL(f);
    fwrite(text.data(), 1, text.size(), f);
    fclose(f);
}

static std::string slurp()
{
    std::string s;
    FILE *f = fopen(FILE_, "rb");
    if (!f) return s;
    for (int c; (c = fgetc(f)) != EOF;) s += (char)c;
    fclose(f);
    return s;
}

static std::string read(const std::string &name)
{
    std::string v;
    TEST_ASSERT_TRUE(store.get("wifi", name, v) == SecretRead::Ok);
    return v;
}

static void test_missing_file(void)
{
    SecretMap m{{"stale", "x"}};
    std::string v;
    TEST_ASSERT_TRUE(store.all("wifi", m) == SecretRead::Missing);
    TEST_ASSERT_TRUE(m.empty());
    TEST_ASSERT_TRUE(store.get("wifi", "home", v) == SecretRead::Missing);
    TEST_ASSERT_TRUE(store.remove("wifi", "home"));
    TEST_ASSERT_TRUE(store.replace("wifi", {}));
    TEST_ASSERT_EQUAL_STRING("", slurp().c_str());
}

static void test_set_get_remove(void)
{
    std::string v;
    TEST_ASSERT_TRUE(store.set("wifi", "home", "one"));
    TEST_ASSERT_TRUE(store.set("wifi", "work", "two"));
    TEST_ASSERT_EQUAL_STRING("one", read("home").c_str());
    TEST_ASSERT_EQUAL_STRING("two", read("work").c_str());
    TEST_ASSERT_TRUE(store.remove("wifi", "home"));
    TEST_ASSERT_TRUE(store.get("wifi", "home", v) == SecretRead::Missing);
    TEST_ASSERT_EQUAL_STRING("two", read("work").c_str());
}

static void test_values_survive(void)
{
    const std::string texts[] = {"he\"llo\\\\x", "caf\xc3\xa9", "\xff\xfe\x01",
                                 std::string(64, 'p'), "hex:41", std::string("a\0b", 3), ""};
    SecretMap in;
    for (const auto &t : texts) in[t] = t;
    TEST_ASSERT_TRUE(store.merge("wifi", in));
    SecretMap out;
    TEST_ASSERT_TRUE(store.all("wifi", out) == SecretRead::Ok);
    TEST_ASSERT_TRUE(in == out);
    for (const auto &t : texts)
        TEST_ASSERT_TRUE(read(t) == t);
}

static void test_damaged_file_is_error_and_kept(void)
{
    const std::string bad[] = {"{bad", "", std::string("{\"a\":\"") + std::string(33000, 'x') + "\"}"};
    for (const auto &text : bad)
    {
        put(text);
        SecretMap m;
        std::string v;
        TEST_ASSERT_TRUE(store.all("wifi", m) == SecretRead::Error);
        TEST_ASSERT_TRUE(store.get("wifi", "a", v) == SecretRead::Error);
        TEST_ASSERT_FALSE(store.set("wifi", "a", "b"));
        TEST_ASSERT_FALSE(store.merge("wifi", {{"a", "b"}}));
        TEST_ASSERT_FALSE(store.replace("wifi", {{"a", "b"}}));
        TEST_ASSERT_FALSE(store.replace("wifi", {}));
        TEST_ASSERT_FALSE(store.remove("wifi", "a"));
        TEST_ASSERT_TRUE(slurp() == text);
    }
}

static void test_wrong_shape_is_error(void)
{
    std::string v;
    put("[1]");
    TEST_ASSERT_TRUE(store.get("wifi", "a", v) == SecretRead::Error);
    put("{\"a\":1,\"b\":\"x\",\"c\":\"hex:4\",\"d\":\"hex:zz\",\"hex:q\":\"y\"}");
    SecretMap m;
    TEST_ASSERT_TRUE(store.all("wifi", m) == SecretRead::Ok);
    TEST_ASSERT_TRUE(m == (SecretMap{{"b", "x"}}));
}

static void test_too_large_is_not_written(void)
{
    TEST_ASSERT_TRUE(store.set("wifi", "a", "old"));
    TEST_ASSERT_FALSE(store.set("wifi", "b", std::string(33000, 'x')));
    TEST_ASSERT_EQUAL_STRING("old", read("a").c_str());
}

static void test_failed_write_keeps_old(void)
{
    TEST_ASSERT_TRUE(store.set("wifi", "a", "old"));
    TEST_ASSERT_EQUAL_INT(0, mkdir(TMP_, 0775));
    TEST_ASSERT_FALSE(store.set("wifi", "a", "new"));
    TEST_ASSERT_EQUAL_STRING("old", read("a").c_str());
}

static void test_replace(void)
{
    TEST_ASSERT_TRUE(store.merge("wifi", {{"a", "1"}, {"b", "2"}}));
    TEST_ASSERT_TRUE(store.replace("wifi", {{"b", "3"}, {"c", "4"}}));
    SecretMap m;
    TEST_ASSERT_TRUE(store.all("wifi", m) == SecretRead::Ok);
    TEST_ASSERT_TRUE(m == (SecretMap{{"b", "3"}, {"c", "4"}}));
}

static void test_no_change_no_write(void)
{
    TEST_ASSERT_TRUE(store.set("wifi", "a", "1"));
    struct utimbuf old = {1000, 1000};
    TEST_ASSERT_EQUAL_INT(0, utime(FILE_, &old));
    TEST_ASSERT_TRUE(store.set("wifi", "a", "1"));
    TEST_ASSERT_TRUE(store.merge("wifi", {{"a", "1"}}));
    TEST_ASSERT_TRUE(store.replace("wifi", {{"a", "1"}}));
    TEST_ASSERT_TRUE(store.remove("wifi", "nobody"));
    struct stat st;
    TEST_ASSERT_EQUAL_INT(0, stat(FILE_, &st));
    TEST_ASSERT_EQUAL_INT(1000, (int)st.st_mtime);
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_missing_file);
    RUN_TEST(test_set_get_remove);
    RUN_TEST(test_values_survive);
    RUN_TEST(test_damaged_file_is_error_and_kept);
    RUN_TEST(test_wrong_shape_is_error);
    RUN_TEST(test_too_large_is_not_written);
    RUN_TEST(test_failed_write_keeps_old);
    RUN_TEST(test_replace);
    RUN_TEST(test_no_change_no_write);
    return UNITY_END();
}
