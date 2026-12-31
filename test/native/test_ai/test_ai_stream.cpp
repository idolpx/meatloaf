// AIMStream over a transport that has a script and its own clock.
#include <unity.h>

#include <deque>
#include <memory>
#include <string>
#include <vector>

#include "../../../lib/meatloaf/network/ai/ai_stream.h"
#include "../../../lib/utils/string_utils.h"

using Rx = AITransport::Rx;

struct Step { Rx rx; std::string bytes; uint32_t delay; };
struct Reply { int status; bool events; std::deque<Step> steps; uint32_t delay; };

struct FakeTransport : AITransport
{
    std::deque<Reply> replies;
    std::vector<std::string> bodies;
    Reply now{};
    uint32_t clock = 0xFFFFFF00; // wraps during every slow test
    int stops = 0, closes = 0;

    int start(const std::string &body, uint32_t timeout_ms) override
    {
        TEST_ASSERT_EQUAL_UINT32(60000, timeout_ms);
        TEST_ASSERT_FALSE(replies.empty());
        bodies.push_back(body);
        now = replies.front();
        replies.pop_front();
        clock += now.delay;
        return now.status;
    }
    bool eventStream() override { return now.events; }
    Rx read(std::string &bytes, uint32_t timeout_ms) override
    {
        TEST_ASSERT_TRUE(timeout_ms > 0 && timeout_ms <= 60000);
        if (now.steps.empty() || now.steps.front().delay > timeout_ms)
        {
            clock += timeout_ms;
            if (!now.steps.empty()) now.steps.front().delay -= timeout_ms;
            return Rx::Timeout;
        }
        Step step = now.steps.front();
        now.steps.pop_front();
        clock += step.delay;
        bytes = step.bytes;
        return step.rx;
    }
    void stop() override { stops++; }
    void close() override { closes++; }
    uint32_t nowMs() override { return clock; }
};

static std::string event(const std::string &text)
{
    return "data: {\"choices\":[{\"delta\":{\"content\":\"" + text + "\"}}]}\n\n";
}

static Step raw(const std::string &bytes, uint32_t delay = 10) { return {Rx::Data, bytes, delay}; }
static Step say(const std::string &text, uint32_t delay = 10) { return raw(event(text), delay); }
static const Step DONE = {Rx::Data, "data: [DONE]\n\n", 0};
static const Step END = {Rx::End, "", 0};
static const Step LOST = {Rx::Lost, "", 0};

static Reply events(std::deque<Step> steps) { return {200, true, steps, 0}; }
static Reply answer(const std::string &text) { return events({say(text), DONE, END}); }
static Reply json(int status, const std::string &body) { return {status, false, {raw(body), END}, 0}; }

struct Chat
{
    std::shared_ptr<FakeTransport> t = std::make_shared<FakeTransport>();
    AIMStream s{"ai://", t, AIProvider{"openai", "https://h/v1", "m", "sys"}};

    Chat() { TEST_ASSERT_TRUE(s.open(std::ios_base::in | std::ios_base::out)); }

    void write(const std::string &petscii)
    {
        TEST_ASSERT_EQUAL_UINT(petscii.size(), s.write((const uint8_t *)petscii.data(), petscii.size()));
    }
    void ask(const std::string &utf8) { write(mstr::toPETSCII2(utf8) + "\r"); }

    // One buffer of the drive's channel, as iecChannelHandlerFile fills it.
    std::string fill()
    {
        uint8_t buf[512];
        uint32_t len = 0;
        do
        {
            uint32_t got = s.read(buf + len, sizeof(buf) - len);
            if (got == 0) break;
            TEST_ASSERT_TRUE(got <= sizeof(buf) - len);
            len += got;
        } while (len < sizeof(buf) && !s.eos());
        return mstr::toUTF8(std::string((char *)buf, len));
    }
    // Everything up to the end of the answer, a fill without bytes.
    std::string all()
    {
        std::string text;
        for (std::string part; !(part = fill()).empty();)
            text += part;
        TEST_ASSERT_TRUE(s.eos());
        TEST_ASSERT_EQUAL_STRING("", fill().c_str());
        return text;
    }
    std::string answerTo(const std::string &question) { ask(question); return all(); }

    // The messages of the last request, as "role:content|..."
    std::string sent()
    {
        TEST_ASSERT_FALSE(t->bodies.empty());
        psram_json root = psram_json::parse(t->bodies.back(), nullptr, false);
        std::string out;
        for (const psram_json &m : root["messages"])
            out += json_str(m, "role") + ":" + json_str(m, "content") + "|";
        return out;
    }
};

