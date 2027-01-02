// Moving the Roku passwords out of config.json and into the secrets store.
#include <unity.h>

#include <filesystem>
#include <fstream>
#include <string>

#include "config_secrets.h"
#include "mlConfig.h"
#include "secrets.h"

#define CFG_DIR "config_secrets_scratch"

static SecretsStore store(CFG_DIR);

static psram_json parse(const char *text) { return psram_json::parse(text, nullptr, false); }

static std::string stored(const char *serial)
{
    std::string v = "(none)";
    store.get("roku", serial, v);
    return v;
}

static void test_roku_passwords_move(void)
{
    std::filesystem::remove_all(CFG_DIR);
    psram_json root = parse("{\"general\":{\"devicename\":\"ml\"},\"cast\":{\"last_device\":\"tv\",\"roku\":{"
                            "\"AA1\":{\"dev_password\":\"one\"},\"BB2\":{\"dev_password\":\"two\",\"name\":\"den\"}}}}");
    TEST_ASSERT_TRUE(configTakeRokuPasswords(root, store));
    TEST_ASSERT_EQUAL_STRING("one", stored("AA1").c_str());
    TEST_ASSERT_EQUAL_STRING("two", stored("BB2").c_str());
    TEST_ASSERT_TRUE(root == parse("{\"general\":{\"devicename\":\"ml\"},"
                                   "\"cast\":{\"last_device\":\"tv\",\"roku\":{\"BB2\":{\"name\":\"den\"}}}}"));
    TEST_ASSERT_FALSE(configTakeRokuPasswords(root, store));
}

static void test_roku_emptied_objects_go(void)
{
    std::filesystem::remove_all(CFG_DIR);
    psram_json root = parse("{\"cast\":{\"roku\":{\"AA1\":{\"dev_password\":\"one\"}}}}");
    TEST_ASSERT_TRUE(configTakeRokuPasswords(root, store));
    TEST_ASSERT_TRUE(root == parse("{}"));
}

static void test_roku_config_password_wins(void)
{
    std::filesystem::remove_all(CFG_DIR);
    TEST_ASSERT_TRUE(store.set("roku", "AA1", "old"));
    TEST_ASSERT_TRUE(store.set("roku", "CC3", "kept"));
    psram_json root = parse("{\"cast\":{\"roku\":{\"AA1\":{\"dev_password\":\"new\"}}}}");
    TEST_ASSERT_TRUE(configTakeRokuPasswords(root, store));
    TEST_ASSERT_EQUAL_STRING("new", stored("AA1").c_str());
    TEST_ASSERT_EQUAL_STRING("kept", stored("CC3").c_str());
}

static void test_roku_empty_password_is_erased(void)
{
    std::filesystem::remove_all(CFG_DIR);
    TEST_ASSERT_TRUE(store.set("roku", "AA1", "kept"));
    psram_json root = parse("{\"cast\":{\"roku\":{\"AA1\":{\"dev_password\":\"\"},\"BB2\":{\"dev_password\":\"\"}}}}");
    TEST_ASSERT_TRUE(configTakeRokuPasswords(root, store));
    TEST_ASSERT_TRUE(root == parse("{}"));
    TEST_ASSERT_EQUAL_STRING("kept", stored("AA1").c_str());
    TEST_ASSERT_EQUAL_STRING("(none)", stored("BB2").c_str());
}

static void test_roku_failed_store_leaves_config(void)
{
    std::filesystem::remove_all(CFG_DIR);
    std::filesystem::create_directories(CFG_DIR);
    std::ofstream(CFG_DIR "/roku.json") << "{bad";
    const char *text = "{\"cast\":{\"roku\":{\"AA1\":{\"dev_password\":\"one\"},\"BB2\":{\"dev_password\":\"two\"}}}}";
    psram_json root = parse(text);
    TEST_ASSERT_FALSE(configTakeRokuPasswords(root, store));
    TEST_ASSERT_TRUE(root == parse(text));
}

static void test_roku_wrong_shapes_stay(void)
{
    std::filesystem::remove_all(CFG_DIR);
    const char *const texts[] = {
        "null", "7", "\"x\"", "[1]", "{}", "{\"cast\":1}", "{\"cast\":\"x\"}", "{\"cast\":{}}",
        "{\"cast\":{\"roku\":1}}", "{\"cast\":{\"roku\":\"x\"}}", "{\"cast\":{\"roku\":{}}}",
        "{\"cast\":{\"roku\":{\"AA1\":1,\"BB2\":\"x\",\"CC3\":{},\"DD4\":{\"dev_password\":5}}}}",
    };
    for (const char *text : texts)
    {
        psram_json root = parse(text);
        TEST_ASSERT_FALSE_MESSAGE(configTakeRokuPasswords(root, store), text);
        TEST_ASSERT_TRUE_MESSAGE(root == parse(text), text);
    }
    TEST_ASSERT_FALSE(std::filesystem::exists(CFG_DIR));
}

void run_config_secrets_tests(void)
{
    RUN_TEST(test_roku_passwords_move);
    RUN_TEST(test_roku_emptied_objects_go);
    RUN_TEST(test_roku_config_password_wins);
    RUN_TEST(test_roku_empty_password_is_erased);
    RUN_TEST(test_roku_failed_store_leaves_config);
    RUN_TEST(test_roku_wrong_shapes_stay);
    std::filesystem::remove_all(CFG_DIR);
}
