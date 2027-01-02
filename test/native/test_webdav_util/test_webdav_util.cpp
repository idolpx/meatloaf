// Native tests for lib/www/webdav/dav_util: byte ranges, ISO 8601 dates,
// WebDAV client detection, lock timeouts/tokens and the lock table. And
// body_capture: ending the input of a connection.
#include <unity.h>
#include <string>
#include "../../../lib/www/webdav/dav_util.h"
#include "../../../lib/www/webdav/body_capture.h"
#include "../../../lib/meatloaf/service/cast/cast_adb.h"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <cstdio>
#include <sys/stat.h>
#include <unistd.h>

using namespace WebDav;

// A scratch folder for the folder move checks. The "#" is part of its name.
static const std::string SCRATCH = "test_webdav_util#scratch";

static std::string scratchFile(const char *key)
{
    return SCRATCH + (key + 5);   // "/.sys/adbkey" -> "<scratch>/adbkey"
}

static void touch(const std::string &path)
{
    FILE *f = fopen(path.c_str(), "w");
    TEST_ASSERT_NOT_NULL(f);
    fclose(f);
}

extern std::string flashRoot;   // engine_sources.cpp

// Parents before children, so that tearDown() can remove them backwards.
static const char *SECRET_PATHS[] = {
    "/.sys", "/.sys/secrets", "/.sys/secrets/ai.json",
    "/secrets", "/secrets/ai.json",
};

static void makeSecrets()
{
    mkdir(SCRATCH.c_str(), 0755);
    for (const char *p : SECRET_PATHS)
    {
        std::string path = SCRATCH + p;
        if (path.find(".json") == std::string::npos)
            TEST_ASSERT_EQUAL_INT_MESSAGE(0, mkdir(path.c_str(), 0755), p);
        else
            touch(path);
    }
}

void setUp() {}
void tearDown()
{
    flashRoot.clear();
    for (int i = sizeof(SECRET_PATHS) / sizeof(*SECRET_PATHS) - 1; i >= 0; i--)
        remove((SCRATCH + SECRET_PATHS[i]).c_str());
    for (const char *key : PRIVATE_KEY_FILES)
        remove(scratchFile(key).c_str());
    remove((SCRATCH + "/config.json").c_str());
    remove((SCRATCH + "/.sys/adbkey").c_str());
    rmdir((SCRATCH + "/.sys").c_str());
    rmdir(SCRATCH.c_str());
}

static void test_range_basic()
{
    ByteRange r;
    TEST_ASSERT(parseRange("bytes=0-0", 10, r) == RangeResult::Satisfiable);
    TEST_ASSERT_EQUAL_UINT64(0, r.first);
    TEST_ASSERT_EQUAL_UINT64(0, r.last);
    TEST_ASSERT(parseRange("bytes=2-", 10, r) == RangeResult::Satisfiable);
    TEST_ASSERT_EQUAL_UINT64(2, r.first);
    TEST_ASSERT_EQUAL_UINT64(9, r.last);
    TEST_ASSERT(parseRange("bytes=-3", 10, r) == RangeResult::Satisfiable);
    TEST_ASSERT_EQUAL_UINT64(7, r.first);
    TEST_ASSERT_EQUAL_UINT64(9, r.last);
    TEST_ASSERT(parseRange("bytes=5-100", 10, r) == RangeResult::Satisfiable);
    TEST_ASSERT_EQUAL_UINT64(5, r.first);
    TEST_ASSERT_EQUAL_UINT64(9, r.last);
    TEST_ASSERT(parseRange("bytes=-30", 10, r) == RangeResult::Satisfiable);
    TEST_ASSERT_EQUAL_UINT64(0, r.first);
}

static void test_range_edges()
{
    ByteRange r;
    TEST_ASSERT(parseRange("bytes=10-", 10, r) == RangeResult::Unsatisfiable);
    TEST_ASSERT(parseRange("bytes=-0", 10, r) == RangeResult::Unsatisfiable);
    TEST_ASSERT(parseRange("bytes=0-", 0, r) == RangeResult::Unsatisfiable);
    TEST_ASSERT(parseRange("bytes=5-2", 10, r) == RangeResult::None);
    TEST_ASSERT(parseRange("", 10, r) == RangeResult::None);
    TEST_ASSERT(parseRange("items=0-1", 10, r) == RangeResult::None);
    TEST_ASSERT(parseRange("bytes=x-1", 10, r) == RangeResult::None);
    TEST_ASSERT(parseRange("bytes=0-1,4-5", 10, r) == RangeResult::Whole);
}

