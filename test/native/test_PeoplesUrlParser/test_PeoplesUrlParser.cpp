#include "unity.h"

#include <memory>
#include <string>
#include <vector>

#include "peoples_url_parser.h"
#include "utils.h"

namespace {

std::unique_ptr<PeoplesUrlParser> parse(const std::string& url)
{
    return PeoplesUrlParser::parseURL(url);
}

void assertFields(const PeoplesUrlParser& p,
                  const char* scheme, const char* user, const char* password,
                  const char* host, const char* port, const char* path,
                  const char* name, const char* base_name,
                  const char* extension, const char* query, const char* fragment)
{
    TEST_ASSERT_EQUAL_STRING(scheme, p.scheme.c_str());
    TEST_ASSERT_EQUAL_STRING(user, p.user.c_str());
    TEST_ASSERT_EQUAL_STRING(password, p.password.c_str());
    TEST_ASSERT_EQUAL_STRING(host, p.host.c_str());
    TEST_ASSERT_EQUAL_STRING(port, p.port.c_str());
    TEST_ASSERT_EQUAL_STRING(path, p.path.c_str());
    TEST_ASSERT_EQUAL_STRING(name, p.name.c_str());
    TEST_ASSERT_EQUAL_STRING(base_name, p.base_name.c_str());
    TEST_ASSERT_EQUAL_STRING(extension, p.extension.c_str());
    TEST_ASSERT_EQUAL_STRING(query, p.query.c_str());
    TEST_ASSERT_EQUAL_STRING(fragment, p.fragment.c_str());
}

} // namespace

void setUp(void)
{
}

void tearDown(void)
{
}

void test_PeoplesUrlParser_full_http_url(void)
{
    const std::string input = "http://user:password@domain.com:80/filepath/file.ext?query#fragment";
    auto p = parse(input);
    TEST_ASSERT_NOT_NULL(p.get());
    assertFields(*p, "http", "user", "password", "domain.com", "80",
                 "/filepath/file.ext", "file.ext", "file", "ext", "query", "fragment");
    TEST_ASSERT_EQUAL_STRING(input.c_str(), p->url.c_str());
    TEST_ASSERT_EQUAL_STRING(input.c_str(), p->mRawUrl.c_str());
    TEST_ASSERT_EQUAL_STRING(input.c_str(), p->rebuildUrl().c_str());
    TEST_ASSERT_EQUAL_STRING("http://user:password@domain.com:80", p->root().c_str());
    TEST_ASSERT_EQUAL_STRING("/filepath/", p->pathToFile().c_str());
    TEST_ASSERT_EQUAL_STRING("http://user:password@domain.com:80/filepath/", p->base().c_str());
}

void test_PeoplesUrlParser_schemes_and_authority_forms(void)
{
    {
        auto p = parse("smb://host/share/file.d64");
        assertFields(*p, "smb", "", "", "host", "", "/share/file.d64",
                     "file.d64", "file", "d64", "", "");
        TEST_ASSERT_EQUAL_STRING("smb://host/share/file.d64", p->url.c_str());
        TEST_ASSERT_EQUAL_STRING("smb://host", p->root().c_str());
        TEST_ASSERT_EQUAL_STRING("/share/", p->pathToFile().c_str());
        TEST_ASSERT_EQUAL_STRING("smb://host/share/", p->base().c_str());
    }
    {
        auto p = parse("tcp://:6400");
        assertFields(*p, "tcp", "", "", "", "6400", "/", "", "", "", "", "");
        TEST_ASSERT_EQUAL_STRING("tcp://:6400/", p->url.c_str());
        TEST_ASSERT_EQUAL_STRING("tcp://:6400", p->root().c_str());
        TEST_ASSERT_EQUAL_STRING("/", p->pathToFile().c_str());
        TEST_ASSERT_EQUAL_STRING("tcp://:6400/", p->base().c_str());
    }
    {
        auto p = parse("mdns://_http._tcp");
        assertFields(*p, "mdns", "", "", "_http._tcp", "", "/", "", "", "", "", "");
        TEST_ASSERT_EQUAL_STRING("mdns://_http._tcp/", p->url.c_str());
        TEST_ASSERT_EQUAL_STRING("mdns://_http._tcp", p->root().c_str());
    }
    {
        auto p = parse("//user:pass@host:99/dir/file.bin");
        assertFields(*p, "", "user", "pass", "host", "99", "/dir/file.bin",
                     "file.bin", "file", "bin", "", "");
        TEST_ASSERT_EQUAL_STRING("//user:pass@host:99/dir/file.bin", p->url.c_str());
        TEST_ASSERT_EQUAL_STRING("//user:pass@host:99", p->root().c_str());
    }
}

