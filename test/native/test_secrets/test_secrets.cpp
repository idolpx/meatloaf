#include <unity.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <utime.h>

#include "secrets.h"
#include "secrets_move.h"

#define DIR_ "secrets_scratch"
#define FILE_ DIR_ "/sub/wifi.json"
#define TMP_ FILE_ ".tmp"

#define SYS_ "secrets_move_scratch"

static SecretsStore store(DIR_ "/sub"); // neither folder exists at first

extern bool readdirFails; // engine_sources.cpp
extern int movesLeft;

void setUp(void)
{
    readdirFails = false;
    movesLeft = -1;
    remove(FILE_);
    rmdir(TMP_);
    remove(TMP_);
    rmdir(DIR_ "/sub");
    rmdir(DIR_);
    std::filesystem::remove_all(SYS_);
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

// Each key file of older firmware and where it goes, below the system folder.
static const char *const MOVES[][2] = {
    {"airplay.json", "secrets/airplay.json"},
    {"airplay.json.tmp", "secrets/airplay.json.tmp"},
    {"airplay.json.bak", "secrets/airplay.json.bak"},
    {"adbkey", "secrets/adbkey"},
    {"adbkey.tmp", "secrets/adbkey.tmp"},
    {"ssh/id_rsa", "secrets/ssh/id_rsa"},
    {"ssh/known_hosts", "secrets/ssh/known_hosts"},
};

static bool sysHas(const std::string &name) { return std::filesystem::exists(SYS_ "/" + name); }

static void sysPut(const std::string &name, const std::string &text)
{
    std::filesystem::path p = SYS_ "/" + name;
    std::filesystem::create_directories(p.parent_path());
    std::ofstream(p) << text;
}

static void sysCheck(const std::string &name, const std::string &text)
{
    std::ifstream f(SYS_ "/" + name);
    TEST_ASSERT_TRUE_MESSAGE(f.good(), name.c_str());
    std::string got((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    TEST_ASSERT_EQUAL_STRING_MESSAGE(text.c_str(), got.c_str(), name.c_str());
}

static void checkAllMoved(void)
{
    for (const auto &m : MOVES)
    {
        sysCheck(m[1], m[0]); // each file holds its old name
        TEST_ASSERT_FALSE_MESSAGE(sysHas(m[0]), m[0]);
    }
    TEST_ASSERT_TRUE(sysHas("ssh"));
}

static void test_move_all(void)
{
    for (const auto &m : MOVES) sysPut(m[0], m[0]);
    sysPut("config.json", "{}");
    sysPut("ssh/sub/file", "x");
    TEST_ASSERT_TRUE(secretsMoveFiles(SYS_));
    checkAllMoved();
    sysCheck("config.json", "{}");
    sysCheck("ssh/sub/file", "x");
}

static void test_move_twice(void)
{
    for (const auto &m : MOVES) sysPut(m[0], m[0]);
    TEST_ASSERT_TRUE(secretsMoveFiles(SYS_));
    TEST_ASSERT_TRUE(secretsMoveFiles(SYS_));
    checkAllMoved();
}

static void test_existing_key_file_wins(void)
{
    sysPut("secrets/adbkey", "new");
    sysPut("adbkey", "old");
    sysPut("secrets/airplay.json", "new");
    sysPut("airplay.json", "old");
    sysPut("airplay.json.bak", "old bak");
    TEST_ASSERT_TRUE(secretsMoveFiles(SYS_));
    sysCheck("secrets/adbkey", "new");
    sysCheck("adbkey", "old");
    sysCheck("secrets/airplay.json", "new");
    sysCheck("airplay.json", "old");
    sysCheck("airplay.json.bak", "old bak"); // stays with its store
    TEST_ASSERT_FALSE(sysHas("secrets/airplay.json.bak"));
}

static void test_existing_leftover_stays(void)
{
    sysPut("airplay.json", "old");
    sysPut("airplay.json.bak", "old bak");
    sysPut("secrets/airplay.json.bak", "new bak");
    TEST_ASSERT_TRUE(secretsMoveFiles(SYS_));
    sysCheck("secrets/airplay.json", "old");
    sysCheck("secrets/airplay.json.bak", "new bak");
    sysCheck("airplay.json.bak", "old bak");
}

static void test_dropped_ssh_key_replaces(void)
{
    sysPut("secrets/ssh/id_rsa", "old");
    sysPut("secrets/ssh/known_hosts", "kept");
    sysPut("ssh/id_rsa", "dropped");
    sysPut("ssh/known_hosts", "stale");
    TEST_ASSERT_TRUE(secretsMoveFiles(SYS_));
    sysCheck("secrets/ssh/id_rsa", "dropped");
    sysCheck("secrets/ssh/known_hosts", "kept");
    TEST_ASSERT_FALSE(sysHas("ssh/id_rsa"));
    TEST_ASSERT_FALSE(sysHas("ssh/known_hosts"));
}

// libssh offers <key>.pub first, so an old one must not outlive its key.
static void test_dropped_ssh_key_drops_old_pub(void)
{
    sysPut("secrets/ssh/id_rsa", "old");
    sysPut("secrets/ssh/id_rsa.pub", "old pub");
    sysPut("secrets/ssh/id_ecdsa.pub", "lone pub");
    sysPut("ssh/id_rsa", "dropped");
    sysPut("ssh/id_ecdsa", "new key"); // the old key was deleted first
    TEST_ASSERT_TRUE(secretsMoveFiles(SYS_));
    sysCheck("secrets/ssh/id_rsa", "dropped");
    TEST_ASSERT_FALSE(sysHas("secrets/ssh/id_rsa.pub"));
    sysCheck("secrets/ssh/id_ecdsa", "new key");
    TEST_ASSERT_FALSE(sysHas("secrets/ssh/id_ecdsa.pub"));
}

static void test_dropped_ssh_key_and_pub(void)
{
    sysPut("secrets/ssh/id_rsa", "old");
    sysPut("secrets/ssh/id_rsa.pub", "old pub");
    sysPut("ssh/id_rsa", "dropped");
    sysPut("ssh/id_rsa.pub", "dropped pub");
    TEST_ASSERT_TRUE(secretsMoveFiles(SYS_));
    sysCheck("secrets/ssh/id_rsa", "dropped");
    sysCheck("secrets/ssh/id_rsa.pub", "dropped pub");
}

// The same with the old key deleted first.
static void test_dropped_ssh_key_and_pub_over_old_pub(void)
{
    sysPut("secrets/ssh/id_rsa.pub", "old pub");
    sysPut("ssh/id_rsa", "dropped");
    sysPut("ssh/id_rsa.pub", "dropped pub");
    TEST_ASSERT_TRUE(secretsMoveFiles(SYS_));
    sysCheck("secrets/ssh/id_rsa", "dropped");
    sysCheck("secrets/ssh/id_rsa.pub", "dropped pub");
}

static void test_dropped_pub_alone(void)
{
    sysPut("secrets/ssh/id_rsa", "key");
    sysPut("secrets/ssh/id_rsa.pub", "old pub");
    sysPut("ssh/id_rsa.pub", "dropped pub");
    TEST_ASSERT_TRUE(secretsMoveFiles(SYS_));
    sysCheck("secrets/ssh/id_rsa", "key");
    sysCheck("secrets/ssh/id_rsa.pub", "dropped pub");
}

// Power lost after every step, with and without a dropped .pub.
static void test_replaced_ssh_key_power_cut(void)
{
    for (bool pub : {false, true})
        for (int steps = 0; steps < 4; steps++)
        {
            setUp();
            sysPut("secrets/ssh/id_rsa", "old");
            sysPut("secrets/ssh/id_rsa.pub", "old pub");
            sysPut("ssh/id_rsa", "dropped");
            if (pub) sysPut("ssh/id_rsa.pub", "dropped pub");
            movesLeft = steps;
            TEST_ASSERT_EQUAL(steps >= (pub ? 3 : 2), secretsMoveFiles(SYS_));
            if (sysHas("ssh/id_rsa")) sysCheck("secrets/ssh/id_rsa", "old");
            else if (sysHas("secrets/ssh/id_rsa.pub")) sysCheck("secrets/ssh/id_rsa.pub", "dropped pub");
            movesLeft = -1;
            TEST_ASSERT_TRUE(secretsMoveFiles(SYS_));
            sysCheck("secrets/ssh/id_rsa", "dropped");
            if (pub) sysCheck("secrets/ssh/id_rsa.pub", "dropped pub");
            else TEST_ASSERT_FALSE(sysHas("secrets/ssh/id_rsa.pub"));
        }
}

static void test_dot_files_stay(void)
{
    sysPut("ssh/._id_rsa", "finder");
    sysPut("ssh/.DS_Store", "finder");
    sysPut("ssh/id_rsa", "key");
    TEST_ASSERT_TRUE(secretsMoveFiles(SYS_));
    sysCheck("secrets/ssh/id_rsa", "key");
    sysCheck("ssh/._id_rsa", "finder");
    sysCheck("ssh/.DS_Store", "finder");
    TEST_ASSERT_FALSE(sysHas("secrets/ssh/._id_rsa"));
    TEST_ASSERT_FALSE(sysHas("secrets/ssh/.DS_Store"));
}

// A link to itself cannot be looked at (ELOOP).
static void loopAt(const std::string &name)
{
    std::filesystem::path p = SYS_ "/" + name;
    std::filesystem::create_directories(p.parent_path());
    TEST_ASSERT_EQUAL_INT(0, symlink(p.filename().c_str(), p.c_str()));
}

static void test_unreadable_is_a_failure(void)
{
    const char *const both[][2] = {{"adbkey", "secrets/adbkey"},
                                   {"adbkey.tmp", "secrets/adbkey.tmp"},
                                   {"ssh/id_rsa", "secrets/ssh/id_rsa"},
                                   {"ssh/known_hosts", "secrets/ssh/known_hosts"}};
    for (const auto &m : both)
    {
        setUp();
        sysPut(m[0], "old");
        loopAt(m[1]);
        TEST_ASSERT_FALSE_MESSAGE(secretsMoveFiles(SYS_), m[1]);
        sysCheck(m[0], "old");

        setUp();
        loopAt(m[0]);
        TEST_ASSERT_FALSE_MESSAGE(secretsMoveFiles(SYS_), m[0]);
        TEST_ASSERT_FALSE_MESSAGE(sysHas(m[1]), m[1]);
    }
}

static void test_failed_listing_is_a_failure(void)
{
    sysPut("ssh/id_rsa", "key");
    readdirFails = true;
    TEST_ASSERT_FALSE(secretsMoveFiles(SYS_));
    sysCheck("ssh/id_rsa", "key");
}

// What a power cut during an upload leaves on LittleFS.
static void test_empty_ssh_key_does_not_replace(void)
{
    sysPut("secrets/ssh/id_rsa", "good");
    sysPut("ssh/id_rsa", "");
    TEST_ASSERT_TRUE(secretsMoveFiles(SYS_));
    sysCheck("secrets/ssh/id_rsa", "good");
}

static void test_move_resumes(void)
{
    const size_t count = sizeof(MOVES) / sizeof(*MOVES);
    for (size_t n = 0; n <= count; n++)
    {
        setUp();
        mkdir(SYS_, 0775);
        mkdir(SYS_ "/ssh", 0775);
        for (size_t i = 0; i < count; i++) sysPut(MOVES[i][i < n], MOVES[i][0]);
        TEST_ASSERT_TRUE(secretsMoveFiles(SYS_));
        checkAllMoved();
    }
}

static void test_nothing_to_move(void)
{
    mkdir(SYS_, 0775);
    TEST_ASSERT_TRUE(secretsMoveFiles(SYS_));
    TEST_ASSERT_TRUE(std::filesystem::is_directory(SYS_ "/secrets/ssh"));
}

static void test_failed_move_keeps_the_file(void)
{
    sysPut("ssh/id_rsa", "key");
    sysPut("ssh/id_ecdsa", "key2");
    sysPut("secrets/ssh/id_rsa/x", "in the way");
    TEST_ASSERT_FALSE(secretsMoveFiles(SYS_));
    sysCheck("ssh/id_rsa", "key");
    sysCheck("secrets/ssh/id_ecdsa", "key2"); // the others still move

    setUp();
    sysPut("adbkey", "key");
    sysPut("secrets", "not a folder");
    TEST_ASSERT_FALSE(secretsMoveFiles(SYS_));
    sysCheck("adbkey", "key");
}

void run_wifi_secrets_tests(void); // test_wifi_secrets.cpp
void run_config_secrets_tests(void); // test_config_secrets.cpp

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
    RUN_TEST(test_move_all);
    RUN_TEST(test_move_twice);
    RUN_TEST(test_existing_key_file_wins);
    RUN_TEST(test_existing_leftover_stays);
    RUN_TEST(test_dropped_ssh_key_replaces);
    RUN_TEST(test_dropped_ssh_key_drops_old_pub);
    RUN_TEST(test_dropped_ssh_key_and_pub);
    RUN_TEST(test_dropped_ssh_key_and_pub_over_old_pub);
    RUN_TEST(test_dropped_pub_alone);
    RUN_TEST(test_replaced_ssh_key_power_cut);
    RUN_TEST(test_dot_files_stay);
    RUN_TEST(test_unreadable_is_a_failure);
    RUN_TEST(test_failed_listing_is_a_failure);
    RUN_TEST(test_empty_ssh_key_does_not_replace);
    RUN_TEST(test_move_resumes);
    RUN_TEST(test_nothing_to_move);
    RUN_TEST(test_failed_move_keeps_the_file);
    run_wifi_secrets_tests();
    run_config_secrets_tests();
    return UNITY_END();
}