static void test_iso8601()
{
    TEST_ASSERT_EQUAL_STRING("1970-01-01T00:00:00Z", formatISO8601(0).c_str());
    TEST_ASSERT_EQUAL_STRING("2026-11-28T13:33:57Z", formatISO8601(1795872837).c_str());
}

static void test_dav_client()
{
    TEST_ASSERT_TRUE(isDavClient("WebDAVFS/3.0.0 (03008000) Darwin/22.6.0", ""));
    TEST_ASSERT_TRUE(isDavClient("Microsoft-WebDAV-MiniRedir/10.0.19045", ""));
    TEST_ASSERT_TRUE(isDavClient("litmus/0.13 neon/0.32", ""));
    TEST_ASSERT_TRUE(isDavClient("Mozilla/5.0", "f"));
    TEST_ASSERT_TRUE(isDavClient("Mozilla/5.0", "F"));
    TEST_ASSERT_FALSE(isDavClient("Mozilla/5.0 (Macintosh) Safari/605", ""));
    TEST_ASSERT_FALSE(isDavClient("", "t"));
}

static void test_timeout()
{
    TEST_ASSERT_EQUAL_UINT32(600, parseLockTimeout(""));
    TEST_ASSERT_EQUAL_UINT32(120, parseLockTimeout("Second-120"));
    TEST_ASSERT_EQUAL_UINT32(3600, parseLockTimeout("Infinite, Second-4100000000"));
    TEST_ASSERT_EQUAL_UINT32(3600, parseLockTimeout("Second-99999"));
    TEST_ASSERT_EQUAL_UINT32(600, parseLockTimeout("Second-abc"));
}

static void test_extract_token()
{
    TEST_ASSERT_EQUAL_STRING("opaquelocktoken:abc", extractLockToken("(<opaquelocktoken:abc>)").c_str());
    TEST_ASSERT_EQUAL_STRING("opaquelocktoken:abc", extractLockToken("<opaquelocktoken:abc>").c_str());
    TEST_ASSERT_EQUAL_STRING("opaquelocktoken:abc",
        extractLockToken("<http://h/sd/a> (<opaquelocktoken:abc>)").c_str());
    TEST_ASSERT_EQUAL_STRING("", extractLockToken("(Not <DAV:no-lock>)").c_str());
}

static uint32_t counter = 0;
static uint32_t next_rand() { return ++counter * 0x9E3779B9u; }

static void test_lock_cycle()
{
    LockTable t(32, next_rand);
    const time_t now = 1000;
    std::string tok, tok2;
    TEST_ASSERT(t.acquire("/sd/a", false, "me", 600, now, tok) == LockTable::Status::Ok);
    TEST_ASSERT_EQUAL(0, tok.rfind("opaquelocktoken:", 0));
    TEST_ASSERT_EQUAL(16 + 36, tok.size());
    TEST_ASSERT(t.acquire("/sd/a", false, "you", 600, now, tok2) == LockTable::Status::Conflict);
    TEST_ASSERT_TRUE(t.blocks("/sd/a", "", now));
    TEST_ASSERT_FALSE(t.blocks("/sd/a", "(<" + tok + ">)", now));
    TEST_ASSERT_FALSE(t.blocks("/sd/b", "", now));
    TEST_ASSERT(t.refresh(tok, 600, now + 500) == LockTable::Status::Ok);
    TEST_ASSERT_TRUE(t.blocks("/sd/a", "", now + 1000));
    TEST_ASSERT_FALSE(t.blocks("/sd/a", "", now + 1101));   // expired
    TEST_ASSERT(t.acquire("/sd/a", false, "me", 600, now, tok) == LockTable::Status::Ok);
    TEST_ASSERT(t.release("/sd/a", "opaquelocktoken:nope", now) == LockTable::Status::NotFound);
    TEST_ASSERT(t.release("/sd/a", tok, now) == LockTable::Status::Ok);
    TEST_ASSERT_TRUE(t.covering("/sd/a", now).empty());
    TEST_ASSERT(t.refresh("opaquelocktoken:nope", 600, now) == LockTable::Status::NotFound);
}