void test_PeoplesUrlParser_paths_and_cbm_forms(void)
{
    {
        auto p = parse("/sd/disk.d64");
        assertFields(*p, "", "", "", "", "", "/sd/disk.d64",
                     "disk.d64", "disk", "d64", "", "");
        TEST_ASSERT_EQUAL_STRING("/sd/disk.d64", p->url.c_str());
        TEST_ASSERT_EQUAL_STRING("", p->root().c_str());
        TEST_ASSERT_EQUAL_STRING("/sd/", p->pathToFile().c_str());
        TEST_ASSERT_EQUAL_STRING("/sd/", p->base().c_str());
    }
    {
        auto p = parse("/settings/:components.t");
        assertFields(*p, "", "", "", "", "", "/settings/components.t",
                     "components.t", "components", "t", "", "");
        TEST_ASSERT_EQUAL_STRING("/settings/components.t", p->url.c_str());
        TEST_ASSERT_EQUAL_STRING("/settings/", p->pathToFile().c_str());
    }
    {
        auto p = parse("/wiki/Special:FilePath/A_b.jpg?width=1280");
        assertFields(*p, "", "", "", "", "", "/wiki/Special:FilePath/A_b.jpg",
                     "A_b.jpg", "A_b", "jpg", "width=1280", "");
        TEST_ASSERT_EQUAL_STRING("/wiki/Special:FilePath/A_b.jpg?width=1280", p->url.c_str());
        TEST_ASSERT_EQUAL_STRING("/wiki/Special:FilePath/", p->pathToFile().c_str());
        TEST_ASSERT_EQUAL_STRING("/wiki/Special:FilePath/", p->base().c_str());
    }
    {
        auto p = parse("/sd/");
        assertFields(*p, "", "", "", "", "", "/sd/", "", "", "", "", "");
        TEST_ASSERT_EQUAL_STRING("/sd/", p->url.c_str());
        TEST_ASSERT_EQUAL_STRING("/sd/", p->pathToFile().c_str());
        TEST_ASSERT_EQUAL_STRING("/sd/", p->base().c_str());
    }
    {
        auto p = parse("");
        assertFields(*p, "", "", "", "", "", "", "", "", "", "", "");
        TEST_ASSERT_EQUAL_STRING("", p->url.c_str());
        TEST_ASSERT_EQUAL_STRING("", p->mRawUrl.c_str());
        TEST_ASSERT_EQUAL_STRING("", p->root().c_str());
    }
}

void test_PeoplesUrlParser_canonicalization_and_nested_url(void)
{
    {
        auto p = parse("a/b/../c");
        assertFields(*p, "", "", "", "", "", "/a/c", "c", "c", "", "", "");
        TEST_ASSERT_EQUAL_STRING("/a/c", p->url.c_str());
        TEST_ASSERT_EQUAL_STRING("/a/", p->pathToFile().c_str());
        TEST_ASSERT_EQUAL_STRING("/a/", p->base().c_str());
    }
    {
        auto p = parse("a//b");
        assertFields(*p, "", "", "", "", "", "/a/b", "b", "b", "", "", "");
        TEST_ASSERT_EQUAL_STRING("/a/b", p->url.c_str());
    }
    {
        auto p = parse("a/./b/../c.d64/");
        assertFields(*p, "", "", "", "", "", "/a/c.d64/", "", "", "", "", "");
        TEST_ASSERT_EQUAL_STRING("/a/c.d64/", p->url.c_str());
    }
    {
        const std::string input =
            "https://web.archive.org/web/20180901151341/http://vic20tapes.org/x.zip";
        auto p = parse(input);
        assertFields(*p, "https", "", "", "web.archive.org", "",
                     "/web/20180901151341/http://vic20tapes.org/x.zip",
                     "x.zip", "x", "zip", "", "");
        TEST_ASSERT_EQUAL_STRING(input.c_str(), p->url.c_str());
        TEST_ASSERT_EQUAL_STRING("https://web.archive.org",
                                 p->root().c_str());
        TEST_ASSERT_EQUAL_STRING("/web/20180901151341/http://vic20tapes.org/",
                                 p->pathToFile().c_str());
        TEST_ASSERT_EQUAL_STRING(input.c_str(), p->rebuildUrl().c_str());
    }
}