#define CHECK(expected, actual) TEST_ASSERT_EQUAL_STRING(std::string(expected).c_str(), std::string(actual).c_str())

static void test_question_and_answer(void)
{
    Chat c;
    c.t->replies = {events({say("Hello "), say("you"), say("!"), DONE, END}), answer("two")};
    CHECK("", c.fill()); // nothing asked yet
    c.ask("Hi");
    TEST_ASSERT_EQUAL_UINT(0, c.t->bodies.size());
    CHECK("Hello ", c.fill());
    TEST_ASSERT_EQUAL_UINT(1, c.t->bodies.size());
    CHECK("system:sys|user:Hi|", c.sent());
    TEST_ASSERT_FALSE(c.s.eos());
    CHECK("you", c.fill());
    CHECK("!", c.fill());
    CHECK("", c.fill());
    TEST_ASSERT_TRUE(c.s.eos());

    CHECK("two", c.answerTo("next"));
    CHECK("system:sys|user:Hi|assistant:Hello you!|user:next|", c.sent());
    TEST_ASSERT_EQUAL_INT(0, c.t->stops); // read to the end: the connection can stay
}

static void test_question_in_pieces(void)
{
    Chat c;
    c.t->replies = {answer("a"), answer("b")};
    c.write("ONE");
    c.write(" LONG");
    CHECK("", c.fill());
    c.write(" LINE\r\n");
    CHECK("a", c.all());
    CHECK("system:sys|user:one long line|", c.sent());

    c.write("\r");
    CHECK("", c.fill()); // empty lines are ignored
    TEST_ASSERT_EQUAL_UINT(1, c.t->bodies.size());

    c.write(std::string(4097, 'A') + "\r");
    CHECK("?question too long", c.all());
    CHECK("3,\"question too long\"", c.answerTo("/status"));
    TEST_ASSERT_EQUAL_UINT(1, c.t->bodies.size());
    c.write(std::string(4096, 'A') + "\r");
    CHECK("b", c.all());
}

static void test_empty_line_keeps_the_question(void)
{
    Chat c;
    c.t->replies = {events({say("a"), say("b"), DONE, END})};
    c.ask("q");
    c.write("\r");
    CHECK("a", c.fill());
    c.write("\r");
    CHECK("b", c.all());
}

static void test_exact_fill(void)
{
    const std::string piece(512, 'x');
    Chat c;
    c.t->replies = {events({say(piece), say(piece + "yz"), say("end"), DONE, END}), answer("next")};
    c.ask("q");
    CHECK(piece, c.fill());
    CHECK(piece, c.fill());
    CHECK("yz", c.fill());
    CHECK("end", c.fill());
    CHECK("", c.fill());
    CHECK("next", c.answerTo("q2"));
}

// The 0 that ends a fill is not left over for the next question.
static void test_no_stale_end(void)
{
    Chat c;
    c.t->replies = {events({say("one"), say("two")}), answer("next"), answer("last")};
    uint8_t buf[512];
    c.ask("q");
    TEST_ASSERT_EQUAL_UINT(3, c.s.read(buf, sizeof(buf)));
    CHECK("next", c.answerTo("q2"));
    c.ask("q3");
    TEST_ASSERT_EQUAL_UINT(4, c.s.read(buf, sizeof(buf)));
}

static std::deque<Step> silence(int seconds)
{
    std::deque<Step> steps;
    for (int i = 0; i < seconds; i++)
        steps.push_back(i % 3 == 0 ? raw(": keep-alive\n\n", 1000)
                        : i % 3 == 1 ? say("", 1000)
                                     : say("\xe2\x80\x8b", 1000)); // zero width: not to be seen
    return steps;
}

static void test_silent_model(void)
{
    Chat c;
    c.t->replies = {events(silence(500)), answer("ok")};
    uint32_t begin = c.t->clock;
    CHECK("?no answer", c.answerTo("q"));
    TEST_ASSERT_EQUAL_UINT32(60000, c.t->clock - begin);
    TEST_ASSERT_EQUAL_INT(1, c.t->stops);
    CHECK("2,\"no answer\"", c.answerTo("/status"));
    c.answerTo("q2");
    CHECK("system:sys|user:q2|", c.sent());

    std::deque<Step> steps = silence(500);
    steps.push_front(say("text", 20000));
    c.t->replies = {events(steps), answer("ok")};
    c.ask("q3");
    begin = c.t->clock;
    CHECK("text", c.fill());
    TEST_ASSERT_EQUAL_UINT32(20000, c.t->clock - begin);
    c.t->clock += 100000; // the C64 taking its time is not the server's silence
    begin = c.t->clock;
    CHECK("\r?no answer", c.all());
    TEST_ASSERT_EQUAL_UINT32(30000, c.t->clock - begin);
    CHECK("2,\"no answer\"", c.answerTo("/status"));
}