static void test_lock_tokens_unique()
{
    LockTable t(32, next_rand);
    std::string a, b;
    TEST_ASSERT(t.acquire("/sd/a", false, "", 600, 0, a) == LockTable::Status::Ok);
    TEST_ASSERT(t.acquire("/sd/b", false, "", 600, 0, b) == LockTable::Status::Ok);
    TEST_ASSERT_TRUE(a != b);
    std::vector<Lock> found = t.covering("/sd/a", 0);
    TEST_ASSERT_EQUAL(1, found.size());
    TEST_ASSERT_EQUAL_STRING(a.c_str(), found[0].token.c_str());
}

static void test_lock_deep_and_capacity()
{
    LockTable t(2, next_rand);
    std::string tok, x;
    TEST_ASSERT(t.acquire("/sd/dir", true, "", 600, 0, tok) == LockTable::Status::Ok);
    TEST_ASSERT_TRUE(t.blocks("/sd/dir/x", "", 0));
    TEST_ASSERT_FALSE(t.blocks("/sd/dirx", "", 0));
    TEST_ASSERT(t.acquire("/sd/dir/y", false, "", 600, 0, x) == LockTable::Status::Conflict);
    TEST_ASSERT(t.acquire("/sd/b", false, "", 100, 0, x) == LockTable::Status::Ok);
    TEST_ASSERT(t.acquire("/sd/c", false, "", 600, 0, x) == LockTable::Status::Full);
    TEST_ASSERT(t.acquire("/sd/c", false, "", 600, 101, x) == LockTable::Status::Ok); // /sd/b expired
}

static void test_lock_shared()
{
    LockTable t(32, next_rand);
    std::string a, b, c;
    TEST_ASSERT(t.acquire("/sd/s", false, "", 600, 0, a, true) == LockTable::Status::Ok);
    TEST_ASSERT(t.acquire("/sd/s", false, "", 600, 0, b, true) == LockTable::Status::Ok);   // shared + shared
    TEST_ASSERT(t.acquire("/sd/s", false, "", 600, 0, c, false) == LockTable::Status::Conflict); // exclusive vs shared
    TEST_ASSERT_EQUAL(2, t.covering("/sd/s", 0).size());   // both are reported
    TEST_ASSERT_TRUE(t.covering("/sd/s", 0)[0].shared);
    // a shared lock still blocks writers that hold none of the tokens
    TEST_ASSERT_TRUE(t.blocks("/sd/s", "", 0));
    TEST_ASSERT_FALSE(t.blocks("/sd/s", "(<" + b + ">)", 0));
    std::string x;
    TEST_ASSERT(t.acquire("/sd/e", false, "", 600, 0, x) == LockTable::Status::Ok);
    TEST_ASSERT(t.acquire("/sd/e", false, "", 600, 0, c, true) == LockTable::Status::Conflict); // shared vs exclusive
}

static void test_lock_find_token_and_covering()
{
    LockTable t(32, next_rand);
    std::string tok;
    TEST_ASSERT(t.acquire("/sd/coll", true, "", 600, 0, tok) == LockTable::Status::Ok);
    const Lock *l = t.findToken(tok, 0);
    TEST_ASSERT_NOT_NULL(l);
    TEST_ASSERT_EQUAL_STRING("/sd/coll", l->path.c_str());
    TEST_ASSERT_NULL(t.findToken("opaquelocktoken:nope", 0));
    TEST_ASSERT_TRUE(t.tokenCovers(tok, "/sd/coll/file.txt", 0));
    TEST_ASSERT_FALSE(t.tokenCovers(tok, "/sd/other", 0));
    TEST_ASSERT_EQUAL(1, t.covering("/sd/coll/file.txt", 0).size());
    TEST_ASSERT_TRUE(t.covering("/sd/other", 0).empty());
    TEST_ASSERT_FALSE(t.tokenCovers("opaquelocktoken:nope", "/sd/coll", 0));
}

