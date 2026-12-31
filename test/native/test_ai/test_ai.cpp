// AI:// pure parts: providers, conversation, event stream, text.
#include <unity.h>

#include <string>
#include <vector>

#include "../../../lib/meatloaf/network/ai/ai_chat.h"
#include "../../../lib/meatloaf/network/ai/ai_provider.h"
#include "../../../lib/meatloaf/network/ai/ai_text.h"
#include "../../../lib/utils/string_utils.h"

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

static void test_capitals_by_hand(void)
{
    psram_json root = parse("{\"ai\":{\"default\":\"OLLAMA\",\"providers\":{\"Ollama\":{\"url\":\"http://h/v1\",\"model\":\"a\"},"
                            "\"ollama\":{\"model\":\"b\"}}}}");
    AIProvider p;
    TEST_ASSERT_TRUE(aiFindProvider(root, "", p));
    TEST_ASSERT_EQUAL_STRING("ollama", p.name.c_str());
    TEST_ASSERT_EQUAL_STRING("http://h/v1", p.url.c_str());
    TEST_ASSERT_EQUAL_STRING("b", p.model.c_str()); // the lower case entry, which "ai set" writes, wins
    TEST_ASSERT_EQUAL_UINT(2, aiProviderNames(root).size());
    TEST_ASSERT_EQUAL_STRING("ollama", aiProviderNames(root)[1].c_str());
}

static void test_valid_text(void)
{
    TEST_ASSERT_TRUE(aiValidText(""));
    TEST_ASSERT_TRUE(aiValidText("Gr\xc3\xbc\xc3\x9f \"dich\" \\ \xf0\x9f\x98\x80"));
    TEST_ASSERT_FALSE(aiValidText("Gr\xfc\xdf"));        // Latin-1
    TEST_ASSERT_FALSE(aiValidText("cut \xc3"));          // cut in the middle
    TEST_ASSERT_FALSE(aiValidText("\xc0\xaf"));          // overlong
    TEST_ASSERT_FALSE(aiValidText("\xed\xa0\x80"));      // surrogate
}

static void test_key_line(void)
{
    TEST_ASSERT_TRUE(aiIsKeyLine("ai key openai x"));
    TEST_ASSERT_TRUE(aiIsKeyLine("  ai   key"));
    TEST_ASSERT_TRUE(aiIsKeyLine("\"ai\" \"key\" openai x"));
    TEST_ASSERT_FALSE(aiIsKeyLine("ai keys openai x"));
    TEST_ASSERT_FALSE(aiIsKeyLine("ai set openai system key"));
    TEST_ASSERT_FALSE(aiIsKeyLine(""));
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
    TEST_ASSERT_EQUAL_STRING("", aiOrigin("https://a.test\x01/").c_str());
    TEST_ASSERT_EQUAL_STRING("", aiOrigin("https://a.test\r\nx/").c_str());
    // The host ends at ? and #, whatever follows.
    TEST_ASSERT_EQUAL_STRING("https://api.openai.com", aiOrigin("https://api.openai.com?@evil.test").c_str());
    TEST_ASSERT_EQUAL_STRING("https://api.openai.com", aiOrigin("https://api.openai.com#@evil.test").c_str());
}

static void test_name_from_url(void)
{
    TEST_ASSERT_EQUAL_STRING("", aiNameFromUrl("ai://").c_str());
    TEST_ASSERT_EQUAL_STRING("ollama", aiNameFromUrl("AI://OLLAMA").c_str());
    TEST_ASSERT_EQUAL_STRING("ollama", aiNameFromUrl("ai://ollama/").c_str());
}