// Connecting counts too, and so does a server that sends nothing at all.
static void test_limit_from_the_start(void)
{
    Chat c;
    c.t->replies = {{200, true, {}, 45000}};
    uint32_t begin = c.t->clock;
    CHECK("?no answer", c.answerTo("q"));
    TEST_ASSERT_EQUAL_UINT32(60000, c.t->clock - begin);

    c.t->replies = {{500, false, {}, 0}}; // the text of an error never comes
    begin = c.t->clock;
    CHECK("?server error 500", c.answerTo("q"));
    TEST_ASSERT_EQUAL_UINT32(60000, c.t->clock - begin);
}

static void test_errors(void)
{
    const struct { Reply reply; const char *text, *status; } cases[] = {
        {{AITransport::NO_CONNECTION, false, {}, 0}, "?cannot connect", "1,\"cannot connect\""},
        {{AITransport::TOO_LATE, false, {}, 0}, "?no answer", "2,\"no answer\""},
        {{AITransport::NO_KEY, false, {}, 0}, "?no key for openai", "3,\"no key for openai\""},
        {json(401, "{}"), "?key refused", "401,\"key refused\""},
        {json(404, "{\"error\":{\"message\":\"no \\\"x\\\"\"}}"), "?no \"x\"", "404,\"no 'x'\""},
        {json(302, ""), "?server error 302", "302,\"server error 302\""},
        {json(200, "{\"error\":\"broken\"}"), "?broken", "200,\"broken\""},
        {events({raw("data: {\"error\":{\"message\":\"overloaded\"}}\n\n")}), "?overloaded", "200,\"overloaded\""},
        {events({LOST}), "?connection lost", "1,\"connection lost\""},
    };
    for (const auto &e : cases)
    {
        Chat c;
        c.t->replies = {e.reply, answer("fine")};
        CHECK(e.text, c.answerTo("failed"));
        CHECK(e.status, c.answerTo("/status"));
        CHECK("fine", c.answerTo("q"));
        CHECK("system:sys|user:q|", c.sent());
        CHECK("0,\"ok\"", c.answerTo("/status"));
    }
}

// INPUT# holds 88 characters.
static void test_long_status(void)
{
    Chat c;
    c.t->replies = {json(400, "{\"error\":\"" + std::string(300, 'x') + "\"}")};
    CHECK("?" + std::string(199, 'x'), c.answerTo("q"));
    CHECK("400,\"" + std::string(80, 'x') + "\"", c.answerTo("/status"));
}

static void test_lost_midway(void)
{
    Chat c;
    c.t->replies = {events({say("half"), LOST}), events({say("part"), raw("data: {\"error\":\"full\"}\n")}), answer("ok")};
    CHECK("half\r?connection lost", c.answerTo("q"));
    CHECK("1,\"connection lost\"", c.answerTo("/status"));
    CHECK("part\r?full", c.answerTo("q2"));
    CHECK("200,\"full\"", c.answerTo("/status"));
    c.answerTo("q3");
    CHECK("system:sys|user:q|assistant:half|user:q2|assistant:part|user:q3|", c.sent());
}

static void test_new_question_interrupts(void)
{
    Chat c;
    c.t->replies = {events({say("one "), say("two " + std::string(600, 'x')), say("never")}), answer("b")};
    c.ask("q");
    CHECK("one ", c.fill());
    TEST_ASSERT_EQUAL_UINT(512, c.fill().size());
    CHECK("b", c.answerTo("q2"));
    TEST_ASSERT_EQUAL_INT(1, c.t->stops);
    CHECK("system:sys|user:q|assistant:one two " + std::string(600, 'x') + "|user:q2|", c.sent());
}

