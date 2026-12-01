// cast:// pure core tests.  pio test -e native -f native/test_cast
#include <unity.h>
#include "cast_command.h"

void setUp() {}
void tearDown() {}

static const std::vector<std::string> ROOTS = {"/.www/", "/sd/.www/"};

void test_parse_play_keeps_case()
{
    CastCommand c; std::string e;
    TEST_ASSERT_TRUE(castParseCommand("PLAY https://youtu.be/dQw4w9WgXcQ\r", c, e));
    TEST_ASSERT_TRUE(c.verb == CastVerb::Play);
    TEST_ASSERT_EQUAL_STRING("https://youtu.be/dQw4w9WgXcQ", c.arg.c_str());
}
void test_parse_seek_forms()
{
    CastCommand c; std::string e;
    TEST_ASSERT_TRUE(castParseCommand("seek 90", c, e));
    TEST_ASSERT_EQUAL(90, c.seconds); TEST_ASSERT_FALSE(c.relative);
    TEST_ASSERT_TRUE(castParseCommand("seek +30", c, e));
    TEST_ASSERT_EQUAL(30, c.seconds); TEST_ASSERT_TRUE(c.relative);
    TEST_ASSERT_TRUE(castParseCommand("seek -15", c, e));
    TEST_ASSERT_EQUAL(-15, c.seconds); TEST_ASSERT_TRUE(c.relative);
    e.clear();
    TEST_ASSERT_FALSE(castParseCommand("seek x", c, e));
    TEST_ASSERT_FALSE(e.empty());
}
void test_parse_ff_rew_default()
{
    CastCommand c; std::string e;
    TEST_ASSERT_TRUE(castParseCommand("ff", c, e));
    TEST_ASSERT_TRUE(c.verb == CastVerb::FastForward); TEST_ASSERT_EQUAL(30, c.seconds);
    TEST_ASSERT_TRUE(castParseCommand("rew 10", c, e));
    TEST_ASSERT_TRUE(c.verb == CastVerb::Rewind); TEST_ASSERT_EQUAL(10, c.seconds);
}
void test_parse_unknown_verb()
{
    CastCommand c; std::string e;
    TEST_ASSERT_FALSE(castParseCommand("volume 5", c, e));
    TEST_ASSERT_FALSE(e.empty());
}
void test_youtube_id_forms()
{
    std::string id;
    const char *ok[] = {"https://www.youtube.com/watch?v=dQw4w9WgXcQ&t=10", "youtu.be/dQw4w9WgXcQ?si=x",
                        "https://m.youtube.com/shorts/dQw4w9WgXcQ"};
    for (auto l : ok)
    {
        id.clear();
        TEST_ASSERT_TRUE(castYouTubeId(l, id));
        TEST_ASSERT_EQUAL_STRING("dQw4w9WgXcQ", id.c_str());
    }
    TEST_ASSERT_FALSE(castYouTubeId("https://example.com/a.mp4", id));
}
void test_local_url_encodes_segments()
{
    std::string u, e;
    TEST_ASSERT_TRUE(castLocalUrl("/sd/my music/a#b.mp3", "192.168.1.20", ROOTS, u, e));
    TEST_ASSERT_EQUAL_STRING("http://192.168.1.20/sd/my%20music/a%23b.mp3", u.c_str());
}
void test_local_url_refuses_web_root()
{
    std::string u, e;
    TEST_ASSERT_FALSE(castLocalUrl("/.www/x.mp3", "1.2.3.4", ROOTS, u, e));
    TEST_ASSERT_FALSE(e.empty());
    e.clear();
    TEST_ASSERT_FALSE(castLocalUrl("/sd/.www/x.mp3", "1.2.3.4", ROOTS, u, e));
    TEST_ASSERT_FALSE(e.empty());
}
void test_local_url_rejects_dot_segments()
{
    std::string u, e;
    TEST_ASSERT_FALSE(castLocalUrl("/sd/../.www/x.mp3", "1.2.3.4", ROOTS, u, e));
    TEST_ASSERT_EQUAL_STRING("invalid path", e.c_str());
    TEST_ASSERT_FALSE(castLocalUrl("/sd/./a.mp3", "1.2.3.4", ROOTS, u, e));
}
void test_local_url_collapses_slashes()
{
    std::string u, e;
    TEST_ASSERT_FALSE(castLocalUrl("/sd//.www/x.mp3", "1.2.3.4", ROOTS, u, e));
    TEST_ASSERT_TRUE(castLocalUrl("/sd//music/a.mp3", "1.2.3.4", ROOTS, u, e));
    TEST_ASSERT_EQUAL_STRING("http://1.2.3.4/sd/music/a.mp3", u.c_str());
}
void test_status_control_chars_become_spaces()
{
    CastStatus s; s.source = "a\rb\nc";
    TEST_ASSERT_EQUAL_STRING("idle,,,\"a b c\"\r", castFormatStatus(s).c_str());
}
void test_parse_seek_out_of_range()
{
    CastCommand c; std::string e;
    TEST_ASSERT_FALSE(castParseCommand("seek 99999999999", c, e));
    TEST_ASSERT_FALSE(e.empty());
}
void test_resolve_local_missing()
{
    CastMedia m; std::string e;
    TEST_ASSERT_FALSE(castResolveMedia("/sd/a.mp3", "1.2.3.4", ROOTS, [](const std::string &) { return false; }, m, e));
    TEST_ASSERT_EQUAL_STRING("file not found", e.c_str());
}
void test_resolve_kinds()
{
    CastMedia m; std::string e;
    auto ok = [](const std::string &) { return true; };
    TEST_ASSERT_TRUE(castResolveMedia("https://youtu.be/dQw4w9WgXcQ", "1.2.3.4", ROOTS, ok, m, e));
    TEST_ASSERT_TRUE(m.kind == CastMedia::YouTube);
    TEST_ASSERT_TRUE(castResolveMedia("/sd/a.mp3", "1.2.3.4", ROOTS, ok, m, e));
    TEST_ASSERT_TRUE(m.audio);
    TEST_ASSERT_EQUAL_STRING("http://1.2.3.4/sd/a.mp3", m.value.c_str());
    TEST_ASSERT_FALSE(castResolveMedia("ftp://x", "1.2.3.4", ROOTS, ok, m, e));
    TEST_ASSERT_EQUAL_STRING("unsupported link", e.c_str());
}
void test_status_full()
{
    CastStatus s; s.state = CastState::Playing; s.position = 42; s.duration = 212; s.source = "youtube:dQw4w9WgXcQ";
    TEST_ASSERT_EQUAL_STRING("playing,42,212,\"youtube:dQw4w9WgXcQ\"\r", castFormatStatus(s).c_str());
}
void test_status_unknown_fields_empty()
{
    CastStatus s; s.state = CastState::Paused; s.position = 10; s.source = "http://x/a.mp3";
    TEST_ASSERT_EQUAL_STRING("paused,10,,\"http://x/a.mp3\"\r", castFormatStatus(s).c_str());
    TEST_ASSERT_EQUAL_STRING("idle,,,\"\"\r", castFormatStatus(CastStatus()).c_str());
}
void test_status_error_uses_message()
{
    CastStatus s; s.state = CastState::Error; s.error = "not supported";
    TEST_ASSERT_EQUAL_STRING("error,,,\"not supported\"\r", castFormatStatus(s).c_str());
}
void test_status_quote_in_source()
{
    CastStatus s; s.source = "a\"b";
    TEST_ASSERT_EQUAL_STRING("idle,,,\"a'b\"\r", castFormatStatus(s).c_str());
}
static void feedS(CastLineBuffer &b, const std::string &s) { b.feed((const uint8_t *)s.data(), s.size()); }
void test_line_buffer_split_writes()
{
    CastLineBuffer b; std::string l; bool o;
    feedS(b, "pla"); feedS(b, "y http://a/b");
    TEST_ASSERT_FALSE(b.next(l, o));
    feedS(b, "\r");
    TEST_ASSERT_TRUE(b.next(l, o));
    TEST_ASSERT_EQUAL_STRING("play http://a/b", l.c_str()); TEST_ASSERT_FALSE(o);
    TEST_ASSERT_FALSE(b.next(l, o));
}
void test_line_buffer_overflow()
{
    CastLineBuffer b; std::string l; bool o = false;
    feedS(b, std::string(1100, 'a')); feedS(b, "\r");
    TEST_ASSERT_TRUE(b.next(l, o)); TEST_ASSERT_TRUE(o);
    feedS(b, "stop\n");
    TEST_ASSERT_TRUE(b.next(l, o)); TEST_ASSERT_FALSE(o);
    TEST_ASSERT_EQUAL_STRING("stop", l.c_str());
}
void test_assign_names_merge_dedupe()
{
    std::vector<CastDevice> d(5);
    d[0].name = "Roku"; d[0].type = CastType::Roku; d[0].ip = "1.1.1.1";
    d[1].name = "Roku2"; d[1].type = CastType::Roku; d[1].ip = "1.1.1.1";
    d[2].name = "TV"; d[2].type = CastType::Tizen; d[2].ip = "1.1.1.2";
    d[3].name = "TV"; d[3].type = CastType::Tizen; d[3].ip = "1.1.1.3";
    d[4].name = ""; d[4].type = CastType::FireTV; d[4].ip = "1.1.1.4";
    castAssignNames(d);
    TEST_ASSERT_EQUAL(4, (int)d.size());
    TEST_ASSERT_EQUAL_STRING("roku", d[0].name.c_str());
    TEST_ASSERT_EQUAL_STRING("tv", d[1].name.c_str());
    TEST_ASSERT_EQUAL_STRING("tv 2", d[2].name.c_str());
    TEST_ASSERT_EQUAL_STRING("1.1.1.4", d[3].name.c_str());
}
void test_name_matches_wildcard()
{
    TEST_ASSERT_TRUE(castNameMatches("living room tv", "LIVING*"));
    TEST_ASSERT_FALSE(castNameMatches("tv 2", "tv"));
}
void test_unsupported_driver()
{
    UnsupportedCastDriver d; CastStatus s;
    TEST_ASSERT_FALSE(d.pause().ok);
    TEST_ASSERT_TRUE(d.status(s).ok);
    TEST_ASSERT_TRUE(s.state == CastState::Error);
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_parse_play_keeps_case); RUN_TEST(test_parse_seek_forms);
    RUN_TEST(test_parse_ff_rew_default); RUN_TEST(test_parse_unknown_verb);
    RUN_TEST(test_youtube_id_forms); RUN_TEST(test_local_url_encodes_segments);
    RUN_TEST(test_local_url_refuses_web_root); RUN_TEST(test_resolve_local_missing);
    RUN_TEST(test_resolve_kinds); RUN_TEST(test_local_url_rejects_dot_segments);
    RUN_TEST(test_local_url_collapses_slashes); RUN_TEST(test_status_control_chars_become_spaces);
    RUN_TEST(test_parse_seek_out_of_range); RUN_TEST(test_status_full);
    RUN_TEST(test_status_unknown_fields_empty); RUN_TEST(test_status_error_uses_message);
    RUN_TEST(test_status_quote_in_source); RUN_TEST(test_line_buffer_split_writes);
    RUN_TEST(test_line_buffer_overflow); RUN_TEST(test_assign_names_merge_dedupe);
    RUN_TEST(test_name_matches_wildcard); RUN_TEST(test_unsupported_driver);
    return UNITY_END();
}