static void test_valid_name(void)
{
    TEST_ASSERT_TRUE(aiValidName("my-llm_2"));
    TEST_ASSERT_FALSE(aiValidName("x.d64"));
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
    TEST_ASSERT_EQUAL_STRING("\"ai\" \"key\" openai ****", aiHideKey("\"ai\" \"key\" openai \"sk\"").c_str());
    TEST_ASSERT_EQUAL_STRING("ai key *******", aiHideKey("ai key sk-abcd").c_str());
    TEST_ASSERT_EQUAL_STRING("ai set x key *******", aiHideKey("ai set x key sk-abcd").c_str());
    TEST_ASSERT_EQUAL_STRING("x ****** y", aiHideKey("x \"sk-a\" y").c_str());
    const char *same[] = {"cat disk-sk-1", "", "ai", "ai key openai", "ai key openai ", "ai set openai system key words",
                          "aix key a b", "ai keys a b", "wifi connect a b"};
    for (const char *line : same)
        TEST_ASSERT_EQUAL_STRING(line, aiHideKey(line).c_str());
}

// The messages of a request, as "role:content|..."
static std::string messages(const std::string &body)
{
    psram_json root = parse(body.c_str());
    TEST_ASSERT_TRUE(root.is_object());
    std::string out;
    for (const psram_json &m : root["messages"])
        out += json_str(m, "role") + ":" + json_str(m, "content") + "|";
    return out;
}

static void test_request(void)
{
    AIConversation chat("m1", "sys");
    chat.add("q1", "a1");
    chat.add("q2", "a2");
    psram_json root = parse(chat.request("q3").c_str());
    TEST_ASSERT_EQUAL_UINT(3, root.size());
    TEST_ASSERT_EQUAL_STRING("m1", json_str(root, "model").c_str());
    TEST_ASSERT_TRUE(root["stream"].is_boolean() && root["stream"].get<bool>());
    TEST_ASSERT_EQUAL_STRING("system:sys|user:q1|assistant:a1|user:q2|assistant:a2|user:q3|",
                             messages(chat.request("q3")).c_str());

    chat.setModel("m2");
    chat.setSystem("other");
    TEST_ASSERT_EQUAL_STRING("m2", json_str(parse(chat.request("x").c_str()), "model").c_str());
    TEST_ASSERT_EQUAL_STRING_LEN("system:other|", messages(chat.request("x")).c_str(), 13);
    chat.setSystem("");
    chat.clear();
    TEST_ASSERT_EQUAL_STRING("system:sys|user:x|", messages(chat.request("x")).c_str());
}

static void test_request_odd_bytes(void)
{
    AIConversation chat("m", "s");
    TEST_ASSERT_EQUAL_STRING("system:s|user:\"\\\t\xc3\xa9\xef\xbf\xbd|",
                             messages(chat.request("\"\\\t\xc3\xa9\xff")).c_str());
}

static void test_history_limit(void)
{
    AIConversation chat("m", "s");
    const std::string a(5000, 'a');
    for (const char *q : {"q1", "q2", "q3"})
        chat.add(q, a);
    TEST_ASSERT_EQUAL_STRING(("system:s|user:q1|assistant:" + a + "|user:q2|assistant:" + a +
                              "|user:q3|assistant:" + a + "|user:x|").c_str(),
                             messages(chat.request("x")).c_str());
    chat.add("q4", a);
    TEST_ASSERT_EQUAL_STRING(("system:s|user:q2|assistant:" + a + "|user:q3|assistant:" + a +
                              "|user:q4|assistant:" + a + "|user:x|").c_str(),
                             messages(chat.request("x")).c_str());
}

static void test_long_answer(void)
{
    AIConversation chat("m", "s");
    chat.add("q", std::string(20000, 'a'));
    TEST_ASSERT_EQUAL_STRING(("system:s|user:q|assistant:" + std::string(8192, 'a') + "|user:x|").c_str(),
                             messages(chat.request("x")).c_str());

    // A two byte character across the limit goes as a whole.
    chat.clear();
    chat.add("q", std::string(8191, 'a') + "\xc3\xa9 more");
    TEST_ASSERT_EQUAL_STRING(("system:s|user:q|assistant:" + std::string(8191, 'a') + "|user:x|").c_str(),
                             messages(chat.request("x")).c_str());
}

#define EVENT(delta) "data: {\"choices\":[{\"index\":0,\"delta\":" delta ",\"finish_reason\":null}]}\n\n"