void test_PeoplesUrlParser_query_and_fragment_forms(void)
{
    {
        auto p = parse("/p?q#f");
        assertFields(*p, "", "", "", "", "", "/p", "p", "p", "", "q", "f");
        TEST_ASSERT_EQUAL_STRING("/p?q#f", p->url.c_str());
    }
    {
        auto p = parse("/p#f?q");
        assertFields(*p, "", "", "", "", "", "/p#f", "p#f", "p#f", "", "q", "");
        TEST_ASSERT_EQUAL_STRING("/p#f?q", p->url.c_str());
    }
    {
        auto p = parse("?q#f");
        assertFields(*p, "", "", "", "", "", "/", "", "", "", "q", "f");
        TEST_ASSERT_EQUAL_STRING("/?q#f", p->url.c_str());
        TEST_ASSERT_EQUAL_STRING("/", p->pathToFile().c_str());
    }
    {
        auto p = parse("#f?q");
        assertFields(*p, "", "", "", "", "", "/#f", "#f", "#f", "", "q", "");
        TEST_ASSERT_EQUAL_STRING("/#f?q", p->url.c_str());
    }
    {
        auto p = parse("#cache=sd&refresh=1");
        assertFields(*p, "", "", "", "", "", "/", "", "", "", "", "cache=sd&refresh=1");
        TEST_ASSERT_EQUAL_STRING("/#cache=sd&refresh=1", p->url.c_str());
    }
}

// In the path of a local file a '#' is part of the name
void test_PeoplesUrlParser_file_path_keeps_hash(void)
{
    auto p = parse("/");
    p->resetURL("/sd/a#b.d64", true);
    assertFields(*p, "", "", "", "", "", "/sd/a#b.d64", "a#b.d64", "a#b", "d64", "", "");
    TEST_ASSERT_EQUAL_STRING("/sd/a#b.d64", p->url.c_str());
    TEST_ASSERT_EQUAL_STRING("/sd/", p->pathToFile().c_str());

    p->resetURL("/sd/set#1/#2", true);
    assertFields(*p, "", "", "", "", "", "/sd/set#1/#2", "#2", "#2", "", "", "");
    TEST_ASSERT_EQUAL_STRING("/sd/set#1/#2", p->url.c_str());

    p->resetURL("/sd/set#1/:a.prg", true);
    assertFields(*p, "", "", "", "", "", "/sd/set#1/a.prg", "a.prg", "a", "prg", "", "");

    // A URL keeps its fragment
    p->resetURL("http://host/a.d64#cache=sd", true);
    assertFields(*p, "http", "", "", "host", "", "/a.d64", "a.d64", "a", "d64", "", "cache=sd");
    TEST_ASSERT_EQUAL_STRING("http://host/a.d64#cache=sd", p->url.c_str());
    p->resetURL("//host/a.d64#cache=sd", true);
    TEST_ASSERT_EQUAL_STRING("/a.d64", p->path.c_str());
    TEST_ASSERT_EQUAL_STRING("cache=sd", p->fragment.c_str());
}

void test_PeoplesUrlParser_hasScheme(void)
{
    TEST_ASSERT_TRUE(PeoplesUrlParser::hasScheme("http://host/path"));
    TEST_ASSERT_TRUE(PeoplesUrlParser::hasScheme("smb://host/share"));
    TEST_ASSERT_TRUE(PeoplesUrlParser::hasScheme("tcp://:6400"));
    TEST_ASSERT_TRUE(PeoplesUrlParser::hasScheme("mdns://_http._tcp"));
    TEST_ASSERT_TRUE(PeoplesUrlParser::hasScheme("a+b-c.d:x"));
    TEST_ASSERT_FALSE(PeoplesUrlParser::hasScheme("/settings/:components.t"));
    TEST_ASSERT_FALSE(PeoplesUrlParser::hasScheme("a/b:c"));
    TEST_ASSERT_FALSE(PeoplesUrlParser::hasScheme(":foo"));
    TEST_ASSERT_FALSE(PeoplesUrlParser::hasScheme(""));
    TEST_ASSERT_FALSE(PeoplesUrlParser::hasScheme("1abc:foo"));
    TEST_ASSERT_FALSE(PeoplesUrlParser::hasScheme("a_b:x"));
}

