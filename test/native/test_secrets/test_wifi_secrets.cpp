// Wi-Fi passwords: out of config.ini into the store, and back into the list.
#include <unity.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "../../../lib/config/wifi_secrets.h"

#define DIR_ "wifi_secrets_scratch"
#define FILE_ DIR_ "/wifi.json"

static SecretsStore store(DIR_);

static void clean() { std::filesystem::remove_all(DIR_); }

static void damage()
{
    std::filesystem::create_directory(DIR_);
    std::ofstream(FILE_, std::ios::binary) << "{\"home\":";
}

static std::string slurp()
{
    std::ifstream f(FILE_, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}

static void checkStore(const SecretMap &expected)
{
    SecretMap m;
    TEST_ASSERT_TRUE(store.all("wifi", m) != SecretRead::Error);
    TEST_ASSERT_TRUE(m == expected);
}

static void checkTake(WifiTake expected, std::vector<WifiSecret> nets, const std::vector<WifiSecret> &flash = {})
{
    TEST_ASSERT_EQUAL((int)expected, (int)wifiSecretsTake(store, nets, flash));
}

static void test_take_moves_typed_password(void)
{
    clean();
    std::string pw = "pw1";
    checkTake(WifiTake::Moved, {{"home", &pw}});
    checkStore({{"home", "pw1"}});
    TEST_ASSERT_EQUAL_STRING("pw1", pw.c_str());
    checkTake(WifiTake::Moved, {{"home", &pw}}); // already stored, but still in the file
}

static void test_take_fills_from_store(void)
{
    clean();
    std::string pw;
    store.set("wifi", "home", "pw1");
    checkTake(WifiTake::Unchanged, {{"home", &pw}});
    TEST_ASSERT_EQUAL_STRING("pw1", pw.c_str());
}

static void test_typed_password_wins(void)
{
    clean();
    std::string pw = "new", other;
    store.merge("wifi", {{"home", "old"}, {"work", "w"}});
    checkTake(WifiTake::Moved, {{"home", &pw}, {"work", &other}});
    checkStore({{"home", "new"}, {"work", "w"}});
    TEST_ASSERT_EQUAL_STRING("w", other.c_str());
}

static void test_current_and_stored_same_ssid(void)
{
    clean();
    std::string current = "new", slot = "old";
    checkTake(WifiTake::Moved, {{"home", &current}, {"home", &slot}});
    checkStore({{"home", "new"}});
    TEST_ASSERT_EQUAL_STRING("new", current.c_str());
    TEST_ASSERT_EQUAL_STRING("new", slot.c_str());
}

static void test_open_network(void)
{
    clean();
    std::string pw;
    checkTake(WifiTake::Unchanged, {{"cafe", &pw}});
    TEST_ASSERT_EQUAL_STRING("", pw.c_str());
    TEST_ASSERT_TRUE(wifiSecretsPut(store, {{"cafe", &pw}}, false));
    TEST_ASSERT_FALSE(std::filesystem::exists(FILE_));

    // one that had a password loses it
    store.set("wifi", "cafe", "old");
    TEST_ASSERT_TRUE(wifiSecretsPut(store, {{"cafe", &pw}}, false));
    checkStore({});
}

static void test_take_store_error(void)
{
    clean();
    damage();
    std::string pw = "pw1", other;
    checkTake(WifiTake::Failed, {{"home", &pw}, {"work", &other}});
    TEST_ASSERT_EQUAL_STRING("pw1", pw.c_str());
    TEST_ASSERT_EQUAL_STRING("", other.c_str());
    TEST_ASSERT_EQUAL_STRING("{\"home\":", slurp().c_str());
}

static void test_take_store_error_without_typed_password(void)
{
    clean();
    damage();
    std::string pw;
    checkTake(WifiTake::Failed, {{"home", &pw}});
    TEST_ASSERT_EQUAL_STRING("", pw.c_str());
}

// Readable, but the new password cannot be written.
static void test_take_write_error(void)
{
    clean();
    store.set("wifi", "work", "w");
    std::filesystem::create_directory(FILE_ ".tmp");
    std::string pw = "pw1", other;
    checkTake(WifiTake::Failed, {{"home", &pw}, {"work", &other}});
    TEST_ASSERT_EQUAL_STRING("pw1", pw.c_str());
    TEST_ASSERT_EQUAL_STRING("w", other.c_str());
    TEST_ASSERT_FALSE(wifiSecretsPut(store, {{"home", &pw}, {"work", &other}}, true));
}

// The card lists the network without its password: another board already took it off.
static void test_flash_password_is_stored(void)
{
    clean();
    std::string pw, home = "pw1", work = "w";
    checkTake(WifiTake::Moved, {{"home", &pw}}, {{"home", &home}, {"work", &work}});
    checkStore({{"home", "pw1"}, {"work", "w"}}); // work is not on the card
    TEST_ASSERT_EQUAL_STRING("pw1", pw.c_str());
}

static void test_flash_password_comes_last(void)
{
    clean();
    std::string typed = "typed", pw, old1 = "old1", old2 = "old2";
    store.set("wifi", "work", "stored");
    checkTake(WifiTake::Moved, {{"home", &typed}, {"work", &pw}}, {{"home", &old1}, {"work", &old2}});
    checkStore({{"home", "typed"}, {"work", "stored"}});
    TEST_ASSERT_EQUAL_STRING("typed", typed.c_str());
    TEST_ASSERT_EQUAL_STRING("stored", pw.c_str());
}

// Nothing to store, but the file on flash still has to be cleaned.
static void test_flash_password_already_stored(void)
{
    clean();
    std::string pw, old = "old", none;
    store.set("wifi", "home", "pw1");
    checkTake(WifiTake::Moved, {{"home", &pw}}, {{"home", &old}});
    checkStore({{"home", "pw1"}});
    pw = "";
    checkTake(WifiTake::Unchanged, {{"home", &pw}}, {{"home", &none}});
}

// Not stored: the caller must leave flash alone, and Wi-Fi still connects.
static void test_flash_password_store_error(void)
{
    clean();
    damage();
    std::string typed = "typed", pw, old1 = "old1", old2 = "old2";
    checkTake(WifiTake::Failed, {{"home", &typed}, {"work", &pw}}, {{"home", &old1}, {"work", &old2}});
    TEST_ASSERT_EQUAL_STRING("typed", typed.c_str());
    TEST_ASSERT_EQUAL_STRING("old2", pw.c_str());
    TEST_ASSERT_EQUAL_STRING("{\"home\":", slurp().c_str());

    clean();
    std::filesystem::create_directories(FILE_ ".tmp"); // cannot be written
    pw = "";
    checkTake(WifiTake::Failed, {{"work", &pw}}, {{"work", &old2}});
    TEST_ASSERT_EQUAL_STRING("old2", pw.c_str());
}

static void test_put_drops_removed_networks(void)
{
    clean();
    std::string a = "1";
    store.merge("wifi", {{"a", "1"}, {"b", "2"}});
    TEST_ASSERT_TRUE(wifiSecretsPut(store, {{"a", &a}}, false));
    checkStore({{"a", "1"}});
}

static void test_put_same_ssid_first_wins(void)
{
    clean();
    std::string current = "new", slot = "old";
    TEST_ASSERT_TRUE(wifiSecretsPut(store, {{"home", &current}, {"home", &slot}}, false));
    checkStore({{"home", "new"}});
}

static void test_put_after_read_error_keeps_store(void)
{
    for (bool keep_unknown : {false, true})
    {
        clean();
        damage();
        std::string pw;
        TEST_ASSERT_FALSE(wifiSecretsPut(store, {{"a", &pw}}, keep_unknown));
        TEST_ASSERT_EQUAL_STRING("{\"home\":", slurp().c_str());
    }
}

static void test_put_keeps_unknown_password(void)
{
    clean();
    std::string unknown, typed = "new";
    store.merge("wifi", {{"home", "pw1"}, {"work", "old"}, {"gone", "x"}});
    TEST_ASSERT_TRUE(wifiSecretsPut(store, {{"home", &unknown}, {"work", &typed}, {"cafe", &unknown}}, true));
    checkStore({{"home", "pw1"}, {"work", "new"}});
}

void run_wifi_secrets_tests(void)
{
    RUN_TEST(test_take_moves_typed_password);
    RUN_TEST(test_take_fills_from_store);
    RUN_TEST(test_typed_password_wins);
    RUN_TEST(test_current_and_stored_same_ssid);
    RUN_TEST(test_open_network);
    RUN_TEST(test_take_store_error);
    RUN_TEST(test_take_store_error_without_typed_password);
    RUN_TEST(test_take_write_error);
    RUN_TEST(test_flash_password_is_stored);
    RUN_TEST(test_flash_password_comes_last);
    RUN_TEST(test_flash_password_already_stored);
    RUN_TEST(test_flash_password_store_error);
    RUN_TEST(test_put_drops_removed_networks);
    RUN_TEST(test_put_same_ssid_first_wins);
    RUN_TEST(test_put_after_read_error_keeps_store);
    RUN_TEST(test_put_keeps_unknown_password);
    clean();
}