static const char *const STREAM =
    EVENT("{\"role\":\"assistant\",\"content\":\"\"}")
    ": keep-alive\n\n"
    EVENT("{\"reasoning_content\":\"hmm\"}")
    EVENT("{\"content\":\"Hi \"}")
    EVENT("{\"content\":\"\\u00e9 \\ud83d\\ude00\"}")
    "data: {\"choices\":[{\"delta\":{\"content\":\n\n" // damaged
    "data:{\"choices\":[{\"delta\":{\"content\":\"\xc3\xbc!\"}}]}\n\n"
    "data: {\"choices\":[{\"index\":0,\"delta\":{},\"finish_reason\":\"stop\"}]}\n\n"
    "data: [DONE]\n\n";
static const char *const TEXT = "Hi \xc3\xa9 \xf0\x9f\x98\x80\xc3\xbc!";

static std::string drain(AIEvents &events)
{
    std::string all, text;
    while (events.next(text))
        all += text;
    return all;
}

static void test_events(void)
{
    std::string lf = STREAM, crlf;
    for (char c : lf)
        crlf += c == '\n' ? std::string("\r\n") : std::string(1, c);

    for (const std::string &stream : {lf, crlf})
    {
        for (size_t cut = 0; cut <= stream.size(); cut++)
        {
            AIEvents events;
            events.feed(stream.substr(0, cut));
            std::string all = drain(events);
            events.feed(stream.substr(cut));
            all += drain(events);
            TEST_ASSERT_EQUAL_STRING(TEXT, all.c_str());
            TEST_ASSERT_TRUE(events.done());
            TEST_ASSERT_EQUAL_STRING("", events.error().c_str());
        }

        AIEvents events;
        std::string all;
        for (char c : stream)
        {
            events.feed(std::string(1, c));
            all += drain(events);
        }
        TEST_ASSERT_EQUAL_STRING(TEXT, all.c_str());
        TEST_ASSERT_TRUE(events.done());
    }
}

static void test_events_without_text(void)
{
    AIEvents events;
    std::string text = "old";
    TEST_ASSERT_FALSE(events.next(text));
    events.feed(EVENT("{\"reasoning_content\":\"hmm\"}"));
    TEST_ASSERT_TRUE(events.next(text));
    TEST_ASSERT_EQUAL_STRING("", text.c_str());
    TEST_ASSERT_FALSE(events.next(text));
    TEST_ASSERT_FALSE(events.done());
    events.feed("data: 5\ndata: []\ndata: {\"choices\":[]}\ndata: {\"choices\":[5]}\n"
                "data: {\"choices\":{\"delta\":1}}\n");
    TEST_ASSERT_EQUAL_STRING("", drain(events).c_str());
}

static void test_events_error(void)
{
    AIEvents events;
    events.feed("data: {\"error\":{\"message\":\"overloaded\"}}\n\n");
    drain(events);
    TEST_ASSERT_EQUAL_STRING("overloaded", events.error().c_str());
    events.feed(EVENT("{\"content\":\"x\"}") "data: {\"error\":{\"message\":\"later\"}}\ndata: [DONE]\n");
    drain(events);
    TEST_ASSERT_EQUAL_STRING("overloaded", events.error().c_str());
}

static void test_events_error_one_line(void)
{
    AIEvents lines, text;
    lines.feed("data: {\"error\":{\"message\":\"a\\r\\nb" + std::string(300, 'x') + "\"}}\n");
    drain(lines);
    TEST_ASSERT_EQUAL_STRING(("a  b" + std::string(195, 'x')).c_str(), lines.error().c_str());
    text.feed("data: {\"error\":\"out of\\nmemory\"}\n");
    drain(text);
    TEST_ASSERT_EQUAL_STRING("out of memory", text.error().c_str());
}

static void test_events_long_line(void)
{
    const std::string huge = "data: {\"choices\":[{\"delta\":{\"content\":\"" + std::string(70000, 'x') + "\"}}]}\n";
    AIEvents events;
    events.feed(huge);
    TEST_ASSERT_EQUAL_STRING("", drain(events).c_str());
    for (size_t i = 0; i < huge.size(); i += 1000)
    {
        events.feed(huge.substr(i, 1000));
        TEST_ASSERT_EQUAL_STRING("", drain(events).c_str());
    }
    events.feed(EVENT("{\"content\":\"ok\"}"));
    TEST_ASSERT_EQUAL_STRING("ok", drain(events).c_str());
}

