// AI:// provider settings.
#include <unity.h>

#include <string>
#include <vector>

#include "../../../lib/meatloaf/network/ai/ai_provider.h"

#define URL "https://api.openai.com/v1/chat/completions"
#define MODEL "gpt-5.4-nano"
#define SYSTEM "Answer in plain text without Markdown. Be brief, the reader has a 40 column screen."

static psram_json parse(const char *text) { return psram_json::parse(text, nullptr, false); }

static void checkBuiltIn(const psram_json &root)
{
    AIProvider p;
    TEST_ASSERT_EQUAL_STRING("openai", aiDefaultName(root).c_str());
    TEST_ASSERT_TRUE(aiFindProvider(root, "", p));
    TEST_ASSERT_EQUAL_STRING("openai", p.name.c_str());
    TEST_ASSERT_EQUAL_STRING(URL, p.url.c_str());
    TEST_ASSERT_EQUAL_STRING(MODEL, p.model.c_str());
    TEST_ASSERT_EQUAL_STRING(SYSTEM, p.system.c_str());
}

static void test_empty_root(void)
{
    psram_json root = psram_json::object();
    AIProvider p;
    checkBuiltIn(root);
    TEST_ASSERT_FALSE(aiFindProvider(root, "ollama", p));
    TEST_ASSERT_EQUAL_UINT(1, aiProviderNames(root).size());
    TEST_ASSERT_EQUAL_STRING("openai", aiProviderNames(root)[0].c_str());
}

static void test_overrides(void)
{
    psram_json root = parse("{\"ai\":{\"default\":\"Ollama\",\"providers\":{\"openai\":{\"model\":\"m1\"},"
                            "\"ollama\":{\"url\":\"http://h:11434/v1\",\"model\":\"q\"},\"nourl\":{\"model\":\"x\"}}}}");
    AIProvider p;
    TEST_ASSERT_EQUAL_STRING("ollama", aiDefaultName(root).c_str());
    TEST_ASSERT_TRUE(aiFindProvider(root, "openai", p));
    TEST_ASSERT_EQUAL_STRING(URL, p.url.c_str());
    TEST_ASSERT_EQUAL_STRING("m1", p.model.c_str());
    TEST_ASSERT_EQUAL_STRING(SYSTEM, p.system.c_str());
    TEST_ASSERT_TRUE(aiFindProvider(root, "", p));
    TEST_ASSERT_EQUAL_STRING("ollama", p.name.c_str());
    TEST_ASSERT_EQUAL_STRING("http://h:11434/v1", p.url.c_str());
    TEST_ASSERT_EQUAL_STRING(SYSTEM, p.system.c_str());
    TEST_ASSERT_FALSE(aiFindProvider(root, "nourl", p));
    TEST_ASSERT_EQUAL_STRING("x", p.model.c_str()); // what there is, for the list
    TEST_ASSERT_EQUAL_UINT(3, aiProviderNames(root).size());
}

static void test_wrong_types(void)
{
    const char *roots[] = {
        "5",
        "{\"ai\":5}",
        "{\"ai\":[1]}",
        "{\"ai\":{\"default\":7,\"providers\":\"x\"}}",
        "{\"ai\":{\"providers\":{\"openai\":3}}}",
        "{\"ai\":{\"providers\":{\"openai\":{\"url\":1,\"model\":[],\"system\":{}},\"ollama\":true}}}",
    };
    for (const char *text : roots)
    {
        psram_json root = parse(text);
        AIProvider p;
        checkBuiltIn(root);
        TEST_ASSERT_FALSE(aiFindProvider(root, "ollama", p));
        TEST_ASSERT_EQUAL_UINT(1, aiProviderNames(root).size());
    }
}

static void test_origin(void)
{
    TEST_ASSERT_EQUAL_STRING("https://api.openai.com", aiOrigin("https://API.OpenAI.com/v1/x").c_str());
    TEST_ASSERT_EQUAL_STRING("https://api.openai.com", aiOrigin("https://api.openai.com:443/v1").c_str());
    TEST_ASSERT_EQUAL_STRING("http://192.168.1.20:11434", aiOrigin("http://192.168.1.20:11434/v1").c_str());
    TEST_ASSERT_EQUAL_STRING("http://h", aiOrigin("HTTP://h:80?x").c_str());
    TEST_ASSERT_EQUAL_STRING("http://[::1]:8080", aiOrigin("http://[::1]:8080/v1").c_str());
    const char *bad[] = {"https://api.openai.com@evil.test/v1", "ftp://x/", "https:///x", "", "https://",
                         "api.openai.com/v1", "https://a.test\\@b.test/", "https://a b/", "https://h:0/",
                         "https://h:99999/", "https://h:x/", "https://h:/", "https://[::1/", "https://[]/"};
    for (const char *url : bad)
        TEST_ASSERT_EQUAL_STRING_MESSAGE("", aiOrigin(url).c_str(), url);
}

static void test_name_from_url(void)
{
    TEST_ASSERT_EQUAL_STRING("", aiNameFromUrl("ai://").c_str());
    TEST_ASSERT_EQUAL_STRING("ollama", aiNameFromUrl("AI://OLLAMA").c_str());
    TEST_ASSERT_EQUAL_STRING("ollama", aiNameFromUrl("ai://ollama/").c_str());
}

static void test_valid_name(void)
{
    TEST_ASSERT_TRUE(aiValidName("my-llm_2.0"));
    TEST_ASSERT_FALSE(aiValidName(""));
    TEST_ASSERT_FALSE(aiValidName("a/b"));
    TEST_ASSERT_FALSE(aiValidName("a b"));
    TEST_ASSERT_FALSE(aiValidName("a:b"));
}

static void test_hide_key(void)
{
    TEST_ASSERT_EQUAL_STRING("ai key openai *******", aiHideKey("ai key openai sk-abcd").c_str());
    TEST_ASSERT_EQUAL_STRING("  ai   key  openai  ** **", aiHideKey("  ai   key  openai  sk xy").c_str());
    TEST_ASSERT_EQUAL_STRING("\xc0" "ai key x ***", aiHideKey("\xc0" "ai key x sk\xc0").c_str());
    const char *same[] = {"", "ai", "ai key openai", "ai key openai ", "ai set openai system key words",
                          "aix key a b", "ai keys a b", "wifi connect a b"};
    for (const char *line : same)
        TEST_ASSERT_EQUAL_STRING(line, aiHideKey(line).c_str());
}

void setUp(void) {}
void tearDown(void) {}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_empty_root);
    RUN_TEST(test_overrides);
    RUN_TEST(test_wrong_types);
    RUN_TEST(test_origin);
    RUN_TEST(test_name_from_url);
    RUN_TEST(test_valid_name);
    RUN_TEST(test_hide_key);
    return UNITY_END();
}