static void test_xml_well_formed()
{
    TEST_ASSERT_TRUE(xmlWellFormed(""));
    TEST_ASSERT_TRUE(xmlWellFormed("<?xml version=\"1.0\"?><D:propfind xmlns:D=\"DAV:\"><D:allprop/></D:propfind>"));
    TEST_ASSERT_TRUE(xmlWellFormed("<propfind xmlns=\"DAV:\"><prop><getetag/></prop></propfind>"));
    TEST_ASSERT_FALSE(xmlWellFormed("<foo>"));                                     // unclosed
    TEST_ASSERT_FALSE(xmlWellFormed("<D:propfind xmlns:D=\"DAV:\"></D:prop>"));     // mismatched close
    TEST_ASSERT_FALSE(xmlWellFormed("<D:propfind><D:allprop/></D:propfind>"));      // undeclared prefix
    TEST_ASSERT_FALSE(xmlWellFormed("<D:propfind xmlns:D=\"\"><D:allprop/></D:propfind>")); // empty prefix binding
    TEST_ASSERT_FALSE(xmlWellFormed("plain text"));
}

// RFC 4918 10.4 If-header evaluation: lists are ORed, conditions in a list
// ANDed, Not negates, DAV:no-lock is never a held token.
static void test_if_header()
{
    auto held = [](const std::string &, const std::string &token) { return token == "opaquelocktoken:good"; };
    auto etag = [](const std::string &) { return std::string("ABC123"); };
    TEST_ASSERT_TRUE(evalIfHeader("(<opaquelocktoken:good>)", held, etag));
    TEST_ASSERT_FALSE(evalIfHeader("(<opaquelocktoken:bad>)", held, etag));
    TEST_ASSERT_FALSE(evalIfHeader("(<DAV:no-lock>)", held, etag));
    TEST_ASSERT_TRUE(evalIfHeader("(Not <DAV:no-lock>)", held, etag));
    TEST_ASSERT_TRUE(evalIfHeader("(<opaquelocktoken:good> [ABC123])", held, etag));
    TEST_ASSERT_TRUE(evalIfHeader("(<opaquelocktoken:good> [\"ABC123\"])", held, etag));   // quoted etag
    TEST_ASSERT_FALSE(evalIfHeader("(<opaquelocktoken:good> [WRONG])", held, etag));
    // litmus fail_complex_cond_put: both lists false
    TEST_ASSERT_FALSE(evalIfHeader("(<opaquelocktoken:good> [WRONG]) (Not <DAV:no-lock> [WRONG])", held, etag));
    // OR across lists
    TEST_ASSERT_TRUE(evalIfHeader("(<opaquelocktoken:bad>) (<opaquelocktoken:good>)", held, etag));
    TEST_ASSERT_TRUE(evalIfHeader("", held, etag));   // no header: no precondition
}

// A resource tag says what the lists after it are about; without one a list is
// about the request URI ("").
static void test_if_header_resource_tags()
{
    auto held = [](const std::string &resource, const std::string &token) {
        return resource == "http://h/sd/b" && token == "opaquelocktoken:b";
    };
    auto etag = [](const std::string &resource) {
        return std::string(resource.empty() ? "REQ" : "OTHER");
    };
    TEST_ASSERT_TRUE(evalIfHeader("<http://h/sd/b> (<opaquelocktoken:b>)", held, etag));
    TEST_ASSERT_FALSE(evalIfHeader("(<opaquelocktoken:b>)", held, etag));
    TEST_ASSERT_FALSE(evalIfHeader("<http://h/sd/a> (<opaquelocktoken:b>)", held, etag));
    TEST_ASSERT_TRUE(evalIfHeader("([REQ])", held, etag));
    TEST_ASSERT_TRUE(evalIfHeader("<http://h/sd/a> ([OTHER])", held, etag));
    TEST_ASSERT_FALSE(evalIfHeader("<http://h/sd/a> ([REQ])", held, etag));
    // the tag holds for every list up to the next one
    TEST_ASSERT_TRUE(evalIfHeader("<http://h/sd/a> ([X]) <http://h/sd/b> ([X]) (<opaquelocktoken:b>)",
                                  held, etag));
}