static void test_plain_reply(void)
{
    TEST_ASSERT_EQUAL_STRING("Hi", aiPlainReply("{\"choices\":[{\"message\":{\"role\":\"assistant\","
                                                "\"content\":\"Hi\"}}]}").c_str());
    for (const char *bad : {"", "nonsense", "5", "{}", "{\"choices\":[]}", "{\"choices\":[{\"message\":3}]}",
                            "{\"choices\":[{\"message\":{\"content\":null}}]}"})
        TEST_ASSERT_EQUAL_STRING_MESSAGE("", aiPlainReply(bad).c_str(), bad);
}

static std::string errorText(int status, const std::string &body)
{
    return aiErrorText(status, body, "openai");
}

static std::string errorBody(const std::string &message)
{
    return "{\"error\":{\"message\":\"" + message + "\"}}";
}

static void test_error_text(void)
{
    TEST_ASSERT_EQUAL_STRING("?key refused", errorText(401, "").c_str());
    TEST_ASSERT_EQUAL_STRING("?key refused", errorText(403, errorBody("no")).c_str());
    TEST_ASSERT_EQUAL_STRING("?no credit or too many requests", errorText(429, "").c_str());
    TEST_ASSERT_EQUAL_STRING("?model not found", errorText(404, errorBody("model not found")).c_str());
    TEST_ASSERT_EQUAL_STRING("?a  b c", errorText(400, errorBody("a\\r\\nb\\tc")).c_str());
    TEST_ASSERT_EQUAL_STRING("?model 'x' not found", errorText(404, "{\"error\":\"model 'x' not found\"}").c_str());
    TEST_ASSERT_EQUAL_STRING("?server error 500", errorText(500, "<html>").c_str());
    TEST_ASSERT_EQUAL_STRING("?server error 500", errorText(500, "{\"error\":5}").c_str());
    TEST_ASSERT_EQUAL_STRING("?cannot connect", errorText(0, "").c_str());
    TEST_ASSERT_EQUAL_STRING("?no answer", errorText(-1, "").c_str());
    TEST_ASSERT_EQUAL_STRING("?no key for openai", errorText(-2, "").c_str());

    TEST_ASSERT_EQUAL_STRING(("?" + std::string(199, 'x')).c_str(),
                             errorText(400, errorBody(std::string(300, 'x'))).c_str());
    // A character that does not fit in the 200 bytes goes as a whole.
    TEST_ASSERT_EQUAL_STRING(("?" + std::string(198, 'x')).c_str(),
                             errorText(400, errorBody(std::string(198, 'x') + "\xc3\xa9")).c_str());
    TEST_ASSERT_EQUAL_STRING(("?" + std::string(197, 'x') + "\xc3\xa9").c_str(),
                             errorText(400, errorBody(std::string(197, 'x') + "\xc3\xa9zz")).c_str());
}

// feed() and finish() of one answer.
static std::string petscii(const std::string &utf8)
{
    AITextOut out;
    std::string s = out.feed(utf8);
    return s + out.finish();
}

static void checkText(const char *expected, const char *utf8)
{
    TEST_ASSERT_EQUAL_STRING_MESSAGE(mstr::toPETSCII2(expected).c_str(), petscii(utf8).c_str(), utf8);
}

static void test_text(void)
{
    checkText("Hello", "Hello");
    checkText("\"a\"", "\xe2\x80\x9c" "a\xe2\x80\x9d");
    checkText("\"a\"", "\xe2\x80\x9e" "a\xe2\x80\x9c");
    checkText("it's 'x'", "it\xe2\x80\x99s \xe2\x80\x98x\xe2\x80\x99");
    checkText("1-2 - 3", "1\xe2\x80\x93" "2 \xe2\x80\x94 3");
    checkText("so...", "so\xe2\x80\xa6");
    checkText("* a", "\xe2\x80\xa2 a");
    checkText("a b c", "a\xc2\xa0" "b\tc");
    checkText("a b c d", "a\xe2\x80\x80" "b\xe2\x80\x89" "c\xe2\x80\x8a" "d");
    checkText("softhyphen", "soft\xc2\xad" "hyphen");
    checkText("caf? ? ?", "caf\xc3\xa9 \xf0\x9f\x98\x80 \xe6\x97\xa5");
    checkText("ab", "a\xe2\x80\x8d\xef\xb8\x8f\xe2\x80\x8b\xef\xbb\xbf" "b");
}