// A CR held back from the stopped answer does not show up later.
static void test_too_long_interrupts(void)
{
    Chat c;
    c.t->replies = {events({say("one\\r"), say("two")}), answer("a")};
    c.ask("q");
    CHECK("one", c.fill());
    c.write(std::string(5000, 'A') + "\r");
    CHECK("?question too long", c.all());
    c.answerTo("q2");
    CHECK("system:sys|user:q|assistant:one\r|user:q2|", c.sent());
}

// It went well as far as it was read, whatever the question before it did.
static void test_status_of_an_interrupted_question(void)
{
    Chat c;
    c.t->replies = {json(401, "{}"), events({say("one "), say("never")})};
    c.answerTo("q");
    CHECK("401,\"key refused\"", c.answerTo("/status"));
    c.ask("q2");
    CHECK("one ", c.fill());
    CHECK("0,\"ok\"", c.answerTo("/status"));
}

static void test_second_question_replaces_first(void)
{
    Chat c;
    c.t->replies = {answer("b"), answer("c")};
    c.write("FIRST\rSECOND\r");
    CHECK("b", c.all());
    CHECK("system:sys|user:second|", c.sent());

    c.ask("third");
    CHECK("0,\"ok\"", c.answerTo("/status"));
    TEST_ASSERT_EQUAL_UINT(1, c.t->bodies.size());
    c.answerTo("fourth");
    CHECK("system:sys|user:second|assistant:b|user:fourth|", c.sent());
}

static void test_commands(void)
{
    Chat c;
    for (int i = 0; i < 9; i++)
        c.t->replies.push_back(answer("a"));
    CHECK("0,\"ok\"", c.answerTo("/status"));

    c.answerTo("q1");
    CHECK("ok", c.answerTo("/new"));
    c.answerTo("q2");
    CHECK("system:sys|user:q2|", c.sent());
    CHECK("ok", c.answerTo("/NEW"));

    CHECK("ok", c.answerTo("/Model  Org/X:1b "));
    c.answerTo("q");
    CHECK("Org/X:1b", json_str(psram_json::parse(c.t->bodies.back(), nullptr, false), "model"));
    CHECK("?model name missing", c.answerTo("/model"));
    c.answerTo("q");
    CHECK("Org/X:1b", json_str(psram_json::parse(c.t->bodies.back(), nullptr, false), "model"));

    c.answerTo("/new");
    CHECK("ok", c.answerTo("/system be a Pirate"));
    c.answerTo("q");
    CHECK("system:be a Pirate|user:q|", c.sent());
    c.answerTo("/new");
    CHECK("ok", c.answerTo("/system"));
    c.answerTo("q");
    CHECK("system:sys|user:q|", c.sent());

    size_t asked = c.t->bodies.size();
    CHECK("?unknown command", c.answerTo("/what"));
    CHECK("?unknown command", c.answerTo("/"));
    TEST_ASSERT_EQUAL_UINT(asked, c.t->bodies.size());

    c.answerTo("/new");
    c.answerTo("//x");
    CHECK("system:sys|user:/x|", c.sent());
}

// A command stops a running answer; /new forgets that one too.
static void test_command_interrupts(void)
{
    Chat c;
    c.t->replies = {events({say("one"), say("two")}), answer("a")};
    c.ask("q");
    CHECK("one", c.fill());
    CHECK("ok", c.answerTo("/new"));
    TEST_ASSERT_EQUAL_INT(1, c.t->stops);
    c.answerTo("q2");
    CHECK("system:sys|user:q2|", c.sent());
}

static void test_plain_json_reply(void)
{
    const std::string text(700, 'x');
    const std::string body = "{\"choices\":[{\"message\":{\"content\":\"A\\n" + text + "\"}}]}";
    Chat c;
    c.t->replies = {{200, false, {raw(body.substr(0, 40)), raw(body.substr(40)), END}, 0}, answer("b")};
    CHECK("A\r" + text, c.answerTo("q"));
    TEST_ASSERT_EQUAL_INT(0, c.t->stops);
    c.answerTo("q2");
    CHECK("system:sys|user:q|assistant:A\n" + text + "|user:q2|", c.sent());
}

static void test_empty_answer(void)
{
    Chat c;
    c.t->replies = {events({say(""), DONE, END}), events({END}), json(200, "{}"), answer("a")};
    for (int i = 0; i < 3; i++)
    {
        CHECK("?no answer", c.answerTo("q"));
        CHECK("2,\"no answer\"", c.answerTo("/status"));
    }
    c.answerTo("q2");
    CHECK("system:sys|user:q2|", c.sent());
}