// A token in the If header must match EXACTLY: a corrupted token that merely
// contains the real one (litmus cond_put_corrupt_token) does not unlock.
static void test_lock_token_exact_match()
{
    LockTable t(32, next_rand);
    std::string tok;
    TEST_ASSERT(t.acquire("/sd/x", false, "", 600, 0, tok) == LockTable::Status::Ok);
    TEST_ASSERT_TRUE(t.blocks("/sd/x", "(<" + tok + "x>) (Not <DAV:no-lock>)", 0));
    TEST_ASSERT_TRUE(t.blocks("/sd/x", tok, 0));                 // bare, not in <>
    TEST_ASSERT_FALSE(t.blocks("/sd/x", "(<" + tok + ">)", 0));
    TEST_ASSERT_FALSE(t.blocks("/sd/x", " <" + tok + ">", 0));   // Lock-Token header form
}

// Removing a folder takes what is below it along, so locks there count too.
static void test_lock_blocks_removal()
{
    LockTable t(8, next_rand);
    std::string first, second;
    TEST_ASSERT(t.acquire("/sd/dir/f", false, "", 600, 0, first) == LockTable::Status::Ok);
    TEST_ASSERT(t.acquire("/sd/dir/s/g", false, "", 600, 0, second) == LockTable::Status::Ok);
    TEST_ASSERT_FALSE(t.blocks("/sd/dir", "", 0));
    TEST_ASSERT_TRUE(t.blocksRemoval("/sd/dir", "", 0));
    TEST_ASSERT_TRUE(t.blocksRemoval("/sd/dir", "(<" + first + ">)", 0));   // the other one is missing
    TEST_ASSERT_FALSE(t.blocksRemoval("/sd/dir", "(<" + first + ">) (<" + second + ">)", 0));
    TEST_ASSERT_FALSE(t.blocksRemoval("/sd/di", "", 0));
    TEST_ASSERT_FALSE(t.blocksRemoval("/sd/dir", "", 601));             // expired
}

// FAT finds a.txt as A.TXT, so a lock on one holds for the other.
static void test_lock_ignores_case_on_sd_only()
{
    LockTable t(8, next_rand);
    std::string onCard, onFlash, refused;
    TEST_ASSERT(t.acquire("/sd/A.txt", false, "", 600, 0, onCard) == LockTable::Status::Ok);
    TEST_ASSERT_TRUE(t.blocks("/sd/a.TXT", "", 0));
    TEST_ASSERT(t.acquire("/sd/a.txt", false, "", 600, 0, refused) == LockTable::Status::Conflict);
    TEST_ASSERT(t.acquire("/A.txt", false, "", 600, 0, onFlash) == LockTable::Status::Ok);
    TEST_ASSERT_FALSE(t.blocks("/a.txt", "", 0));
    t.releaseUnder("/sd/a.txt", 0);
    TEST_ASSERT_NULL(t.findToken(onCard, 0));
}

static void test_lock_release_under()
{
    // A removed resource takes its locks, and those of everything below it,
    // with it; a sibling whose name merely shares the prefix keeps its lock.
    LockTable t(8, next_rand);
    std::string a, b, c, d;
    TEST_ASSERT(t.acquire("/sd/dir", false, "", 600, 0, a) == LockTable::Status::Ok);
    TEST_ASSERT(t.acquire("/sd/dir/f", false, "", 600, 0, b) == LockTable::Status::Ok);
    TEST_ASSERT(t.acquire("/sd/dir/s/g", false, "", 600, 0, c) == LockTable::Status::Ok);
    TEST_ASSERT(t.acquire("/sd/dirx", false, "", 600, 0, d) == LockTable::Status::Ok);
    t.releaseUnder("/sd/dir", 0);
    TEST_ASSERT_NULL(t.findToken(a, 0));
    TEST_ASSERT_NULL(t.findToken(b, 0));
    TEST_ASSERT_NULL(t.findToken(c, 0));
    TEST_ASSERT_NOT_NULL(t.findToken(d, 0));
}

static void test_lock_release_under_keeps_ancestor()
{
    // Removing a file inside a deep-locked folder leaves the folder's lock.
    LockTable t(8, next_rand);
    std::string a;
    TEST_ASSERT(t.acquire("/sd/dir", true, "", 600, 0, a) == LockTable::Status::Ok);
    t.releaseUnder("/sd/dir/f", 0);
    TEST_ASSERT_NOT_NULL(t.findToken(a, 0));
}