static void test_text_line_ends(void)
{
    TEST_ASSERT_EQUAL_STRING("\r", petscii("\n").c_str());
    TEST_ASSERT_EQUAL_STRING("\r", petscii("\r").c_str());
    TEST_ASSERT_EQUAL_STRING("\r", petscii("\r\n").c_str());
    TEST_ASSERT_EQUAL_STRING("\r\r", petscii("\n\n").c_str());
    TEST_ASSERT_EQUAL_STRING("\r\r", petscii("\r\r\n").c_str());
}

static void test_text_split(void)
{
    const std::string utf8 = "A\r\nb\r\xe2\x80\xa6 \xc3\xa9\xf0\x9f\x98\x80\n\xe2\x80\x9cq\r";
    const std::string whole = petscii(utf8);
    TEST_ASSERT_EQUAL_STRING(mstr::toPETSCII2("A\rb\r... ??\r\"q\r").c_str(), whole.c_str());
    for (size_t cut = 0; cut <= utf8.size(); cut++)
    {
        AITextOut out;
        std::string s = out.feed(utf8.substr(0, cut));
        s += out.feed(utf8.substr(cut));
        TEST_ASSERT_EQUAL_STRING(whole.c_str(), (s + out.finish()).c_str());
    }
    AITextOut out;
    std::string s;
    for (char c : utf8)
        s += out.feed(std::string(1, c));
    TEST_ASSERT_EQUAL_STRING(whole.c_str(), (s + out.finish()).c_str());
}

static void test_text_broken(void)
{
    checkText("?", "\xe2\x80");
    checkText("\r?", "\r\xf0\x9f");
    checkText("?a", "\xe2\x80" "a");
    checkText("??", "\x80\xff");
    checkText("\r?x", "\r\xe0\x8a" "x"); // its bits so far are those of a line feed

    // finish() leaves nothing behind for the next answer.
    AITextOut out;
    TEST_ASSERT_EQUAL_STRING("", out.feed("\xe2").c_str());
    TEST_ASSERT_EQUAL_STRING("?", out.finish().c_str());
    TEST_ASSERT_EQUAL_STRING("\r", (out.feed("\n") + out.finish()).c_str());
    TEST_ASSERT_EQUAL_STRING("", out.finish().c_str());
}

static void test_text_ascii(void)
{
    for (char c = ' '; c <= '~'; c++)
        TEST_ASSERT_EQUAL_UINT(1, petscii(std::string(1, c)).size());
    // Control codes would clear or move on the C64's screen.
    TEST_ASSERT_EQUAL_UINT(0, petscii(std::string("\0\x07\x0c\x13\x1b\x7f", 6)).size());
}

void runStreamTests(void); // test_ai_stream.cpp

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
    RUN_TEST(test_capitals_by_hand);
    RUN_TEST(test_valid_text);
    RUN_TEST(test_key_line);
    RUN_TEST(test_request);
    RUN_TEST(test_request_odd_bytes);
    RUN_TEST(test_history_limit);
    RUN_TEST(test_long_answer);
    RUN_TEST(test_events);
    RUN_TEST(test_events_without_text);
    RUN_TEST(test_events_error);
    RUN_TEST(test_events_error_one_line);
    RUN_TEST(test_events_long_line);
    RUN_TEST(test_plain_reply);
    RUN_TEST(test_error_text);
    RUN_TEST(test_text);
    RUN_TEST(test_text_line_ends);
    RUN_TEST(test_text_split);
    RUN_TEST(test_text_broken);
    RUN_TEST(test_text_ascii);
    runStreamTests();
    return UNITY_END();
}