static void test_last_event_without_newline(void)
{
    std::string last = event("b");
    last.resize(last.size() - 2);
    Chat c;
    c.t->replies = {events({say("a"), raw(last), END})};
    CHECK("ab", c.answerTo("q"));
    CHECK("0,\"ok\"", c.answerTo("/status"));
}

static void test_text_held_back(void)
{
    Chat c;
    c.t->replies = {events({say("a\\r"), say("\\nb\\r"), DONE, END})};
    CHECK("a\rb\r", c.answerTo("q"));
}

// The server says [DONE] but keeps the reply open: a short wait, then give up.
static void test_done_without_end(void)
{
    Chat c;
    c.t->replies = {events({say("a"), DONE})};
    uint32_t begin = c.t->clock;
    CHECK("a", c.answerTo("q"));
    TEST_ASSERT_TRUE(c.t->clock - begin <= 1000);
    TEST_ASSERT_EQUAL_INT(1, c.t->stops);
    CHECK("0,\"ok\"", c.answerTo("/status"));
}

static void test_long_answer_remembered_in_part(void)
{
    Chat c;
    std::deque<Step> steps;
    for (int i = 0; i < 20; i++)
        steps.push_back(say(std::string(1000, 'x')));
    steps[8].bytes = event(std::string(191, 'x') + "\xc3\xa9" + std::string(807, 'x')); // across byte 8192
    steps.push_back(DONE);
    steps.push_back(END);
    c.t->replies = {events(steps), answer("a")};
    TEST_ASSERT_EQUAL_UINT(19999, c.answerTo("q").size());
    c.answerTo("q2");
    CHECK("system:sys|user:q|assistant:" + std::string(8191, 'x') + "|user:q2|", c.sent());
}

static void test_open_needs_read_and_write(void)
{
    auto t = std::make_shared<FakeTransport>();
    AIMStream s("ai://", t, AIProvider{});
    TEST_ASSERT_FALSE(s.open(std::ios_base::in));
    TEST_ASSERT_FALSE(s.open(std::ios_base::out));
    TEST_ASSERT_FALSE(s.isOpen());
    uint8_t b = '\r';
    TEST_ASSERT_EQUAL_UINT(0, s.write(&b, 1));
    TEST_ASSERT_EQUAL_UINT(0, s.read(&b, 1));
    TEST_ASSERT_TRUE(s.open(std::ios_base::in | std::ios_base::out));
    TEST_ASSERT_TRUE(s.isOpen());
}

static void test_close_stops_and_releases(void)
{
    auto t = std::make_shared<FakeTransport>();
    {
        AIMStream s("ai://", t, AIProvider{});
        t->replies = {events({say("a"), say("b")})};
        s.open(std::ios_base::in | std::ios_base::out);
        s.write((const uint8_t *)"Q\r", 2);
        uint8_t buf[512];
        TEST_ASSERT_EQUAL_UINT(1, s.read(buf, sizeof(buf)));
        s.close();
        TEST_ASSERT_FALSE(s.isOpen());
        TEST_ASSERT_EQUAL_UINT(0, s.read(buf, sizeof(buf)));
        s.close();
    }
    TEST_ASSERT_EQUAL_INT(1, t->stops);
    TEST_ASSERT_EQUAL_INT(1, t->closes);
}

void runStreamTests(void)
{
    RUN_TEST(test_question_and_answer);
    RUN_TEST(test_question_in_pieces);
    RUN_TEST(test_empty_line_keeps_the_question);
    RUN_TEST(test_exact_fill);
    RUN_TEST(test_no_stale_end);
    RUN_TEST(test_silent_model);
    RUN_TEST(test_limit_from_the_start);
    RUN_TEST(test_errors);
    RUN_TEST(test_long_status);
    RUN_TEST(test_lost_midway);
    RUN_TEST(test_new_question_interrupts);
    RUN_TEST(test_too_long_interrupts);
    RUN_TEST(test_status_of_an_interrupted_question);
    RUN_TEST(test_second_question_replaces_first);
    RUN_TEST(test_commands);
    RUN_TEST(test_command_interrupts);
    RUN_TEST(test_plain_json_reply);
    RUN_TEST(test_empty_answer);
    RUN_TEST(test_last_event_without_newline);
    RUN_TEST(test_text_held_back);
    RUN_TEST(test_done_without_end);
    RUN_TEST(test_long_answer_remembered_in_part);
    RUN_TEST(test_open_needs_read_and_write);
    RUN_TEST(test_close_stops_and_releases);
}