static void test_private_key_paths()
{
    const char *refused[] = {
        "/.sys/airplay.json", "/.sys/airplay.json.tmp", "/.sys/airplay.json.bak", "/.sys/adbkey", "/.sys/adbkey.tmp",
        ADB_KEY_PATH, ADB_KEY_TMP, "/sd/../.sys/adbkey.tmp", "/.sys/adbkey.tmp/x",
        "//.sys///airplay.json", "/./.sys/./airplay.json", "/sd/../.sys/airplay.json",
        "/.sys/x/../adbkey", "/../.sys/adbkey", "/.www/../.sys/airplay.json",
        "/.sys/airplay.json/", "/.sys/airplay.json/.", "\\.sys\\adbkey", ".sys/adbkey",
        "/.sys/airplay.json?x=1", "/.sys/airplay.json#frag", "/.sys/adbkey?",
        "/.sys/:airplay.json", "/:.sys/adbkey", "/x/:../.sys/adbkey", "/.sys/:/airplay.json",
        "/.sys/airplay.json/me/seed", "/.sys/airplay.json.tmp/me",
        "/x?/../.sys/adbkey", "/a#/../.sys/airplay.json", "/x?y/../.sys//airplay.json.tmp",
        "/.sys/*", "/.sys/air*", "/.sys/AIR*", "/.sys/*key",
        "/.sys/secrets", "/.sys/secrets/", "/.sys/secrets/ai.json", "/.sys/secrets/ssh/id_rsa",
        "/.sys/secrets/anything.new", "/.sys/secrets/*", "/.sys/x/../secrets/ai.json",
        "//.sys//secrets//wifi.json", "\\.sys\\secrets\\wifi.json", "/.sys/:secrets/ai.json",
        "/.sys/secrets/:ai.json", "/.sys/secrets?x", "/.sys/secrets/ai.json#y", "/sd/../.sys/secrets/ai.json",
    };
    for (const char *p : refused)
        TEST_ASSERT_TRUE_MESSAGE(isPrivateKeyPath(p), p);

    const char *allowed[] = {
        "", "/", "/.sys", "/.sys/", "/.sys/config.json", "/.sys/devices.json", "/.sys/secret.json",
        "/sd/.sys/airplay.json", "/sd/.sys/adbkey", "/airplay.json", "/adbkey", "/.sys/airplay.jsonx",
        "/.sys/airplay", "/.sys/airplay.json.old", "/.sys/sub/airplay.json", "/x.sys/adbkey",
        "/.sys/airplay.json/..", "/.sys/../airplay.json", "/.SYS/airplay.json", "/.sys/Airplay.json",
        "/sd/*", "/games/a*",
        "/.sys/secretsx", "/.sys/secret", "/sd/.sys/secrets/ai.json", "/secrets/ai.json",
        "/.sys/ssh/known_hosts", "/.sys/secrets/../config.json",
    };
    for (const char *p : allowed)
        TEST_ASSERT_FALSE_MESSAGE(isPrivateKeyPath(p), p);
}

static void test_private_key_folders()
{
    const char *yes[] = {"/", "/.sys", "/.sys/", "//.sys", "/sd/../.sys", "/x?/../.sys", "/:.sys", "/.sys/x/.."};
    for (const char *p : yes)
        TEST_ASSERT_TRUE_MESSAGE(isPrivateKeyFolder(p), p);
    const char *no[] = {"/sd", "/sd/.sys", "/.sys/x", "/.syst", "/.sy", "/.sys/airplay.json"};
    for (const char *p : no)
        TEST_ASSERT_FALSE_MESSAGE(isPrivateKeyFolder(p), p);
}

static void test_folder_move_that_plants_a_key_is_refused()
{
    TEST_ASSERT_EQUAL_INT(0, mkdir(SCRATCH.c_str(), 0755));
    const char *targets[] = {"/.sys", "/.sys/", "//.sys", "/x/../.sys", "/x?/../.sys", "/:.sys"};
    for (const char *key : PRIVATE_KEY_FILES)
    {
        touch(scratchFile(key));
        for (const char *to : targets)
            TEST_ASSERT_TRUE_MESSAGE(folderMovePlantsPrivateKey(SCRATCH, to), key);
        TEST_ASSERT_TRUE_MESSAGE(folderMovePlantsPrivateKey(SCRATCH + "/", "/.sys"), key);
        TEST_ASSERT_EQUAL_INT(0, remove(scratchFile(key).c_str()));
    }

    TEST_ASSERT_EQUAL_INT(0, mkdir((SCRATCH + "/.sys").c_str(), 0755));
    touch(SCRATCH + "/.sys/adbkey");
    TEST_ASSERT_TRUE(folderMovePlantsPrivateKey(SCRATCH, "/"));
}