void test_PeoplesUrlParser_query_and_fragment_values(void)
{
    {
        auto p = parse("/p?a=1&b=2&c&a=9");
        TEST_ASSERT_EQUAL_STRING("1", p->queryValue("a").c_str());
        TEST_ASSERT_EQUAL_STRING("2", p->queryValue("b").c_str());
        TEST_ASSERT_EQUAL_STRING("", p->queryValue("c").c_str());
        TEST_ASSERT_EQUAL_STRING("", p->queryValue("missing").c_str());
        TEST_ASSERT_EQUAL_STRING("1", p->queryParam("a", "D").c_str());
        TEST_ASSERT_EQUAL_STRING("D", p->queryParam("c", "D").c_str());
        TEST_ASSERT_EQUAL_STRING("D", p->queryParam("missing", "D").c_str());
    }
    {
        auto p = parse("/p?a=1=2");
        TEST_ASSERT_EQUAL_STRING("1", p->queryValue("a").c_str());
        TEST_ASSERT_EQUAL_STRING("1=2", p->queryParam("a", "D").c_str());
    }
    {
        auto p = parse("/p?a=1&&b=2&");
        TEST_ASSERT_EQUAL_STRING("1", p->queryValue("a").c_str());
        TEST_ASSERT_EQUAL_STRING("2", p->queryValue("b").c_str());
    }
    {
        auto p = parse("/p?a=&b=2#cache=sd&Refresh=1&force=0&flag&empty=");
        TEST_ASSERT_EQUAL_STRING("", p->queryValue("a").c_str());
        TEST_ASSERT_EQUAL_STRING("2", p->queryValue("b").c_str());
        TEST_ASSERT_EQUAL_STRING("", p->queryParam("a", "D").c_str());
        TEST_ASSERT_EQUAL_STRING("D", p->queryParam("z", "D").c_str());
        TEST_ASSERT_EQUAL_STRING("sd", p->fragmentValue("cache").c_str());
        TEST_ASSERT_EQUAL_STRING("sd", p->fragmentValue("CACHE").c_str());
        TEST_ASSERT_EQUAL_STRING("", p->fragmentValue("CACHE", false).c_str());
        TEST_ASSERT_EQUAL_STRING("1", p->fragmentValue("refresh").c_str());
        TEST_ASSERT_EQUAL_STRING("0", p->fragmentValue("force").c_str());
        TEST_ASSERT_EQUAL_STRING("", p->fragmentValue("flag").c_str());
        TEST_ASSERT_EQUAL_STRING("", p->fragmentValue("empty").c_str());
        TEST_ASSERT_EQUAL_STRING("", p->fragmentValue("missing").c_str());
    }
}

void test_util_tokenize_behavior(void)
{
    TEST_ASSERT_EQUAL(0, (int)util_tokenize("").size());

    std::vector<std::string> t = util_tokenize("a");
    TEST_ASSERT_EQUAL(1, (int)t.size());
    TEST_ASSERT_EQUAL_STRING("a", t[0].c_str());

    t = util_tokenize("a,b,c", ',');
    TEST_ASSERT_EQUAL(3, (int)t.size());
    TEST_ASSERT_EQUAL_STRING("a", t[0].c_str());
    TEST_ASSERT_EQUAL_STRING("b", t[1].c_str());
    TEST_ASSERT_EQUAL_STRING("c", t[2].c_str());

    t = util_tokenize("a,", ',');
    TEST_ASSERT_EQUAL(1, (int)t.size());
    TEST_ASSERT_EQUAL_STRING("a", t[0].c_str());

    t = util_tokenize(",", ',');
    TEST_ASSERT_EQUAL(1, (int)t.size());
    TEST_ASSERT_EQUAL_STRING("", t[0].c_str());

    t = util_tokenize("a,,b", ',');
    TEST_ASSERT_EQUAL(3, (int)t.size());
    TEST_ASSERT_EQUAL_STRING("a", t[0].c_str());
    TEST_ASSERT_EQUAL_STRING("", t[1].c_str());
    TEST_ASSERT_EQUAL_STRING("b", t[2].c_str());

    t = util_tokenize(",a", ',');
    TEST_ASSERT_EQUAL(2, (int)t.size());
    TEST_ASSERT_EQUAL_STRING("", t[0].c_str());
    TEST_ASSERT_EQUAL_STRING("a", t[1].c_str());

    t = util_tokenize("a=1=2", '=');
    TEST_ASSERT_EQUAL(3, (int)t.size());
    TEST_ASSERT_EQUAL_STRING("a", t[0].c_str());
    TEST_ASSERT_EQUAL_STRING("1", t[1].c_str());
    TEST_ASSERT_EQUAL_STRING("2", t[2].c_str());
}

void process()
{
    UNITY_BEGIN();

    RUN_TEST(test_PeoplesUrlParser_full_http_url);
    RUN_TEST(test_PeoplesUrlParser_schemes_and_authority_forms);
    RUN_TEST(test_PeoplesUrlParser_paths_and_cbm_forms);
    RUN_TEST(test_PeoplesUrlParser_canonicalization_and_nested_url);
    RUN_TEST(test_PeoplesUrlParser_query_and_fragment_forms);
    RUN_TEST(test_PeoplesUrlParser_file_path_keeps_hash);
    RUN_TEST(test_PeoplesUrlParser_hasScheme);
    RUN_TEST(test_PeoplesUrlParser_query_and_fragment_values);
    RUN_TEST(test_util_tokenize_behavior);

    UNITY_END();
}

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    process();
}