static void test_folder_move_without_a_key_is_allowed()
{
    TEST_ASSERT_EQUAL_INT(0, mkdir(SCRATCH.c_str(), 0755));
    touch(SCRATCH + "/config.json");
    TEST_ASSERT_FALSE(folderMovePlantsPrivateKey(SCRATCH, "/.sys"));
    TEST_ASSERT_FALSE(folderMovePlantsPrivateKey(SCRATCH + "/config.json", "/.sys"));

    touch(SCRATCH + "/adbkey");
    const char *elsewhere[] = {"/games", "/sd/.sys", "/.sys/x", "/.syst", "/.sy", "/"};
    for (const char *to : elsewhere)
        TEST_ASSERT_FALSE_MESSAGE(folderMovePlantsPrivateKey(SCRATCH, to), to);
}

static void test_folder_holds_secrets()
{
    makeSecrets();
    flashRoot = SCRATCH;   // the secrets folder, and none of the older key files
    TEST_ASSERT_TRUE(folderHoldsPrivateKey("/.sys"));
    TEST_ASSERT_TRUE(folderHoldsPrivateKey("/"));
    TEST_ASSERT_FALSE(folderHoldsPrivateKey("/sd"));
}

static void test_folder_move_plants_secrets()
{
    makeSecrets();
    // SCRATCH holds secrets/ai.json and .sys/secrets/ai.json
    TEST_ASSERT_TRUE(folderMovePlantsPrivateKey(SCRATCH, "/.sys"));
    TEST_ASSERT_TRUE(folderMovePlantsPrivateKey(SCRATCH, "/"));
    TEST_ASSERT_FALSE(folderMovePlantsPrivateKey(SCRATCH, "/games"));
    TEST_ASSERT_FALSE(folderMovePlantsPrivateKey(SCRATCH + "/secrets", "/.sys"));
}

static void test_fopen_refuses_secrets()
{
    errno = 0;
    TEST_ASSERT_NULL(fopenUnlessPrivate("/.sys/secrets/ai.json", "r"));
    TEST_ASSERT_EQUAL_INT(EACCES, errno);
}

static void test_private_key_open_is_refused()
{
    errno = 0;
    TEST_ASSERT_NULL(fopenUnlessPrivate("/.sys/./adbkey", "r"));
    TEST_ASSERT_EQUAL_INT(EACCES, errno);
    FILE *f = fopenUnlessPrivate("/dev/null", "r");
    TEST_ASSERT_NOT_NULL(f);
    fclose(f);
}

static void test_paths_overlap()
{
    TEST_ASSERT_TRUE(pathsOverlap("/sd/a.txt", "/sd/a.txt"));
    TEST_ASSERT_TRUE(pathsOverlap("/sd/a", "/sd/a/b"));
    TEST_ASSERT_TRUE(pathsOverlap("/sd/a/b/c", "/sd/a"));
    TEST_ASSERT_TRUE(pathsOverlap("/", "/a"));
    TEST_ASSERT_FALSE(pathsOverlap("/sd/a", "/sd/ab"));
    TEST_ASSERT_FALSE(pathsOverlap("/sd/a/b", "/sd/a/c"));
    // FAT ignores case, LittleFS does not
    TEST_ASSERT_TRUE(pathsOverlap("/sd/Game.d64", "/sd/GAME.D64"));
    TEST_ASSERT_TRUE(pathsOverlap("/sd/Dir", "/sd/dir/x"));
    TEST_ASSERT_FALSE(pathsOverlap("/Game.d64", "/GAME.D64"));
    // The card is a filesystem of its own, not a folder of the flash root
    TEST_ASSERT_FALSE(pathsOverlap("/", "/sd/backup"));
    TEST_ASSERT_FALSE(pathsOverlap("/a", "/sd/a"));
}

// One connection of esp_http_server: a read takes the bytes the server read
// ahead first, then calls the session's recv function (httpd_recv_with_opt()).
static std::string s_pending, s_socket;
static httpd_recv_func_t s_recv;
static void *s_ctx;
static httpd_free_ctx_fn_t s_ctx_free;

static int take(std::string &from, char *buf, size_t len)
{
    len = std::min(len, from.size());
    memcpy(buf, from.data(), len);
    from.erase(0, len);
    return (int)len;
}
extern "C" int httpd_default_recv(httpd_handle_t, int, char *buf, size_t len, int) { return take(s_socket, buf, len); }
extern "C" int httpd_default_send(httpd_handle_t, int, const char *, size_t len, int) { return (int)len; }
extern "C" int httpd_recv(httpd_req_t *r, char *buf, size_t len)
{
    int pending = take(s_pending, buf, len);
    if ((size_t)pending == len)
        return pending;
    int ret = s_recv(r->handle, 1, buf + pending, len - pending, 0);
    return ret <= 0 ? ret : pending + ret;
}
int httpd_req_to_sockfd(httpd_req_t *) { return 1; }
void *httpd_sess_get_transport_ctx(httpd_handle_t, int) { return s_ctx; }
void httpd_sess_set_transport_ctx(httpd_handle_t, int, void *ctx, httpd_free_ctx_fn_t f) { s_ctx = ctx; s_ctx_free = f; }
esp_err_t httpd_sess_set_recv_override(httpd_handle_t, int, httpd_recv_func_t f) { s_recv = f; return ESP_OK; }

static void test_ended_input_hides_leftover_body()
{
    const std::string request = "DELETE /sd/a HTTP/1.1\r\n\r\n";
    httpd_req_t req{nullptr};
    char buf[128];

    body_capture_install(nullptr, 1);
    s_pending = request + request + request;   // more than one read of the drain
    s_socket = request;
    // Without it the server gets the rest of the body as its next request
    TEST_ASSERT_EQUAL_INT(1, httpd_recv(&req, buf, 1));
    TEST_ASSERT_EQUAL_CHAR('D', buf[0]);

    body_capture_end_input(&req);
    TEST_ASSERT_EQUAL_INT(0, httpd_recv(&req, buf, 16)); // fits in the bytes read ahead
    TEST_ASSERT_EQUAL_INT(0, httpd_recv(&req, buf, sizeof(buf)));
    s_socket += request;                       // still arriving
    TEST_ASSERT_EQUAL_INT(0, httpd_recv(&req, buf, sizeof(buf)));
    s_ctx_free(s_ctx);
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_range_basic);
    RUN_TEST(test_range_edges);
    RUN_TEST(test_iso8601);
    RUN_TEST(test_dav_client);
    RUN_TEST(test_timeout);
    RUN_TEST(test_extract_token);
    RUN_TEST(test_lock_cycle);
    RUN_TEST(test_lock_tokens_unique);
    RUN_TEST(test_lock_deep_and_capacity);
    RUN_TEST(test_lock_shared);
    RUN_TEST(test_lock_find_token_and_covering);
    RUN_TEST(test_xml_well_formed);
    RUN_TEST(test_if_header);
    RUN_TEST(test_if_header_resource_tags);
    RUN_TEST(test_lock_token_exact_match);
    RUN_TEST(test_lock_blocks_removal);
    RUN_TEST(test_lock_ignores_case_on_sd_only);
    RUN_TEST(test_lock_release_under);
    RUN_TEST(test_lock_release_under_keeps_ancestor);
    RUN_TEST(test_private_key_paths);
    RUN_TEST(test_private_key_folders);
    RUN_TEST(test_folder_move_that_plants_a_key_is_refused);
    RUN_TEST(test_folder_move_without_a_key_is_allowed);
    RUN_TEST(test_private_key_open_is_refused);
    RUN_TEST(test_folder_holds_secrets);
    RUN_TEST(test_folder_move_plants_secrets);
    RUN_TEST(test_fopen_refuses_secrets);
    RUN_TEST(test_paths_overlap);
    RUN_TEST(test_ended_input_hides_leftover_body);
    return UNITY_END();
}
