// Meatloaf - A Commodore 64/128 multi-device emulator
// https://github.com/idolpx/meatloaf
// Copyright(C) 2026 James Johnston
//
// Meatloaf is free software : you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// Meatloaf is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with Meatloaf. If not, see <http://www.gnu.org/licenses/>.

// cast:// pure core tests.  pio test -e native -f native/test_cast
#include <unity.h>
#include <cmath>
#include <climits>
#include <cstdio>
#include <sys/stat.h>
#include <unistd.h>
#include "cast_command.h"
#include "cast_stream.h"
#include "string_utils.h"
#include "cast_ssdp.h"
#include "cast_roku_xml.h"
#include "cast_sonos_xml.h"
#include "cast_sonos_ws.h"
#include <json.hpp>
#include "cast_v2.h"
#include "cast_chromecast_json.h"
#include "cast_airplay_proto.h"
#include "cast_youtube_lounge.h"
#include "fixtures/fixtures.h"
#include "fixtures/airplay_fixtures.h"
#include "cast_adb.h"
#include <mbedtls/asn1.h>
#include <mbedtls/bignum.h>
#include <mbedtls/pem.h>
#include <mbedtls/pk.h>
#include <mbedtls/rsa.h>
#include "fixtures/adbkey_fixture.h"

// A scratch folder for the adb key file writes.
static const std::string KEY_DIR = "test_cast_scratch";
static const std::string KEY_PATH = KEY_DIR + "/adbkey";
static const std::string KEY_TMP = KEY_PATH + ".tmp";
static const std::string KEY_BLOCKER = KEY_DIR + "/blocker";

void setUp() {}
void tearDown()
{
    remove(KEY_PATH.c_str());
    remove(KEY_TMP.c_str());
    remove((KEY_BLOCKER + "/x").c_str());
    rmdir(KEY_BLOCKER.c_str());
    rmdir(KEY_DIR.c_str());
}

static const std::vector<std::string> ROOTS = {"/.www/", "/sd/.www/"};

void test_parse_play_keeps_case()
{
    CastCommand c; std::string e;
    TEST_ASSERT_TRUE(castParseCommand("PLAY https://youtu.be/dQw4w9WgXcQ\r", c, e));
    TEST_ASSERT_TRUE(c.verb == CastVerb::Play);
    TEST_ASSERT_EQUAL_STRING("https://youtu.be/dQw4w9WgXcQ", c.arg.c_str());
}
void test_parse_play_without_link_resumes()
{
    CastCommand c; std::string e;
    TEST_ASSERT_TRUE(castParseCommand("play", c, e));
    TEST_ASSERT_TRUE(c.verb == CastVerb::Resume);
    TEST_ASSERT_TRUE(castParseCommand("PLAY \r", c, e));
    TEST_ASSERT_TRUE(c.verb == CastVerb::Resume);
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
void test_parse_next_prev()
{
    CastCommand c; std::string e;
    TEST_ASSERT_TRUE(castParseCommand("next", c, e));
    TEST_ASSERT_TRUE(c.verb == CastVerb::Next);
    TEST_ASSERT_TRUE(castParseCommand("prev", c, e));
    TEST_ASSERT_TRUE(c.verb == CastVerb::Prev);
    TEST_ASSERT_TRUE(castParseCommand("PREVIOUS", c, e));
    TEST_ASSERT_TRUE(c.verb == CastVerb::Prev);
    e.clear();
    TEST_ASSERT_FALSE(castParseCommand("next 2", c, e));
    TEST_ASSERT_FALSE(e.empty());
    e.clear();
    TEST_ASSERT_FALSE(castParseCommand("prev x", c, e));
    TEST_ASSERT_FALSE(e.empty());
}
void test_parse_unknown_verb()
{
    CastCommand c; std::string e;
    TEST_ASSERT_FALSE(castParseCommand("eject 5", c, e));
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
    TEST_ASSERT_FALSE(castYouTubeId("youtu.be/abc def", id));
    TEST_ASSERT_FALSE(castYouTubeId("youtu.be/ab\"c", id));
    TEST_ASSERT_FALSE(castYouTubeId("https://www.youtube.com/watch?v=a%20b", id));
}
void test_status_cut_lands_on_character_boundary()
{
    CastStatus s; s.state = CastState::Playing; s.position = 1; s.duration = 2;
    for (int pad = 0; pad < 6; pad++)
    {
        s.source = std::string(pad, 'a');
        for (int i = 0; i < 30; i++) s.source += "\xF0\x9F\x8E\xB5"; // music note emoji
        std::string o = castFormatStatus(s);
        TEST_ASSERT_TRUE(o.size() <= 88);
        size_t q = o.find("...");
        TEST_ASSERT_TRUE(q != std::string::npos);
        unsigned char c = (unsigned char)o[q + 3];
        TEST_ASSERT_TRUE((c & 0xC0) != 0x80); // not a continuation byte
    }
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
void test_status_long_source_fits_input_buffer()
{
    CastStatus s; s.state = CastState::Playing; s.position = 42; s.duration = 212;
    s.source = "http://192.168.1.50/very/long/path/to/some/media/file-name-that-goes-on-and-on-forever-and-ever.mp4";
    std::string o = castFormatStatus(s);
    TEST_ASSERT_EQUAL(88, (int)o.size());
    TEST_ASSERT_EQUAL('\r', o.back());
    TEST_ASSERT_EQUAL_STRING_LEN("playing,42,212,\"...", o.c_str(), 19);
    TEST_ASSERT_TRUE(o.find("forever-and-ever.mp4\"\r") != std::string::npos);
    s.state = CastState::Error; s.error = std::string(500, 'x');
    TEST_ASSERT_TRUE(castFormatStatus(s).size() <= 88);
}
void test_dedupe_by_ip_prefers_a_driver()
{
    std::vector<CastDevice> d(4);
    d[0].type = CastType::AppleTV; d[0].ip = "192.168.1.10"; d[0].name = "Living Room";
    d[1].type = CastType::Chromecast; d[1].ip = "192.168.1.20"; d[1].name = "Kitchen";
    d[2].type = CastType::Roku; d[2].ip = "192.168.1.10"; d[2].name = "";
    d[3].type = CastType::AppleTV; d[3].ip = "192.168.1.30"; d[3].name = "Den";
    castDedupeByIp(d);
    TEST_ASSERT_EQUAL(3, (int)d.size());
    TEST_ASSERT_TRUE(d[0].type == CastType::Roku);              // the stub lost to the driver
    TEST_ASSERT_EQUAL_STRING("Living Room", d[0].name.c_str()); // but its name was kept
    TEST_ASSERT_EQUAL_STRING("192.168.1.20", d[1].ip.c_str());
    TEST_ASSERT_EQUAL_STRING("192.168.1.30", d[2].ip.c_str());
}
void test_assign_names_path_hostile()
{
    {
        std::vector<CastDevice> h(1);
        h[0].ip = "1.2.3.5"; h[0].type = CastType::Roku; h[0].name = "a,b*c?d=e\"f";
        castAssignNames(h);
        TEST_ASSERT_EQUAL_STRING("a-b-c-d-e-f", h[0].name.c_str());
    }
    std::vector<CastDevice> d(1);
    d[0].ip = "1.2.3.4"; d[0].type = CastType::Roku; d[0].name = "Kids TV / Den: 2";
    castAssignNames(d);
    TEST_ASSERT_EQUAL_STRING("kids tv - den- 2", d[0].name.c_str());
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

// ---- CASTMStream ----
struct FakeDriver : CastDriver
{
    std::vector<std::string> calls;
    CastMedia last_media;
    CastStatus st;
    int status_calls = 0;
    CastResult pause_result = CastResult::Ok();
    CastResult play(const CastMedia &m) override { calls.push_back("play"); last_media = m; return CastResult::Ok(); }
    CastResult pause() override { calls.push_back("pause"); return pause_result; }
    CastResult resume() override { calls.push_back("resume"); return CastResult::Ok(); }
    CastResult stop() override { calls.push_back("stop"); return CastResult::Ok(); }
    CastResult seekTo(int32_t) override { calls.push_back("seekTo"); return CastResult::Ok(); }
    CastResult seekBy(int32_t) override { calls.push_back("seekBy"); return CastResult::Ok(); }
    CastResult fastForward(int32_t) override { calls.push_back("ff"); return CastResult::Ok(); }
    CastResult rewind(int32_t) override { calls.push_back("rew"); return CastResult::Ok(); }
    CastResult next() override { calls.push_back("next"); return CastResult::Ok(); }
    CastResult previous() override { calls.push_back("prev"); return CastResult::Ok(); }
    CastResult status(CastStatus &s) override { status_calls++; s = st; return CastResult::Ok(); }
    bool install_default = false; // true: behave like a driver that does not override installPlayer
    CastResult installPlayer(const std::string &pw) override
    {
        if (install_default) return CastDriver::installPlayer(pw);
        calls.push_back("install:" + pw);
        return CastResult::Ok();
    }
};

static std::shared_ptr<CASTMStream> mk(std::shared_ptr<CastDriver> d, bool local_ok = true)
{
    auto s = std::make_shared<CASTMStream>("cast://tv", d, "192.168.1.5", ROOTS,
                                           [local_ok](const std::string &) { return local_ok; });
    s->open(std::ios_base::in | std::ios_base::out);
    return s;
}
static void put(CASTMStream &s, const std::string &utf8)
{
    std::string p = mstr::toPETSCII2(utf8);
    s.write((const uint8_t *)p.data(), (uint32_t)p.size());
}
static std::string get(CASTMStream &s, uint32_t cap, uint32_t &n)
{
    uint8_t buf[600];
    n = s.read(buf, cap);
    return std::string((char *)buf, n);
}

void test_stream_write_dispatches_play_youtube()
{
    auto d = std::make_shared<FakeDriver>();
    auto s = mk(d);
    put(*s, "play https://youtu.be/dQw4w9WgXcQ\r");
    TEST_ASSERT_EQUAL(1, (int)d->calls.size());
    TEST_ASSERT_EQUAL_STRING("play", d->calls[0].c_str());
    TEST_ASSERT_TRUE(d->last_media.kind == CastMedia::YouTube);
    TEST_ASSERT_EQUAL_STRING("dQw4w9WgXcQ", d->last_media.value.c_str());
}
void test_stream_next_prev_dispatch()
{
    auto d = std::make_shared<FakeDriver>();
    auto s = mk(d);
    put(*s, "next\r");
    put(*s, "prev\r");
    TEST_ASSERT_EQUAL(2, (int)d->calls.size());
    TEST_ASSERT_EQUAL_STRING("next", d->calls[0].c_str());
    TEST_ASSERT_EQUAL_STRING("prev", d->calls[1].c_str());
}
void test_stream_read_alternates_line_then_zero()
{
    auto d = std::make_shared<FakeDriver>();
    d->st.state = CastState::Playing; d->st.position = 5; d->st.duration = 100;
    auto s = mk(d);
    std::string want = mstr::toPETSCII2(castFormatStatus(d->st));
    uint32_t n;
    std::string a = get(*s, 512, n);
    TEST_ASSERT_EQUAL((int)want.size(), (int)n);
    TEST_ASSERT_TRUE(a == want);
    get(*s, 512, n); TEST_ASSERT_EQUAL(0, (int)n);
    get(*s, 512, n); TEST_ASSERT_EQUAL((int)want.size(), (int)n);
    TEST_ASSERT_EQUAL(2, d->status_calls);
}
void test_stream_error_line_once()
{
    auto d = std::make_shared<FakeDriver>();
    d->pause_result = CastResult::Fail("boom");
    d->st.state = CastState::Idle;
    auto s = mk(d);
    put(*s, "pause\r");
    uint32_t n;
    std::string a = get(*s, 512, n);
    TEST_ASSERT_TRUE(a == mstr::toPETSCII2("error,,,\"boom\"\r"));
    get(*s, 512, n); TEST_ASSERT_EQUAL(0, (int)n);
    std::string b = get(*s, 512, n);
    TEST_ASSERT_TRUE(b == mstr::toPETSCII2(castFormatStatus(d->st)));
    TEST_ASSERT_EQUAL(1, d->status_calls);
}
void test_stream_write_discards_partial_line()
{
    auto d = std::make_shared<FakeDriver>();
    d->st.state = CastState::Playing; d->st.position = 1; d->st.duration = 2;
    auto s = mk(d);
    uint32_t n;
    get(*s, 3, n); TEST_ASSERT_EQUAL(3, (int)n);
    put(*s, "stop\r");
    std::string a = get(*s, 512, n);
    TEST_ASSERT_TRUE(a == mstr::toPETSCII2(castFormatStatus(d->st)));
}
void test_stream_local_file_rejected()
{
    auto d = std::make_shared<FakeDriver>();
    auto s = mk(d, false);
    put(*s, "play /sd/x.d64/song.mp3\r");
    uint32_t n;
    std::string a = get(*s, 512, n);
    TEST_ASSERT_TRUE(a == mstr::toPETSCII2("error,,,\"file not found\"\r"));
    TEST_ASSERT_EQUAL(0, (int)d->calls.size());
}
void test_stream_unsupported_driver()
{
    auto s = mk(std::make_shared<UnsupportedCastDriver>());
    put(*s, "pause\r");
    uint32_t n;
    std::string a = get(*s, 512, n);
    TEST_ASSERT_TRUE(a == mstr::toPETSCII2("error,,,\"not supported\"\r"));
}
void test_stream_overlong_line_error()
{
    auto d = std::make_shared<FakeDriver>();
    auto s = mk(d);
    put(*s, std::string(1100, 'a') + "\r");
    uint32_t n;
    std::string a = get(*s, 512, n);
    TEST_ASSERT_TRUE(a == mstr::toPETSCII2("error,,,\"line too long\"\r"));
    TEST_ASSERT_EQUAL(0, (int)d->calls.size());
}

void test_ssdp_request_format()
{
    std::string r = ssdpSearchRequest("roku:ecp", 2);
    TEST_ASSERT_TRUE(r.find("M-SEARCH * HTTP/1.1\r\n") == 0);
    TEST_ASSERT_TRUE(r.find("ST: roku:ecp\r\n") != std::string::npos);
    TEST_ASSERT_TRUE(r.find("MX: 2\r\n") != std::string::npos);
    TEST_ASSERT_TRUE(r.size() > 4 && r.compare(r.size() - 4, 4, "\r\n\r\n") == 0);
}
void test_ssdp_parse_roku_response()
{
    SsdpResponse o;
    TEST_ASSERT_TRUE(ssdpParseResponse(kSsdpRoku, o));
    TEST_ASSERT_EQUAL_STRING("192.168.1.50", o.ip.c_str());
    TEST_ASSERT_EQUAL(8060, o.port);
    TEST_ASSERT_EQUAL_STRING("roku:ecp", o.st.c_str());
    TEST_ASSERT_EQUAL_STRING("http://192.168.1.50:8060/", o.location.c_str());
    TEST_ASSERT_FALSE(ssdpParseResponse("HTTP/1.1 200 OK\r\nst: x\r\n\r\n", o));
}
void test_ssdp_friendly_name()
{
    TEST_ASSERT_EQUAL_STRING("Living Room TV", ssdpFriendlyName(kUpnpDesc).c_str());
    TEST_ASSERT_EQUAL_STRING("", ssdpFriendlyName("<root/>").c_str());
}
void test_roku_media_player_playing()
{
    CastStatus s;
    TEST_ASSERT_TRUE(rokuParseMediaPlayer(kRokuPlaying, s));
    TEST_ASSERT_TRUE(s.state == CastState::Playing);
    TEST_ASSERT_EQUAL(12, s.position);
    TEST_ASSERT_EQUAL(212, s.duration);
    CastStatus p;
    TEST_ASSERT_TRUE(rokuParseMediaPlayer(kRokuPaused, p));
    TEST_ASSERT_TRUE(p.state == CastState::Paused);
    TEST_ASSERT_EQUAL(5, p.position);
}
void test_roku_media_player_none_idle()
{
    CastStatus s;
    TEST_ASSERT_TRUE(rokuParseMediaPlayer(kRokuNone, s));
    TEST_ASSERT_TRUE(s.state == CastState::Idle);
    TEST_ASSERT_EQUAL(-1, s.position);
    TEST_ASSERT_EQUAL(-1, s.duration);
    TEST_ASSERT_FALSE(rokuParseMediaPlayer("garbage", s));
}
void test_roku_play_paths()
{
    CastMedia y; y.kind = CastMedia::YouTube; y.value = "dQw4w9WgXcQ";
    TEST_ASSERT_EQUAL_STRING("/launch/837?contentId=dQw4w9WgXcQ&mediaType=movie", rokuLaunchPath(y).c_str());
    CastMedia m; m.value = "https://x/v.mp4?a=1&b=2"; m.media = CastKind::Video;
    TEST_ASSERT_EQUAL_STRING("/launch/dev?u=https%3A%2F%2Fx%2Fv.mp4%3Fa%3D1%26b%3D2&t=v", rokuLaunchPath(m).c_str());
    m.media = CastKind::Audio; m.value = "http://a/b c.mp3";
    TEST_ASSERT_EQUAL_STRING("/launch/dev?u=http%3A%2F%2Fa%2Fb%20c.mp3&t=a", rokuLaunchPath(m).c_str());
    m.media = CastKind::Unknown; m.value = "https://s/mp3-128";
    TEST_ASSERT_EQUAL_STRING("/launch/dev?u=https%3A%2F%2Fs%2Fmp3-128", rokuLaunchPath(m).c_str());
    m.media = CastKind::Image; m.value = "http://p/a.jpg";
    TEST_ASSERT_EQUAL_STRING("/launch/dev?u=http%3A%2F%2Fp%2Fa.jpg&t=i", rokuLaunchPath(m).c_str());
    m.value = "";
    TEST_ASSERT_EQUAL_STRING("", rokuLaunchPath(m).c_str());
}
void test_roku_play_key_decision()
{
    TEST_ASSERT_EQUAL(1, rokuPlayKeyAction(false, CastState::Playing));
    TEST_ASSERT_EQUAL(0, rokuPlayKeyAction(false, CastState::Paused));
    TEST_ASSERT_EQUAL(1, rokuPlayKeyAction(true, CastState::Paused));
    TEST_ASSERT_EQUAL(0, rokuPlayKeyAction(true, CastState::Playing));
    TEST_ASSERT_EQUAL(0, rokuPlayKeyAction(true, CastState::Buffering));
    TEST_ASSERT_EQUAL(0, rokuPlayKeyAction(false, CastState::Buffering));
    TEST_ASSERT_EQUAL(-1, rokuPlayKeyAction(true, CastState::Idle));
    TEST_ASSERT_EQUAL(-1, rokuPlayKeyAction(false, CastState::Idle));
    TEST_ASSERT_EQUAL(-1, rokuPlayKeyAction(true, CastState::Error));
}
void test_roku_plugin_id()
{
    TEST_ASSERT_EQUAL_STRING("837", rokuPluginId(kRokuPlaying).c_str());
    TEST_ASSERT_EQUAL_STRING("", rokuPluginId(kRokuNone).c_str());
}
void test_roku_device_name_fallback()
{
    TEST_ASSERT_EQUAL_STRING("Den", rokuParseDeviceName(kRokuDeviceInfo).c_str());
    TEST_ASSERT_EQUAL_STRING("Roku Ultra", rokuParseDeviceName(kRokuDeviceInfoFriendlyOnly).c_str());
    TEST_ASSERT_EQUAL_STRING("", rokuParseDeviceName("<device-info/>").c_str());
}
void test_castv2_encode_matches_protoc()
{
    CastV2Message m;
    m.source = "sender-0"; m.dest = "receiver-0";
    m.ns = "urn:x-cast:com.google.cast.tp.connection";
    m.payload = "{\"type\":\"CONNECT\"}";
    std::string e = castV2Encode(m);
    size_t n = sizeof(kConnectBody);
    TEST_ASSERT_EQUAL(n + 4, e.size());
    TEST_ASSERT_EQUAL(0, (uint8_t)e[0]); TEST_ASSERT_EQUAL(0, (uint8_t)e[1]);
    TEST_ASSERT_EQUAL((n >> 8) & 0xFF, (uint8_t)e[2]); TEST_ASSERT_EQUAL(n & 0xFF, (uint8_t)e[3]);
    TEST_ASSERT_EQUAL_MEMORY(kConnectBody, e.data() + 4, n);
}
void test_castv2_decode_roundtrip_and_truncation()
{
    CastV2Message o;
    TEST_ASSERT_TRUE(castV2Decode(kConnectBody, sizeof(kConnectBody), o));
    TEST_ASSERT_EQUAL_STRING("sender-0", o.source.c_str());
    TEST_ASSERT_EQUAL_STRING("receiver-0", o.dest.c_str());
    TEST_ASSERT_EQUAL_STRING("urn:x-cast:com.google.cast.tp.connection", o.ns.c_str());
    TEST_ASSERT_EQUAL_STRING("{\"type\":\"CONNECT\"}", o.payload.c_str());
    TEST_ASSERT_FALSE(castV2Decode(kConnectBody, sizeof(kConnectBody) - 1, o));
    std::string e = castV2Encode(o);
    CastV2Message r;
    TEST_ASSERT_TRUE(castV2Decode((const uint8_t *)e.data() + 4, e.size() - 4, r));
    TEST_ASSERT_EQUAL_STRING(o.payload.c_str(), r.payload.c_str());
}
void test_cc_receiver_status_transport()
{
    CcReceiver r;
    TEST_ASSERT_TRUE(ccParseReceiverStatus(kCcReceiverStatus, r));
    TEST_ASSERT_EQUAL_STRING("CC1AD845", r.app_id.c_str());
    TEST_ASSERT_EQUAL_STRING("trans-1", r.transport_id.c_str());
    TEST_ASSERT_EQUAL_STRING("sess-1", r.session_id.c_str());
    TEST_ASSERT_FALSE(r.idle);
    CcReceiver i;
    TEST_ASSERT_TRUE(ccParseReceiverStatus(kCcReceiverIdle, i));
    TEST_ASSERT_TRUE(i.idle);
    TEST_ASSERT_FALSE(ccParseReceiverStatus("{not json", i));
    TEST_ASSERT_EQUAL_STRING("RECEIVER_STATUS", ccMessageType(kCcReceiverStatus).c_str());
    TEST_ASSERT_EQUAL_STRING("", ccMessageType("{nope").c_str());
}
void test_cc_media_status_playing()
{
    CastStatus s; int32_t id = 0;
    TEST_ASSERT_TRUE(ccParseMediaStatus(kCcMediaPlaying, s, id));
    TEST_ASSERT_TRUE(s.state == CastState::Playing);
    TEST_ASSERT_EQUAL(42, s.position);
    TEST_ASSERT_EQUAL(212, s.duration);
    TEST_ASSERT_EQUAL_STRING("http://192.168.1.9/song.mp3", s.source.c_str());
    TEST_ASSERT_EQUAL(1, id);
    CastStatus y;
    TEST_ASSERT_TRUE(ccParseMediaStatus(kCcMediaYoutube, y, id));
    TEST_ASSERT_TRUE(y.state == CastState::Paused);
    TEST_ASSERT_EQUAL_STRING("youtube:dQw4w9WgXcQ", y.source.c_str());
    TEST_ASSERT_EQUAL(3, id);
}
void test_cc_media_status_empty_is_idle()
{
    CastStatus s; int32_t id = 9;
    TEST_ASSERT_TRUE(ccParseMediaStatus(kCcMediaEmpty, s, id));
    TEST_ASSERT_TRUE(s.state == CastState::Idle);
    TEST_ASSERT_EQUAL(-1, s.position);
}

void test_castv2_take_frame()
{
    CastV2Message m;
    m.source = "sender-0"; m.dest = "receiver-0"; m.ns = CC_NS_HEARTBEAT; m.payload = "{\"type\":\"PING\"}";
    std::string a = castV2Encode(m);
    m.payload = "{\"type\":\"PONG\"}";
    std::string b = castV2Encode(m);
    std::string buf = a.substr(0, 3);
    CastV2Message o;
    TEST_ASSERT_EQUAL(0, castV2TakeFrame(buf, o));      // not even a length yet
    buf = a.substr(0, a.size() - 1);
    TEST_ASSERT_EQUAL(0, castV2TakeFrame(buf, o));      // body incomplete
    buf = a + b.substr(0, 5);
    TEST_ASSERT_EQUAL(1, castV2TakeFrame(buf, o));
    TEST_ASSERT_EQUAL_STRING("{\"type\":\"PING\"}", o.payload.c_str());
    TEST_ASSERT_EQUAL(5, buf.size());                   // the next frame's start is kept
    buf += b.substr(5);
    TEST_ASSERT_EQUAL(1, castV2TakeFrame(buf, o));
    TEST_ASSERT_EQUAL_STRING("{\"type\":\"PONG\"}", o.payload.c_str());
    TEST_ASSERT_EQUAL(0, buf.size());
    std::string huge("\x00\x01\x00\x01", 4);            // 65537 > max
    TEST_ASSERT_EQUAL(-1, castV2TakeFrame(huge, o));
    std::string bad("\x00\x00\x00\x01\x07", 5);         // wire type 7: undecodable
    TEST_ASSERT_EQUAL(-1, castV2TakeFrame(bad, o));
}
void test_cc_request_id_and_errors()
{
    TEST_ASSERT_EQUAL(1, ccRequestId(kCcReceiverStatus));
    TEST_ASSERT_EQUAL(0, ccRequestId(kCcMediaEmpty));
    TEST_ASSERT_EQUAL(-1, ccRequestId("{\"type\":\"PING\"}"));
    TEST_ASSERT_EQUAL(-1, ccRequestId("{\"requestId\":\"7\"}"));
    TEST_ASSERT_EQUAL(-1, ccRequestId("{\"requestId\":-3}"));
    TEST_ASSERT_EQUAL(-1, ccRequestId("not json"));
    TEST_ASSERT_EQUAL_STRING("", ccReplyError(kCcReceiverStatus).c_str());
    TEST_ASSERT_EQUAL_STRING("", ccReplyError(kCcMediaPlaying).c_str());
    TEST_ASSERT_EQUAL_STRING("invalid media session id",
        ccReplyError("{\"type\":\"INVALID_REQUEST\",\"reason\":\"INVALID_MEDIA_SESSION_ID\",\"requestId\":4}").c_str());
    TEST_ASSERT_EQUAL_STRING("load failed", ccReplyError("{\"type\":\"LOAD_FAILED\",\"requestId\":5}").c_str());
    TEST_ASSERT_EQUAL_STRING("bad response", ccReplyError("{oops").c_str());
}
void test_cc_receiver_picks_media_app()
{
    const char *two =
        "{\"type\":\"RECEIVER_STATUS\",\"requestId\":0,\"status\":{\"applications\":["
        "{\"appId\":\"E8C28D3C\",\"transportId\":\"bd\",\"isIdleScreen\":true,"
        "\"namespaces\":[{\"name\":\"urn:x-cast:com.google.cast.media\"}]},"
        "{\"appId\":\"233637DE\",\"transportId\":\"yt\",\"sessionId\":\"s\","
        "\"namespaces\":[{\"name\":\"urn:x-cast:com.google.youtube.mdx\"},"
        "{\"name\":\"urn:x-cast:com.google.cast.media\"}]}]}}";
    CcReceiver r;
    TEST_ASSERT_TRUE(ccParseReceiverStatus(two, r));
    TEST_ASSERT_EQUAL_STRING("233637DE", r.app_id.c_str());
    TEST_ASSERT_EQUAL_STRING("yt", r.transport_id.c_str());
    TEST_ASSERT_TRUE(r.media);
    const char *backdrop =
        "{\"type\":\"RECEIVER_STATUS\",\"status\":{\"applications\":["
        "{\"appId\":\"E8C28D3C\",\"transportId\":\"bd\",\"isIdleScreen\":true,\"namespaces\":[]}]}}";
    TEST_ASSERT_TRUE(ccParseReceiverStatus(backdrop, r));
    TEST_ASSERT_EQUAL_STRING("E8C28D3C", r.app_id.c_str());
    TEST_ASSERT_FALSE(r.media);
    TEST_ASSERT_FALSE(r.idle);
    TEST_ASSERT_TRUE(ccParseReceiverStatus(kCcReceiverStatus, r));
    TEST_ASSERT_FALSE(r.media); // no namespaces listed: not asked for media status
}
void test_cc_update_media_clears_dead_session()
{
    CastStatus s; int32_t id = 9;
    TEST_ASSERT_TRUE(ccUpdateMedia(kCcMediaPlaying, s, id));
    TEST_ASSERT_EQUAL(1, id);
    TEST_ASSERT_TRUE(ccUpdateMedia(kCcMediaEmpty, s, id));
    TEST_ASSERT_EQUAL(-1, id);
    id = 5;
    const char *finished = "{\"type\":\"MEDIA_STATUS\",\"status\":[{\"mediaSessionId\":5,"
                           "\"playerState\":\"IDLE\",\"idleReason\":\"FINISHED\"}],\"requestId\":2}";
    TEST_ASSERT_TRUE(ccUpdateMedia(finished, s, id));
    TEST_ASSERT_TRUE(s.state == CastState::Idle);
    TEST_ASSERT_EQUAL(-1, id);
    id = 7;
    TEST_ASSERT_FALSE(ccUpdateMedia("{bad", s, id));
    TEST_ASSERT_EQUAL(7, id); // unparsable reply leaves the session alone
}
void test_cc_load_reply_idle_loading_keeps_session()
{
    // Captured from a Google Home: the reply to LOAD is IDLE with an extended LOADING state.
    const char *r = "{\"type\":\"MEDIA_STATUS\",\"status\":[{\"mediaSessionId\":2,\"playbackRate\":1,"
                    "\"playerState\":\"IDLE\",\"currentTime\":0,\"media\":{\"contentId\":\"http://h/s.mp3\","
                    "\"contentType\":\"audio/mpeg\"},\"currentItemId\":1,\"extendedStatus\":{\"playerState\":"
                    "\"LOADING\",\"mediaSessionId\":2}}],\"requestId\":7}";
    CastStatus s; int32_t id = -1;
    TEST_ASSERT_TRUE(ccUpdateMedia(r, s, id));
    TEST_ASSERT_TRUE(s.state == CastState::Buffering);
    TEST_ASSERT_EQUAL(2, id);
    TEST_ASSERT_EQUAL_STRING("http://h/s.mp3", s.source.c_str());
}
void test_cc_idle_error_is_reported()
{
    const char *r = "{\"type\":\"MEDIA_STATUS\",\"status\":[{\"mediaSessionId\":3,"
                    "\"playerState\":\"IDLE\",\"idleReason\":\"ERROR\",\"media\":{\"contentId\":\"http://h/x\"}}]}";
    CastStatus s; int32_t id = 3;
    TEST_ASSERT_TRUE(ccUpdateMedia(r, s, id));
    TEST_ASSERT_TRUE(s.state == CastState::Error);
    TEST_ASSERT_EQUAL_STRING("load failed", s.error.c_str());
    TEST_ASSERT_EQUAL(-1, id);
}
void test_cc_load_progress()
{
    std::string e;
    const char *loading = "{\"type\":\"MEDIA_STATUS\",\"status\":[{\"mediaSessionId\":2,\"playerState\":\"IDLE\","
                          "\"extendedStatus\":{\"playerState\":\"LOADING\"}}],\"requestId\":7}";
    TEST_ASSERT_EQUAL(0, ccLoadProgress(loading, 7, e));
    const char *playing = "{\"type\":\"MEDIA_STATUS\",\"status\":[{\"mediaSessionId\":2,\"playerState\":\"PLAYING\"}],\"requestId\":0}";
    TEST_ASSERT_EQUAL(1, ccLoadProgress(playing, 7, e));
    const char *buffering = "{\"type\":\"MEDIA_STATUS\",\"status\":[{\"mediaSessionId\":2,\"playerState\":\"BUFFERING\"}],\"requestId\":7}";
    TEST_ASSERT_EQUAL(1, ccLoadProgress(buffering, 7, e));
    TEST_ASSERT_EQUAL(-1, ccLoadProgress("{\"type\":\"LOAD_FAILED\",\"requestId\":7}", 7, e));
    TEST_ASSERT_EQUAL_STRING("load failed", e.c_str());
    TEST_ASSERT_EQUAL(0, ccLoadProgress("{\"type\":\"LOAD_FAILED\",\"requestId\":3}", 7, e)); // another request's
    const char *errored = "{\"type\":\"MEDIA_STATUS\",\"status\":[{\"mediaSessionId\":2,\"playerState\":\"IDLE\","
                          "\"idleReason\":\"ERROR\"}],\"requestId\":0}";
    TEST_ASSERT_EQUAL(-1, ccLoadProgress(errored, 7, e));
    TEST_ASSERT_EQUAL_STRING("load failed", e.c_str());
    TEST_ASSERT_EQUAL(1, ccLoadProgress(playing, 8, e)); // requestId 0 is an unsolicited update: it counts
    const char *other = "{\"type\":\"MEDIA_STATUS\",\"status\":[{\"playerState\":\"PLAYING\"}],\"requestId\":5}";
    TEST_ASSERT_EQUAL(0, ccLoadProgress(other, 7, e)); // a reply to a different request
    TEST_ASSERT_EQUAL(0, ccLoadProgress("{bad", 7, e));
    // The receiver's own ERROR frame (seen 2026-12-08 on an onn. 4k streaming box, a file it could
    // not decode): requestId 0, a detailedErrorCode, and it arrives right after the LOAD reply.
    e.clear();
    TEST_ASSERT_EQUAL(-1, ccLoadProgress("{\"type\":\"ERROR\",\"requestId\":0,\"detailedErrorCode\":102,\"itemId\":1}", 7, e));
    TEST_ASSERT_EQUAL_STRING("cannot decode this media", e.c_str());
    TEST_ASSERT_EQUAL(-1, ccLoadProgress("{\"type\":\"ERROR\",\"requestId\":0,\"detailedErrorCode\":104}", 7, e));
    TEST_ASSERT_EQUAL_STRING("media format not supported", e.c_str());
    TEST_ASSERT_EQUAL(-1, ccLoadProgress("{\"type\":\"ERROR\",\"requestId\":0,\"detailedErrorCode\":311}", 7, e));
    TEST_ASSERT_EQUAL_STRING("media error 311", e.c_str());
    TEST_ASSERT_EQUAL(0, ccLoadProgress("{\"type\":\"ERROR\",\"requestId\":3,\"detailedErrorCode\":102}", 7, e)); // another request's
}
void test_cc_seek_target()
{
    TEST_ASSERT_EQUAL(130, ccSeekTarget(100, 30, 212));
    TEST_ASSERT_EQUAL(212, ccSeekTarget(200, 30, 212));
    TEST_ASSERT_EQUAL(0, ccSeekTarget(10, -30, 212));
    TEST_ASSERT_EQUAL(5000, ccSeekTarget(4970, 30, -1)); // unknown duration: no upper clamp
    TEST_ASSERT_EQUAL(INT32_MAX, ccSeekTarget(INT32_MAX, 30, -1));
}
void test_cc_payloads()
{
    TEST_ASSERT_EQUAL_STRING("{\"type\":\"CONNECT\"}", ccTypePayload("CONNECT").c_str());
    TEST_ASSERT_EQUAL_STRING("{\"requestId\":3,\"type\":\"GET_STATUS\"}", ccGetStatusPayload(3).c_str());
    TEST_ASSERT_EQUAL_STRING("{\"appId\":\"CC1AD845\",\"requestId\":4,\"type\":\"LAUNCH\"}",
                             ccLaunchPayload(4, CC_APP_DEFAULT_MEDIA).c_str());
    TEST_ASSERT_EQUAL_STRING("{\"mediaSessionId\":2,\"requestId\":5,\"type\":\"PAUSE\"}",
                             ccMediaPayload("PAUSE", 5, 2).c_str());
    TEST_ASSERT_EQUAL_STRING("{\"requestId\":6,\"type\":\"GET_STATUS\"}", ccMediaPayload("GET_STATUS", 6, -1).c_str());
    TEST_ASSERT_EQUAL_STRING("{\"currentTime\":60,\"mediaSessionId\":2,\"requestId\":7,\"type\":\"SEEK\"}",
                             ccSeekPayload(7, 2, 60).c_str());
    std::string load = ccLoadPayload(8, "sess-1", "http://x/a \"b\".mp3", "audio/mpeg");
    TEST_ASSERT_EQUAL_STRING("{\"autoplay\":true,\"currentTime\":0,\"media\":{\"contentId\":\"http://x/a \\\"b\\\".mp3\","
                             "\"contentType\":\"audio/mpeg\",\"streamType\":\"BUFFERED\"},\"requestId\":8,"
                             "\"sessionId\":\"sess-1\",\"type\":\"LOAD\"}", load.c_str());
    TEST_ASSERT_EQUAL(8, ccRequestId(load));
    std::string raw = ccLoadPayload(9, "", std::string("http://x/\xC1\xFF.mp3"), "audio/mpeg");
    TEST_ASSERT_EQUAL(9, ccRequestId(raw)); // invalid UTF-8 replaced, not aborted
    TEST_ASSERT_TRUE(raw.find("sessionId") == std::string::npos);
}

void test_cc_queue_jump_payload()
{
    std::string p = ccQueueJumpPayload(9, 3, 1);
    TEST_ASSERT_TRUE(p.find("\"type\":\"QUEUE_UPDATE\"") != std::string::npos);
    TEST_ASSERT_TRUE(p.find("\"requestId\":9") != std::string::npos);
    TEST_ASSERT_TRUE(p.find("\"mediaSessionId\":3") != std::string::npos);
    TEST_ASSERT_TRUE(p.find("\"jump\":1") != std::string::npos);
    p = ccQueueJumpPayload(10, 3, -1);
    TEST_ASSERT_TRUE(p.find("\"jump\":-1") != std::string::npos);
    // A single LOADed item has no queue; the receiver's reason reaches the caller.
    TEST_ASSERT_EQUAL_STRING("invalid request",
        ccReplyError("{\"type\":\"INVALID_REQUEST\",\"requestId\":9,\"reason\":\"INVALID_REQUEST\"}").c_str());
}

void test_cc_match_reply()
{
    CastV2Message sent{"sender-0", "trans-1", CC_NS_MEDIA, ccMediaPayload("PAUSE", 7, 2)};
    CastV2Message got{"trans-1", "sender-0", CC_NS_MEDIA, "{\"type\":\"MEDIA_STATUS\",\"requestId\":7,\"status\":[]}"};
    TEST_ASSERT_EQUAL(1, ccMatchReply(sent, 7, got));
    got.payload = "{\"type\":\"MEDIA_STATUS\",\"requestId\":0,\"status\":[]}"; // a broadcast
    TEST_ASSERT_EQUAL(0, ccMatchReply(sent, 7, got));
    got.ns = CC_NS_RECEIVER; got.payload = "{\"type\":\"RECEIVER_STATUS\",\"requestId\":7}";
    TEST_ASSERT_EQUAL(0, ccMatchReply(sent, 7, got)); // same id, other namespace
    CastV2Message close{"trans-1", "sender-0", CC_NS_CONNECTION, "{\"type\":\"CLOSE\"}"};
    TEST_ASSERT_EQUAL(-1, ccMatchReply(sent, 7, close));
    close.source = "old-app"; // another app closing (a LAUNCH replacing it) is not ours
    TEST_ASSERT_EQUAL(0, ccMatchReply(sent, 7, close));
}

// ---- Sonos (UPnP AVTransport) ----
static const char *kSonosTransport =
    "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\"><s:Body>"
    "<u:GetTransportInfoResponse xmlns:u=\"urn:schemas-upnp-org:service:AVTransport:1\">"
    "<CurrentTransportState>PAUSED_PLAYBACK</CurrentTransportState><CurrentTransportStatus>OK</CurrentTransportStatus>"
    "<CurrentSpeed>1</CurrentSpeed></u:GetTransportInfoResponse></s:Body></s:Envelope>";
static const char *kSonosPosition =
    "<s:Envelope><s:Body><u:GetPositionInfoResponse><Track>1</Track><TrackDuration>0:04:05</TrackDuration>"
    "<TrackMetaData>NOT_IMPLEMENTED</TrackMetaData><TrackURI>http://192.168.1.50/a.mp3?x=1&amp;y=2</TrackURI>"
    "<RelTime>0:01:02</RelTime><AbsTime>NOT_IMPLEMENTED</AbsTime></u:GetPositionInfoResponse></s:Body></s:Envelope>";
static const char *kSonosFault =
    "<s:Envelope><s:Body><s:Fault><faultcode>s:Client</faultcode><faultstring>UPnPError</faultstring><detail>"
    "<UPnPError xmlns=\"urn:schemas-upnp-org:control-1-0\"><errorCode>701</errorCode></UPnPError></detail>"
    "</s:Fault></s:Body></s:Envelope>";

static void test_sonos_hms()
{
    TEST_ASSERT_EQUAL_INT32(0, sonosHmsToSeconds("0:00:00"));
    TEST_ASSERT_EQUAL_INT32(3723, sonosHmsToSeconds("1:02:03"));
    TEST_ASSERT_EQUAL_INT32(62, sonosHmsToSeconds("0:01:02.500"));
    TEST_ASSERT_EQUAL_INT32(-1, sonosHmsToSeconds("NOT_IMPLEMENTED"));
    TEST_ASSERT_EQUAL_INT32(-1, sonosHmsToSeconds("0:61:00"));
    TEST_ASSERT_EQUAL_INT32(-1, sonosHmsToSeconds("1:02"));
    TEST_ASSERT_EQUAL_STRING("0:00:00", sonosSecondsToHms(-5).c_str());
    TEST_ASSERT_EQUAL_STRING("1:02:03", sonosSecondsToHms(3723).c_str());
    TEST_ASSERT_EQUAL_STRING("100:00:00", sonosSecondsToHms(360000).c_str());
}

static void test_sonos_envelope_escapes_uri()
{
    std::string env = sonosSoapEnvelope("SetAVTransportURI",
                                        "<CurrentURI>" + sonosXmlEscape("http://h/a.mp3?x=1&y=<2>") + "</CurrentURI>");
    TEST_ASSERT_NOT_EQUAL(std::string::npos, env.find("<u:SetAVTransportURI xmlns:u=\"urn:schemas-upnp-org:service:AVTransport:1\">"
                                                       "<InstanceID>0</InstanceID>"));
    TEST_ASSERT_NOT_EQUAL(std::string::npos, env.find("x=1&amp;y=&lt;2&gt;</CurrentURI></u:SetAVTransportURI>"));
    TEST_ASSERT_EQUAL_STRING("a&b<c>\"'", sonosXmlUnescape(sonosXmlEscape("a&b<c>\"'")).c_str());
}

static void test_sonos_parse_status()
{
    CastState st = CastState::Error;
    TEST_ASSERT_TRUE(sonosParseTransportState(kSonosTransport, st));
    TEST_ASSERT_TRUE(st == CastState::Paused);
    TEST_ASSERT_FALSE(sonosParseTransportState("<x/>", st));
    TEST_ASSERT_TRUE(sonosParseTransportState("<CurrentTransportState>NO_MEDIA_PRESENT</CurrentTransportState>", st));
    TEST_ASSERT_TRUE(st == CastState::Idle);
    TEST_ASSERT_TRUE(sonosParseTransportState("<CurrentTransportState>TRANSITIONING</CurrentTransportState>", st));
    TEST_ASSERT_TRUE(st == CastState::Buffering);

    CastStatus s;
    sonosParsePositionInfo(kSonosPosition, s);
    TEST_ASSERT_EQUAL_INT32(62, s.position);
    TEST_ASSERT_EQUAL_INT32(245, s.duration);
    TEST_ASSERT_EQUAL_STRING("http://192.168.1.50/a.mp3?x=1&y=2", s.source.c_str());

    CastStatus live; // a radio stream reports duration 0:00:00
    sonosParsePositionInfo("<TrackDuration>0:00:00</TrackDuration><RelTime>0:00:10</RelTime>", live);
    TEST_ASSERT_EQUAL_INT32(-1, live.duration);
    TEST_ASSERT_EQUAL_INT32(10, live.position);

    // A link sent in the radio form is reported as x-rincon-mp3radio://http://...
    // (measured on a Play:1): show the link that was played.
    CastStatus radio;
    sonosParsePositionInfo("<TrackURI>x-rincon-mp3radio://http://relay3.slayradio.org:8000/</TrackURI>", radio);
    TEST_ASSERT_EQUAL_STRING("http://relay3.slayradio.org:8000/", radio.source.c_str());
    sonosParsePositionInfo("<TrackURI>x-rincon-mp3radio://h:8000/s</TrackURI>", radio);
    TEST_ASSERT_EQUAL_STRING("http://h:8000/s", radio.source.c_str());
}

static void test_sonos_fault_and_names()
{
    TEST_ASSERT_EQUAL_INT(701, sonosFaultCode(kSonosFault));
    TEST_ASSERT_EQUAL_INT(-1, sonosFaultCode(kSonosTransport));
    TEST_ASSERT_EQUAL_STRING("not available now", sonosFaultText(701).c_str());
    TEST_ASSERT_EQUAL_STRING("sonos error 800", sonosFaultText(800).c_str());
    TEST_ASSERT_EQUAL_STRING("Living Room",
        sonosRoomName("<friendlyName>192.168.1.9 - Sonos One - RINCON_X</friendlyName><roomName>Living Room</roomName>").c_str());
    TEST_ASSERT_EQUAL_STRING("Den & TV", sonosRoomName("<roomName>Den &amp; TV</roomName>").c_str());
    TEST_ASSERT_EQUAL_STRING("Kitchen", sonosRoomName("<friendlyName>Kitchen</friendlyName>").c_str());

    CastMedia m; std::string uri, err;
    m.kind = CastMedia::YouTube; m.value = "dQw4w9WgXcQ";
    TEST_ASSERT_FALSE(sonosPlayUri(m, uri, err));
    TEST_ASSERT_EQUAL_STRING("youtube not supported on sonos", err.c_str());
    m.kind = CastMedia::Url; m.value = "http://h/a.mp3";
    TEST_ASSERT_TRUE(sonosPlayUri(m, uri, err));
    TEST_ASSERT_EQUAL_STRING("http://h/a.mp3", uri.c_str());
    TEST_ASSERT_EQUAL_STRING("sonos", castTypeTag(CastType::Sonos));
}

// A Sonos picks the format from the link's extension and answers 714 for a radio stream
// that has none (measured on a Play:1, S2 27.5): such links go out in its radio form.
static void test_sonos_stream_without_extension_uses_radio_form()
{
    CastMedia m; std::string uri, err;
    m.kind = CastMedia::Url;
    m.value = "http://relay3.slayradio.org:8000/";
    TEST_ASSERT_TRUE(sonosPlayUri(m, uri, err));
    TEST_ASSERT_EQUAL_STRING("x-rincon-mp3radio://relay3.slayradio.org:8000/", uri.c_str());
    m.value = "https://stream.radioparadise.com/mp3-128";
    TEST_ASSERT_TRUE(sonosPlayUri(m, uri, err));
    TEST_ASSERT_EQUAL_STRING("x-rincon-mp3radio://stream.radioparadise.com/mp3-128", uri.c_str());
    // A link whose type is known, or that is already a Sonos form, is sent as it is.
    m.value = "http://listen.181fm.com/181-xmix_128k.mp3?x=1";
    TEST_ASSERT_TRUE(sonosPlayUri(m, uri, err));
    TEST_ASSERT_EQUAL_STRING("http://listen.181fm.com/181-xmix_128k.mp3?x=1", uri.c_str());
    m.value = "x-rincon-mp3radio://h/s";
    TEST_ASSERT_TRUE(sonosPlayUri(m, uri, err));
    TEST_ASSERT_EQUAL_STRING("x-rincon-mp3radio://h/s", uri.c_str());
}

// A Sonos also announces itself over mDNS (_sonos._tcp) as "<uuid>@<room>".
static void test_sonos_mdns_name()
{
    TEST_ASSERT_EQUAL_STRING("Main Bedroom", sonosMdnsName("RINCON_000E58C4193401400@Main Bedroom").c_str());
    TEST_ASSERT_EQUAL_STRING("", sonosMdnsName("RINCON_000E58C4193401400").c_str());
    TEST_ASSERT_EQUAL_STRING("Den @ Home", sonosMdnsName("RINCON_1@Den @ Home").c_str());
}

static void test_dedupe_sonos_beats_airplay()
{
    std::vector<CastDevice> d(2);
    d[0].type = CastType::AppleTV; d[0].ip = "192.168.1.40"; d[0].name = "Living Room";
    d[1].type = CastType::Sonos; d[1].ip = "192.168.1.40"; d[1].name = "Living Room";
    castDedupeByIp(d);
    TEST_ASSERT_EQUAL(1, (int)d.size());
    TEST_ASSERT_TRUE(d[0].type == CastType::Sonos);
}

static void test_dedupe_keeps_model_from_airplay_entry()
{
    std::vector<CastDevice> d(2);
    d[0].type = CastType::AppleTV; d[0].ip = "192.168.1.153"; d[0].name = "Roku Ultra"; d[0].model = "4670X";
    d[1].type = CastType::Roku; d[1].ip = "192.168.1.153"; d[1].name = "roku ultra";
    castDedupeByIp(d);
    TEST_ASSERT_EQUAL(1, (int)d.size());
    TEST_ASSERT_TRUE(d[0].type == CastType::Roku);
    TEST_ASSERT_EQUAL_STRING("4670X", d[0].model.c_str());

    std::vector<CastDevice> e(2);
    e[0].type = CastType::Roku; e[0].ip = "192.168.1.9"; e[0].model = "A";
    e[1].type = CastType::AppleTV; e[1].ip = "192.168.1.9"; e[1].model = "B";
    castDedupeByIp(e);
    TEST_ASSERT_EQUAL_STRING("A", e[0].model.c_str());
}

static std::string apPlist(const std::string &inner)
{
    return std::string("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\">\n<dict>\n") + inner + "</dict>\n</plist>\n";
}
static void test_appletv_is_tvos()
{
    TEST_ASSERT_FALSE(appleTvIsTvos("AppleTV3,2"));
    TEST_ASSERT_FALSE(appleTvIsTvos("AppleTV2,1"));
    TEST_ASSERT_TRUE(appleTvIsTvos("AppleTV5,3"));
    TEST_ASSERT_TRUE(appleTvIsTvos("AppleTV11,1"));
    TEST_ASSERT_TRUE(appleTvIsTvos("AppleTV14,1"));
    TEST_ASSERT_TRUE(appleTvIsTvos("AppleTV10,x")); // numeric, not lexical
    TEST_ASSERT_FALSE(appleTvIsTvos(""));
    TEST_ASSERT_FALSE(appleTvIsTvos("AppleTV"));
    TEST_ASSERT_FALSE(appleTvIsTvos("AppleTV,1"));
    TEST_ASSERT_FALSE(appleTvIsTvos("4670X"));
}
static void test_airplay_request_play()
{
    std::string r = airplayRequest("POST", "/play", "S1", airplayPlayBody("http://h/a.mp4"), "text/parameters");
    TEST_ASSERT_EQUAL(0, (int)r.find("POST /play HTTP/1.1\r\n"));
    TEST_ASSERT_TRUE(r.find("X-Apple-Session-ID: S1\r\n") != std::string::npos);
    TEST_ASSERT_TRUE(r.find("User-Agent: MediaControl/1.0\r\n") != std::string::npos);
    TEST_ASSERT_TRUE(r.find("Content-Type: text/parameters\r\n") != std::string::npos);
    TEST_ASSERT_TRUE(r.find("Content-Length: 51\r\n") != std::string::npos);
    const std::string tail = "\r\n\r\nContent-Location: http://h/a.mp4\nStart-Position: 0\n";
    TEST_ASSERT_TRUE(r.size() >= tail.size() && r.compare(r.size() - tail.size(), tail.size(), tail) == 0);
}
static void test_airplay_request_no_body()
{
    std::string r = airplayRequest("POST", "/stop", "S1");
    TEST_ASSERT_TRUE(r.find("Content-Length: 0\r\n") != std::string::npos);
    TEST_ASSERT_TRUE(r.find("Content-Type") == std::string::npos);
}
static void test_airplay_response_complete()
{
    int code = 0; std::string body; size_t used = 0;
    TEST_ASSERT_TRUE(airplayParseResponse("HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nhelloHTTP/1.1", code, body, used));
    TEST_ASSERT_EQUAL(200, code); TEST_ASSERT_EQUAL_STRING("hello", body.c_str()); TEST_ASSERT_EQUAL(43, (int)used);
    TEST_ASSERT_TRUE(airplayParseResponse("HTTP/1.1 404 Not Found\r\n\r\n", code, body, used));
    TEST_ASSERT_EQUAL(404, code); TEST_ASSERT_EQUAL_STRING("", body.c_str());
}
static void test_airplay_response_incomplete()
{
    int code = 0; std::string body; size_t used = 0;
    TEST_ASSERT_FALSE(airplayParseResponse("HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nhel", code, body, used));
    TEST_ASSERT_FALSE(airplayParseResponse("HTTP/1.1 200 OK\r\nContent-Len", code, body, used));
}
static void test_airplay_scrub()
{
    double d = 0, p = 0;
    TEST_ASSERT_TRUE(airplayParseScrub("duration: 596.458333\nposition: 12.250000\n", d, p));
    TEST_ASSERT_EQUAL(596458, (int)(d * 1000 + 0.5)); TEST_ASSERT_EQUAL(12250, (int)(p * 1000 + 0.5));
    TEST_ASSERT_FALSE(airplayParseScrub("", d, p));
}
static void test_airplay_info_playing()
{
    CastStatus st;
    TEST_ASSERT_TRUE(airplayParsePlaybackInfo(apPlist("<key>duration</key>\n<real>596.458</real>\n<key>position</key>\n<real>12.7</real>\n<key>rate</key>\n<real>1</real>\n<key>readyToPlay</key>\n<true/>\n"), st));
    TEST_ASSERT_TRUE(st.state == CastState::Playing); TEST_ASSERT_EQUAL(12, st.position); TEST_ASSERT_EQUAL(596, st.duration);
}
static void test_airplay_info_paused()
{
    CastStatus st;
    TEST_ASSERT_TRUE(airplayParsePlaybackInfo(apPlist("<key>duration</key><real>596</real><key>position</key><real>40</real><key>rate</key><integer>0</integer><key>readyToPlay</key><true/>"), st));
    TEST_ASSERT_TRUE(st.state == CastState::Paused);
}
static void test_airplay_info_buffering()
{
    CastStatus st;
    TEST_ASSERT_TRUE(airplayParsePlaybackInfo(apPlist("<key>duration</key><real>596</real><key>rate</key><real>0</real><key>playbackBufferEmpty</key><true/><key>readyToPlay</key><false/>"), st));
    TEST_ASSERT_TRUE(st.state == CastState::Buffering);
}
static void test_airplay_info_idle()
{
    CastStatus st;
    TEST_ASSERT_TRUE(airplayParsePlaybackInfo("<?xml version=\"1.0\"?><plist version=\"1.0\"><dict/></plist>", st));
    TEST_ASSERT_TRUE(st.state == CastState::Idle); TEST_ASSERT_EQUAL(-1, st.position); TEST_ASSERT_EQUAL(-1, st.duration);
    CastStatus s2;
    TEST_ASSERT_TRUE(airplayParsePlaybackInfo(apPlist(""), s2));
    TEST_ASSERT_TRUE(s2.state == CastState::Idle);
}
static void test_airplay_info_failed_load_is_idle()
{
    CastStatus st;
    TEST_ASSERT_TRUE(airplayParsePlaybackInfo(apPlist("<key>readyToPlay</key><false/>"), st));
    TEST_ASSERT_TRUE(st.state == CastState::Idle);
}
static void test_airplay_info_live_stream()
{
    CastStatus st;
    TEST_ASSERT_TRUE(airplayParsePlaybackInfo(apPlist("<key>duration</key><real>0</real><key>position</key><real>30</real><key>rate</key><real>1</real><key>readyToPlay</key><true/>"), st));
    TEST_ASSERT_TRUE(st.state == CastState::Playing); TEST_ASSERT_EQUAL(30, st.position); TEST_ASSERT_EQUAL(-1, st.duration);
    CastStatus s2;
    TEST_ASSERT_TRUE(airplayParsePlaybackInfo(apPlist("<key>duration</key><string>inf</string><key>position</key><real>30</real><key>rate</key><real>1</real><key>readyToPlay</key><true/>"), s2));
    TEST_ASSERT_TRUE(s2.state == CastState::Playing); TEST_ASSERT_EQUAL(-1, s2.duration);
}
static void test_airplay_info_not_plist()
{
    CastStatus st;
    TEST_ASSERT_FALSE(airplayParsePlaybackInfo("garbage", st));
}
static void test_airplay_seek_target()
{
    TEST_ASSERT_EQUAL(42, airplaySeekTarget(12, 596, 30));
    TEST_ASSERT_EQUAL(596, airplaySeekTarget(590, 596, 30));
    TEST_ASSERT_EQUAL(0, airplaySeekTarget(10, 596, -30));
    // A live stream: /scrub reports no duration, and seeking it stops the stream (Apple TV 3).
    TEST_ASSERT_EQUAL(-1, airplaySeekTarget(30, 0, 30));
    TEST_ASSERT_EQUAL(-1, airplaySeekTarget(30, -1, -60));
}
static void test_airplay_http_error()
{
    TEST_ASSERT_EQUAL_STRING("airplay pairing not supported yet", airplayHttpError(401, "/play").c_str());
    TEST_ASSERT_EQUAL_STRING("airplay pairing not supported yet", airplayHttpError(470, "/rate?value=1.000000").c_str());
    TEST_ASSERT_EQUAL_STRING("this airplay receiver cannot play links", airplayHttpError(404, "/play").c_str());
    TEST_ASSERT_EQUAL_STRING("this airplay receiver cannot play links", airplayHttpError(501, "/play").c_str());
    TEST_ASSERT_EQUAL_STRING("airplay http 404", airplayHttpError(404, "/scrub").c_str());
    TEST_ASSERT_EQUAL_STRING("airplay http 500", airplayHttpError(500, "/play").c_str());
}

static void test_airplay_info_captured_appletv3()
{
    CastStatus st;
    TEST_ASSERT_TRUE(airplayParsePlaybackInfo(kAirPlayInfoPlaying, st));
    TEST_ASSERT_TRUE(st.state == CastState::Playing); TEST_ASSERT_EQUAL(634, st.duration); TEST_ASSERT_TRUE(st.position >= 1);
    CastStatus sp;
    TEST_ASSERT_TRUE(airplayParsePlaybackInfo(kAirPlayInfoPaused, sp));
    TEST_ASSERT_TRUE(sp.state == CastState::Paused); TEST_ASSERT_EQUAL(634, sp.duration); TEST_ASSERT_EQUAL(1, sp.position);
    CastStatus si;
    TEST_ASSERT_TRUE(airplayParsePlaybackInfo(kAirPlayInfoIdle, si));
    TEST_ASSERT_TRUE(si.state == CastState::Idle);
}
static void test_airplay_info_reads_top_level_keys_only()
{
    CastStatus st;
    TEST_ASSERT_TRUE(airplayParsePlaybackInfo(apPlist("<key>loadedTimeRanges</key><array><dict><key>duration</key><real>17.7</real><key>start</key><real>0.04</real></dict></array>"
        "<key>duration</key><real>634.5</real><key>position</key><real>2</real><key>rate</key><real>1</real><key>readyToPlay</key><true/>"), st));
    TEST_ASSERT_EQUAL(634, st.duration);
    CastStatus s2; // only a nested duration: nothing is loaded
    TEST_ASSERT_TRUE(airplayParsePlaybackInfo(apPlist("<key>seekableTimeRanges</key><array><dict><key>duration</key><real>5</real></dict></array><key>readyToPlay</key><false/>"), s2));
    TEST_ASSERT_TRUE(s2.state == CastState::Idle);
}

static void test_airplay_resolve_state_failed_load()
{
    // The item vanished (empty dict) before anything loaded: the receiver refused the media.
    TEST_ASSERT_TRUE(airplayResolveState(CastState::Idle, false) == CastState::Error);
    TEST_ASSERT_TRUE(airplayResolveState(CastState::Idle, true) == CastState::Idle); // loaded, then ended
    TEST_ASSERT_TRUE(airplayResolveState(CastState::Buffering, false) == CastState::Buffering);
    TEST_ASSERT_TRUE(airplayResolveState(CastState::Playing, false) == CastState::Playing);
    TEST_ASSERT_TRUE(airplayResolveState(CastState::Paused, true) == CastState::Paused);
}
static void test_airplay_info_loading_item_is_buffering()
{
    // Captured from an Apple TV 3 right after /play, before the media has loaded.
    CastStatus st;
    TEST_ASSERT_TRUE(airplayParsePlaybackInfo(apPlist("<key>readyToPlay</key><false/><key>uuid</key><string>D0BE716C-99F9-4094-B4FB-743343824E72-41-000000224305C013</string>"), st));
    TEST_ASSERT_TRUE(st.state == CastState::Buffering); TEST_ASSERT_EQUAL(-1, st.duration);
}

static void test_airplay_info_malformed_tags()
{
    CastStatus st;
    TEST_ASSERT_TRUE(airplayParsePlaybackInfo(apPlist("<key>x</key><><key>duration</key><real>5</real><key>rate</key><real>1</real>"), st));
    TEST_ASSERT_EQUAL(5, st.duration);
    CastStatus s2; // a value with no closing tag
    airplayParsePlaybackInfo("<plist><dict><key>duration</key><real>5", s2);
}
static void test_airplay_info_huge_values_clamp()
{
    CastStatus st;
    TEST_ASSERT_TRUE(airplayParsePlaybackInfo(apPlist("<key>duration</key><real>1e12</real><key>position</key><real>5e11</real><key>rate</key><real>1</real>"), st));
    TEST_ASSERT_EQUAL(INT32_MAX, st.duration); TEST_ASSERT_EQUAL(INT32_MAX, st.position);
    TEST_ASSERT_EQUAL(INT32_MAX, airplaySeekTarget(2e12, 3e12, 30));
}
static void test_airplay_seek_infinite_duration_is_live()
{
    TEST_ASSERT_EQUAL(-1, airplaySeekTarget(30, INFINITY, 30));
    TEST_ASSERT_EQUAL(-1, airplaySeekTarget(30, NAN, 30));
}
static void test_airplay_response_oversized_length()
{
    int code = 0; std::string body; size_t used = 0;
    TEST_ASSERT_TRUE(airplayParseResponse("HTTP/1.1 200 OK\r\nContent-Length: 4294967290\r\n\r\nx", code, body, used));
    TEST_ASSERT_EQUAL(-1, code);
}

static void test_parse_volume()
{
    CastCommand c; std::string err;
    TEST_ASSERT_TRUE(castParseCommand("vol 40", c, err));
    TEST_ASSERT_TRUE(c.verb == CastVerb::Volume); TEST_ASSERT_FALSE(c.relative); TEST_ASSERT_EQUAL_INT32(40, c.level);
    TEST_ASSERT_TRUE(castParseCommand("VOLUME +5", c, err));
    TEST_ASSERT_TRUE(c.relative); TEST_ASSERT_EQUAL_INT32(5, c.level);
    TEST_ASSERT_TRUE(castParseCommand("vol -250", c, err));
    TEST_ASSERT_TRUE(c.relative); TEST_ASSERT_EQUAL_INT32(-100, c.level);
    TEST_ASSERT_TRUE(castParseCommand("vol 0", c, err)); TEST_ASSERT_EQUAL_INT32(0, c.level);
    TEST_ASSERT_FALSE(castParseCommand("vol 101", c, err)); TEST_ASSERT_EQUAL_STRING("bad volume", err.c_str());
    TEST_ASSERT_FALSE(castParseCommand("vol", c, err));
    TEST_ASSERT_FALSE(castParseCommand("vol loud", c, err));
    TEST_ASSERT_TRUE(castParseCommand("mute", c, err)); TEST_ASSERT_TRUE(c.verb == CastVerb::Mute);
    TEST_ASSERT_TRUE(castParseCommand("unmute", c, err)); TEST_ASSERT_TRUE(c.verb == CastVerb::Unmute);
    TEST_ASSERT_FALSE(castParseCommand("mute 1", c, err));
}

static void test_cc_volume()
{
    CcReceiver r;
    TEST_ASSERT_TRUE(ccParseReceiverStatus(
        "{\"type\":\"RECEIVER_STATUS\",\"status\":{\"volume\":{\"level\":0.355,\"muted\":true}}}", r));
    TEST_ASSERT_EQUAL_INT32(36, r.volume);
    TEST_ASSERT_TRUE(r.muted);
    TEST_ASSERT_TRUE(ccParseReceiverStatus("{\"type\":\"RECEIVER_STATUS\",\"status\":{}}", r));
    TEST_ASSERT_EQUAL_INT32(-1, r.volume);
    TEST_ASSERT_EQUAL_STRING("{\"requestId\":7,\"type\":\"SET_VOLUME\",\"volume\":{\"level\":0.4}}",
                             ccVolumePayload(7, 40).c_str());
    TEST_ASSERT_EQUAL_STRING("{\"requestId\":7,\"type\":\"SET_VOLUME\",\"volume\":{\"level\":1.0}}",
                             ccVolumePayload(7, 130).c_str());
    TEST_ASSERT_EQUAL_STRING("{\"requestId\":8,\"type\":\"SET_VOLUME\",\"volume\":{\"muted\":false}}",
                             ccMutePayload(8, false).c_str());
}

static void test_sonos_rendering_envelope()
{
    std::string env = sonosSoapEnvelope("SetVolume", "<Channel>Master</Channel>", SONOS_RC_URN);
    TEST_ASSERT_NOT_EQUAL(std::string::npos,
        env.find("<u:SetVolume xmlns:u=\"urn:schemas-upnp-org:service:RenderingControl:1\"><InstanceID>0</InstanceID>"));
}

// ---- ADB (Fire TV) ----
static uint32_t le32At(const std::string &s, size_t o)
{
    return (uint32_t)(uint8_t)s[o] | ((uint32_t)(uint8_t)s[o + 1] << 8) | ((uint32_t)(uint8_t)s[o + 2] << 16) |
           ((uint32_t)(uint8_t)s[o + 3] << 24);
}
void test_adb_encode_header()
{
    std::string d("shell:x\0", 8);
    std::string e = adbEncode(AdbMessage{ADB_OPEN, 1, 0, d});
    TEST_ASSERT_EQUAL(32, (int)e.size());
    TEST_ASSERT_EQUAL_HEX8('O', e[0]); TEST_ASSERT_EQUAL_HEX8('P', e[1]);
    TEST_ASSERT_EQUAL_HEX8('E', e[2]); TEST_ASSERT_EQUAL_HEX8('N', e[3]);
    TEST_ASSERT_EQUAL_UINT32(1, le32At(e, 4));
    TEST_ASSERT_EQUAL_UINT32(8, le32At(e, 12));
    uint32_t sum = 0; for (char c : d) sum += (uint8_t)c;
    TEST_ASSERT_EQUAL_UINT32(sum, le32At(e, 16));
    TEST_ASSERT_EQUAL_UINT32(~ADB_OPEN, le32At(e, 20));
    TEST_ASSERT_TRUE(e.substr(24) == d);
}
void test_adb_take_message_whole_and_split()
{
    std::string a = adbEncode(AdbMessage{ADB_WRTE, 5, 7, "hello"});
    std::string b = adbEncode(AdbMessage{ADB_CLSE, 5, 7, ""});
    std::string buf = (a + b).substr(0, 10);
    AdbMessage m;
    TEST_ASSERT_TRUE(adbTakeMessage(buf, m, 4096) == AdbTake::Need);
    TEST_ASSERT_EQUAL(10, (int)buf.size());
    buf = a + b;
    TEST_ASSERT_TRUE(adbTakeMessage(buf, m, 4096) == AdbTake::Message);
    TEST_ASSERT_EQUAL_UINT32(ADB_WRTE, m.command); TEST_ASSERT_EQUAL_UINT32(5, m.arg0);
    TEST_ASSERT_EQUAL_UINT32(7, m.arg1); TEST_ASSERT_EQUAL_STRING("hello", m.data.c_str());
    TEST_ASSERT_TRUE(adbTakeMessage(buf, m, 4096) == AdbTake::Message);
    TEST_ASSERT_EQUAL_UINT32(ADB_CLSE, m.command); TEST_ASSERT_TRUE(m.data.empty());
    TEST_ASSERT_TRUE(buf.empty());
    TEST_ASSERT_TRUE(adbTakeMessage(buf, m, 4096) == AdbTake::Need);
}
void test_adb_take_message_bad()
{
    AdbMessage m;
    std::string bad = adbEncode(AdbMessage{ADB_OKAY, 1, 2, ""});
    bad[20] ^= 0x01;
    TEST_ASSERT_TRUE(adbTakeMessage(bad, m, 4096) == AdbTake::Bad);
    std::string big = adbEncode(AdbMessage{ADB_WRTE, 1, 2, ""});
    big[12] = (char)0x88; big[13] = 0x13; // length 5000
    TEST_ASSERT_TRUE(adbTakeMessage(big, m, 4096) == AdbTake::Bad);
}
void test_adb_connect_message()
{
    AdbMessage m = adbConnectMessage();
    TEST_ASSERT_EQUAL_UINT32(ADB_CNXN, m.command);
    TEST_ASSERT_EQUAL_UINT32(0x01000001, m.arg0);
    TEST_ASSERT_EQUAL_UINT32(4096, m.arg1);
    TEST_ASSERT_TRUE(m.data == std::string("host::meatloaf\0", 15));
}

void test_adb_n0inv()
{
    uint32_t inv = adbN0Inv(ADB_FIX_N[0]);
    TEST_ASSERT_EQUAL_HEX32(ADB_FIX_N0INV, inv);
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFFu, (uint32_t)(ADB_FIX_N[0] * inv));
}
void test_adb_base64()
{
    TEST_ASSERT_EQUAL_STRING("TWFu", adbBase64("Man").c_str());
    TEST_ASSERT_EQUAL_STRING("TWE=", adbBase64("Ma").c_str());
    TEST_ASSERT_EQUAL_STRING("TQ==", adbBase64("M").c_str());
    TEST_ASSERT_EQUAL_STRING("", adbBase64("").c_str());
}
void test_adb_public_key_blob()
{
    std::string b = adbPublicKeyBlob(ADB_FIX_N, ADB_FIX_RR, 65537, "meatloaf@cast");
    TEST_ASSERT_EQUAL(sizeof(ADB_FIX_BLOB), b.size()); // includes the final NUL
    TEST_ASSERT_TRUE(b == std::string(ADB_FIX_BLOB, sizeof(ADB_FIX_BLOB)));
}

static const char *ADB_DUMPSYS_MS =
    "Sessions Stack - have 2 sessions:\n"
    "  YouTube (userId=0)\n"
    "    package=com.amazon.firetv.youtube\n"
    "    active=false\n"
    "    state=PlaybackState {state=2, position=5000, buffered position=0, speed=0.0, updated=1, actions=0, custom actions=[], active item id=-1, error=null}\n"
    "  VLC (userId=0)\n"
    "    package=org.videolan.vlc\n"
    "    active=true\n"
    "    state=PlaybackState {state=3, position=62000, buffered position=0, speed=1.0, updated=1, actions=0, custom actions=[], active item id=-1, error=null}\n";

void test_adb_shell_quote()
{
    TEST_ASSERT_EQUAL_STRING("'a b'", adbShellQuote("a b").c_str());
    TEST_ASSERT_EQUAL_STRING("'it'\\''s'", adbShellQuote("it's").c_str());
    TEST_ASSERT_EQUAL_STRING("'x&y;z'", adbShellQuote("x&y;z").c_str());
}
void test_adb_play_command()
{
    CastMedia yt; yt.kind = CastMedia::YouTube; yt.value = "dQw4w9WgXcQ";
    TEST_ASSERT_EQUAL_STRING("am start -a android.intent.action.VIEW -d 'https://www.youtube.com/watch?v=dQw4w9WgXcQ'",
                             adbPlayCommand(yt, true).c_str());
    CastMedia u; u.kind = CastMedia::Url; u.value = "http://h/a.mp3"; u.content_type = "audio/mpeg";
    std::string c = adbPlayCommand(u, true);
    TEST_ASSERT_TRUE(mstr::endsWith(c, "-d 'http://h/a.mp3' -t 'audio/mpeg'"));
    TEST_ASSERT_TRUE(mstr::startsWith(c, "am start -a android.intent.action.VIEW "));
    u.content_type = "";
    TEST_ASSERT_TRUE(mstr::endsWith(adbPlayCommand(u, true), "-t 'video/*'"));
    TEST_ASSERT_EQUAL_STRING("am start -a android.intent.action.VIEW -d 'http://h/a.mp3'", adbPlayCommand(u, false).c_str());
}
void test_adb_classify_am_start()
{
    std::string err;
    TEST_ASSERT_TRUE(adbClassifyAmStart("Starting: Intent { act=android.intent.action.VIEW dat=http://h/a.mp4 }\n", err) == AdbAmResult::Ok);
    TEST_ASSERT_TRUE(adbClassifyAmStart("Starting: Intent { act=android.intent.action.VIEW }\n"
                                        "Error: Activity not started, unable to resolve Intent { act=android.intent.action.VIEW }\n",
                                        err) == AdbAmResult::NoActivity);
    TEST_ASSERT_TRUE(adbClassifyAmStart("Error: Bad component name: x\r\n", err) == AdbAmResult::Error);
    TEST_ASSERT_EQUAL_STRING("bad component name: x", err.c_str());
}
void test_adb_key_command()
{
    TEST_ASSERT_EQUAL_STRING("input keyevent 127", adbKeyCommand(ADB_KEY_PAUSE, 1).c_str());
    TEST_ASSERT_EQUAL_STRING("input keyevent 24 24 24", adbKeyCommand(ADB_KEY_VOL_UP, 3).c_str());
    std::string many = adbKeyCommand(ADB_KEY_VOL_UP, 40);
    int n = 0; for (size_t i = 0; (i = many.find(" 24", i)) != std::string::npos; i++) n++;
    TEST_ASSERT_EQUAL(25, n);
    TEST_ASSERT_EQUAL_STRING("input keyevent 24", adbKeyCommand(ADB_KEY_VOL_UP, 0).c_str());
}
void test_adb_media_session_picks_active()
{
    CastStatus st;
    TEST_ASSERT_TRUE(adbParseMediaSession(ADB_DUMPSYS_MS, st));
    TEST_ASSERT_TRUE(st.state == CastState::Playing);
    TEST_ASSERT_EQUAL(62, st.position);
    TEST_ASSERT_EQUAL(-1, st.duration);
    TEST_ASSERT_EQUAL_STRING("org.videolan.vlc", st.source.c_str());
}
void test_adb_media_session_none()
{
    std::string only = std::string(ADB_DUMPSYS_MS).substr(0, std::string(ADB_DUMPSYS_MS).find("  VLC"));
    CastStatus st;
    TEST_ASSERT_FALSE(adbParseMediaSession(only, st));
    TEST_ASSERT_FALSE(adbParseMediaSession("", st));
}
void test_adb_silk_focused()
{
    TEST_ASSERT_TRUE(adbSilkFocused("  mCurrentFocus=Window{1a2b u0 com.amazon.cloud9/com.amazon.slate.SlateActivity}\n"));
    TEST_ASSERT_FALSE(adbSilkFocused("  mCurrentFocus=Window{1 u0 com.amazon.tv.launcher/com.amazon.tv.launcher.ui.HomeActivity}\n"));
    TEST_ASSERT_FALSE(adbSilkFocused(""));
}

// Captured from a Fire TV (2026-12-07): YouTube playing, then `cat /proc/uptime`.
static const char *ADB_YT_PLAYING =
    "  package=com.amazon.alexamediaplayer.runtime.ftv\n"
    "  active=false\n"
    "  state=PlaybackState {state=0, position=0, buffered position=0, speed=0.0, updated=0, actions=6, custom actions=[], active item id=-1, error=null}\n"
    "  package=com.amazon.firetv.youtube\n"
    "  active=true\n"
    "  state=PlaybackState {state=3, position=16423, buffered position=0, speed=1.0, updated=700034142, actions=383, custom actions=[], active item id=-1, error=null}\n"
    "700042.27 2635174.00\n";
void test_adb_media_session_position_advances_while_playing()
{
    CastStatus st;
    TEST_ASSERT_TRUE(adbParseMediaSession(ADB_YT_PLAYING, st));
    TEST_ASSERT_TRUE(st.state == CastState::Playing);
    TEST_ASSERT_EQUAL(24, st.position); // 16.423 s + (700042.270 - 700034.142) s at speed 1.0
    TEST_ASSERT_EQUAL_STRING("com.amazon.firetv.youtube", st.source.c_str());
}
void test_adb_media_session_position_without_uptime_or_when_paused()
{
    std::string s(ADB_YT_PLAYING);
    std::string no_uptime = s.substr(0, s.find("700042.27"));
    CastStatus st;
    TEST_ASSERT_TRUE(adbParseMediaSession(no_uptime, st));
    TEST_ASSERT_EQUAL(16, st.position);
    std::string paused = s;
    paused.replace(paused.find("state=3, position=16423, buffered position=0, speed=1.0"), 55,
                   "state=2, position=16423, buffered position=0, speed=0.0");
    TEST_ASSERT_TRUE(adbParseMediaSession(paused, st));
    TEST_ASSERT_TRUE(st.state == CastState::Paused);
    TEST_ASSERT_EQUAL(16, st.position);
}
void test_adb_stop_command()
{
    CastStatus st;
    st.state = CastState::Playing;
    st.source = "com.amazon.firetv.youtube";
    TEST_ASSERT_EQUAL_STRING("am force-stop com.amazon.firetv.youtube", adbStopCommand(st).c_str());
    st.state = CastState::Paused;
    TEST_ASSERT_EQUAL_STRING("am force-stop com.amazon.firetv.youtube", adbStopCommand(st).c_str());
    st.source = "browser";
    TEST_ASSERT_EQUAL_STRING("am force-stop com.amazon.cloud9", adbStopCommand(st).c_str());
    st.source = "com.x; reboot";
    TEST_ASSERT_EQUAL_STRING("", adbStopCommand(st).c_str());
    st.source = "com.amazon.firetv.youtube";
    st.state = CastState::Idle;
    TEST_ASSERT_EQUAL_STRING("", adbStopCommand(st).c_str());
}

static void test_open_target_splits_device_and_fragment()
{
    CastOpenTarget t;
    castParseOpenTarget("roku ultra", t);
    TEST_ASSERT_EQUAL_STRING("roku ultra", t.device.c_str());
    TEST_ASSERT_FALSE(t.hasAction());
    castParseOpenTarget("#http://h/a.mp4", t);
    TEST_ASSERT_EQUAL_STRING("", t.device.c_str());
    TEST_ASSERT_EQUAL_STRING("http://h/a.mp4", t.url.c_str());
    TEST_ASSERT_EQUAL_STRING("", t.control.c_str());
    castParseOpenTarget("roku ultra#https://www.youtube.com/watch?v=aqz-KE-bpKQ&t=10", t);
    TEST_ASSERT_EQUAL_STRING("roku ultra", t.device.c_str());
    TEST_ASSERT_EQUAL_STRING("https://www.youtube.com/watch?v=aqz-KE-bpKQ&t=10", t.url.c_str());
    castParseOpenTarget("#c=pause", t);
    TEST_ASSERT_EQUAL_STRING("", t.url.c_str());
    TEST_ASSERT_EQUAL_STRING("pause", t.control.c_str());
    castParseOpenTarget("#c=vol%2050", t);
    TEST_ASSERT_EQUAL_STRING("vol 50", t.control.c_str());
    castParseOpenTarget("#u=http://h/x?a=1&b=2&c=seek 30", t);
    TEST_ASSERT_EQUAL_STRING("http://h/x?a=1&b=2", t.url.c_str());
    TEST_ASSERT_EQUAL_STRING("seek 30", t.control.c_str());
    castParseOpenTarget("#U=http://h/x", t);
    TEST_ASSERT_EQUAL_STRING("http://h/x", t.url.c_str());
    TEST_ASSERT_EQUAL_STRING("", t.control.c_str());
    castParseOpenTarget("#c=mute&u=http://h/y", t);
    TEST_ASSERT_EQUAL_STRING("http://h/y", t.url.c_str());
    TEST_ASSERT_EQUAL_STRING("mute", t.control.c_str());
    castParseOpenTarget("tv#", t);
    TEST_ASSERT_EQUAL_STRING("tv", t.device.c_str());
    TEST_ASSERT_FALSE(t.hasAction());
}


// ---- YouTube lounge (Chromecast YouTube app) ----

void test_yt_mdx_screen_id()
{
    TEST_ASSERT_EQUAL_STRING("{\"type\":\"getMdxSessionStatus\"}", ytMdxStatusRequest().c_str());
    TEST_ASSERT_EQUAL_STRING("f606",
        ytMdxScreenId("{\"type\":\"mdxSessionStatus\",\"data\":{\"screenId\":\"f606\",\"deviceId\":\"a0\"}}").c_str());
    TEST_ASSERT_EQUAL_STRING("", ytMdxScreenId("{\"type\":\"MEDIA_STATUS\",\"data\":{\"screenId\":\"x\"}}").c_str());
    TEST_ASSERT_EQUAL_STRING("", ytMdxScreenId("{\"type\":\"mdxSessionStatus\",\"data\":7}").c_str());
    TEST_ASSERT_EQUAL_STRING("", ytMdxScreenId("{not json").c_str());
}

void test_yt_form_escape_and_token_body()
{
    TEST_ASSERT_EQUAL_STRING("a-b_c.d~e%20%26%3D%2B", ytFormEscape("a-b_c.d~e &=+").c_str());
    TEST_ASSERT_EQUAL_STRING("screen_ids=f606", ytLoungeTokenBody("f606").c_str());
}

void test_yt_parse_lounge_token()
{
    std::string t;
    TEST_ASSERT_TRUE(ytParseLoungeToken(
        "{\"screens\":[{\"screenId\":\"f606\",\"refreshIntervalInMillis\":1123200000,\"loungeToken\":\"AB-_Rl\",\"expiration\":1}]}", t));
    TEST_ASSERT_EQUAL_STRING("AB-_Rl", t.c_str());
    TEST_ASSERT_FALSE(ytParseLoungeToken("{\"screens\":[]}", t));
    TEST_ASSERT_FALSE(ytParseLoungeToken("{\"screens\":[{\"loungeToken\":5}]}", t));
    TEST_ASSERT_FALSE(ytParseLoungeToken("<html>", t));
}

void test_yt_bind_url_and_body()
{
    TEST_ASSERT_EQUAL_STRING("https://www.youtube.com/api/lounge/bc/bind?RID=0&VER=8&CVER=1", ytBindUrl().c_str());
    TEST_ASSERT_EQUAL_STRING(
        "https://www.youtube.com/api/lounge/bc/bind?SID=28F1&gsessionid=8pm-V_K&RID=1&VER=8&CVER=1",
        ytBindUrl("28F1", "8pm-V_K", 1).c_str());
    const std::string b = ytBindBody();
    TEST_ASSERT_TRUE(b.find("device=REMOTE_CONTROL") != std::string::npos);
    TEST_ASSERT_TRUE(b.find("pairing_type=cast") != std::string::npos);
    TEST_ASSERT_TRUE(b.find("mdx-version=3") != std::string::npos);
    TEST_ASSERT_TRUE(b.find("name=Meatloaf") != std::string::npos);
}

void test_yt_parse_bind()
{
    // Shape of a real reply (2026-12-07, Chromecast with Google TV), trimmed.
    const char *reply = "1521\n[[0,[\"c\",\"28F16D4C61F16590\",\"\",8]]\n"
                        ",[1,[\"S\",\"8pmVKOalfpJoCfVKktKFlO-puVPvceg1XrYZvcGHTFU\"]]\n"
                        ",[2,[\"loungeStatus\",{\"queueId\":\"RQ\",\"devices\":\"[{\\\"app\\\":\\\"lb-v4\\\"}]\"}]]\n";
    std::string sid, gs;
    TEST_ASSERT_TRUE(ytParseBind(reply, sid, gs));
    TEST_ASSERT_EQUAL_STRING("28F16D4C61F16590", sid.c_str());
    TEST_ASSERT_EQUAL_STRING("8pmVKOalfpJoCfVKktKFlO-puVPvceg1XrYZvcGHTFU", gs.c_str());
    TEST_ASSERT_FALSE(ytParseBind("[[0,[\"c\",\"28F1\",\"\",8]]", sid, gs));   // no gsessionid
    TEST_ASSERT_FALSE(ytParseBind("[[1,[\"S\",\"8pm\"]]", sid, gs));           // no SID
    TEST_ASSERT_FALSE(ytParseBind("", sid, gs));
}

void test_yt_set_playlist_body()
{
    // The keys are req0 + the casttube name: "_videoId" -> "req0_videoId", "__sc" -> "req0__sc".
    // A double underscore after req0 on the data keys is silently ignored by YouTube.
    TEST_ASSERT_EQUAL_STRING(
        "req0__sc=setPlaylist&req0_videoId=HsqAYqMKlyw&req0_currentTime=0&req0_currentIndex=-1"
        "&req0_listId=&req0_audioOnly=false&count=1",
        ytSetPlaylistBody("HsqAYqMKlyw").c_str());
}

// ---- media kind: video / audio / image / unknown ----
void test_content_type_images()
{
    CastKind k;
    TEST_ASSERT_EQUAL_STRING("image/jpeg", castContentType("/a/tree.jpg", k).c_str());
    TEST_ASSERT_TRUE(k == CastKind::Image);
    TEST_ASSERT_EQUAL_STRING("image/jpeg", castContentType("/a/Tree.JPEG", k).c_str());
    TEST_ASSERT_TRUE(k == CastKind::Image);
    TEST_ASSERT_EQUAL_STRING("image/png", castContentType("/a/b.png", k).c_str());
    TEST_ASSERT_EQUAL_STRING("image/gif", castContentType("/a/b.gif", k).c_str());
    TEST_ASSERT_EQUAL_STRING("image/bmp", castContentType("/a/b.bmp", k).c_str());
    TEST_ASSERT_EQUAL_STRING("image/webp", castContentType("/a/b.webp", k).c_str());
    TEST_ASSERT_EQUAL_STRING("audio/mpeg", castContentType("/a/b.mp3", k).c_str());
    TEST_ASSERT_TRUE(k == CastKind::Audio);
    TEST_ASSERT_EQUAL_STRING("video/mp4", castContentType("/a/b.mp4", k).c_str());
    TEST_ASSERT_TRUE(k == CastKind::Video);
    TEST_ASSERT_EQUAL_STRING("video/mp4", castContentType("/mp3-128", k).c_str());
    TEST_ASSERT_TRUE(k == CastKind::Unknown);
}

void test_resolve_media_image_with_query()
{
    CastMedia m;
    std::string err;
    TEST_ASSERT_TRUE(castResolveMedia("HTTPS://x.org/Tree.JPG?w=1", "1.2.3.4", {}, nullptr, m, err));
    TEST_ASSERT_TRUE(m.media == CastKind::Image);
    TEST_ASSERT_EQUAL_STRING("image/jpeg", m.content_type.c_str());
    TEST_ASSERT_FALSE(m.audio);
    TEST_ASSERT_TRUE(castResolveMedia("https://x.org/live/mp3-128", "1.2.3.4", {}, nullptr, m, err));
    TEST_ASSERT_TRUE(m.media == CastKind::Unknown);
    TEST_ASSERT_TRUE(castResolveMedia("https://x.org/a.mp3", "1.2.3.4", {}, nullptr, m, err));
    TEST_ASSERT_TRUE(m.media == CastKind::Audio);
    TEST_ASSERT_TRUE(m.audio);
}

void test_sonos_refuses_images()
{
    CastMedia m;
    m.value = "http://x/a.jpg";
    m.media = CastKind::Image;
    m.content_type = "image/jpeg";
    std::string uri, err;
    TEST_ASSERT_FALSE(sonosPlayUri(m, uri, err));
    TEST_ASSERT_EQUAL_STRING("sonos cannot show images", err.c_str());
}

void test_firetv_image_is_typed()
{
    CastMedia m;
    m.value = "http://x/a.png";
    m.media = CastKind::Image;
    m.content_type = "image/png";
    TEST_ASSERT_EQUAL_STRING("am start -a android.intent.action.VIEW -d 'http://x/a.png' -t 'image/png'",
                             adbPlayCommand(m, true).c_str());
}

// ---- install <password> ----
void test_parse_install_keeps_password()
{
    CastCommand c;
    std::string err;
    TEST_ASSERT_TRUE(castParseCommand("INSTALL My Pass&1=x", c, err));
    TEST_ASSERT_TRUE(c.verb == CastVerb::Install);
    TEST_ASSERT_EQUAL_STRING("My Pass&1=x", c.arg.c_str());
    TEST_ASSERT_FALSE(castParseCommand("install", c, err));
    TEST_ASSERT_EQUAL_STRING("install needs a password", err.c_str());
}

void test_open_target_install_is_decoded()
{
    CastOpenTarget t;
    castParseOpenTarget("roku ultra#c=install%20My%20Pass", t);
    CastCommand c;
    std::string err;
    TEST_ASSERT_TRUE(castParseCommand(t.control, c, err));
    TEST_ASSERT_TRUE(c.verb == CastVerb::Install);
    TEST_ASSERT_EQUAL_STRING("My Pass", c.arg.c_str());
}

void test_stream_install_dispatch()
{
    auto d = std::make_shared<FakeDriver>();
    auto s = mk(d);
    put(*s, "install secret\r");
    TEST_ASSERT_EQUAL(1, (int)d->calls.size());
    TEST_ASSERT_EQUAL_STRING("install:secret", d->calls[0].c_str());

    auto d2 = std::make_shared<FakeDriver>();
    d2->install_default = true;
    auto s2 = mk(d2);
    put(*s2, "install secret\r");
    uint32_t n;
    std::string a = get(*s2, 512, n);
    TEST_ASSERT_TRUE(a == mstr::toPETSCII2("error,,,\"not supported\"\r"));
}


// ---- clip ----
static void test_parse_clip_link_only()
{
    CastCommand c; std::string err;
    TEST_ASSERT_TRUE(castParseCommand("clip http://x/a.mp3", c, err));
    TEST_ASSERT_TRUE(c.verb == CastVerb::Clip);
    TEST_ASSERT_EQUAL_STRING("http://x/a.mp3", c.arg.c_str());
    TEST_ASSERT_EQUAL(-1, c.level);
}

static void test_parse_clip_with_volume()
{
    CastCommand c; std::string err;
    TEST_ASSERT_TRUE(castParseCommand("clip http://x/a.mp3 30", c, err));
    TEST_ASSERT_TRUE(c.verb == CastVerb::Clip);
    TEST_ASSERT_EQUAL_STRING("http://x/a.mp3", c.arg.c_str());
    TEST_ASSERT_EQUAL(30, c.level);
}

static void test_parse_clip_volume_out_of_range()
{
    CastCommand c; std::string err;
    TEST_ASSERT_FALSE(castParseCommand("clip http://x/a.mp3 150", c, err));
    TEST_ASSERT_EQUAL_STRING("bad volume", err.c_str());
}

static void test_parse_clip_needs_link()
{
    CastCommand c; std::string err;
    TEST_ASSERT_FALSE(castParseCommand("clip", c, err));
    TEST_ASSERT_EQUAL_STRING("clip needs a link", err.c_str());
    err.clear();
    TEST_ASSERT_FALSE(castParseCommand("clip 30", c, err));
    TEST_ASSERT_EQUAL_STRING("clip needs a link", err.c_str());
}

static void test_stream_clip_default_not_supported()
{
    auto d = std::make_shared<FakeDriver>();
    auto s = mk(d);
    put(*s, "clip http://x/a.mp3\r");
    uint32_t n;
    std::string a = get(*s, 512, n);
    TEST_ASSERT_TRUE(a == mstr::toPETSCII2("error,,,\"not supported\"\r"));
}

// ---- pair ----
static void test_parse_pair_without_pin()
{
    CastCommand c; std::string err;
    TEST_ASSERT_TRUE(castParseCommand("pair", c, err));
    TEST_ASSERT_TRUE(c.verb == CastVerb::Pair);
    TEST_ASSERT_EQUAL_STRING("", c.arg.c_str());
}

static void test_parse_pair_keeps_leading_zero()
{
    CastCommand c; std::string err;
    TEST_ASSERT_TRUE(castParseCommand("pair 0123", c, err));
    TEST_ASSERT_TRUE(c.verb == CastVerb::Pair);
    TEST_ASSERT_EQUAL_STRING("0123", c.arg.c_str());
}

static void test_parse_pair_rejects_non_digit()
{
    CastCommand c; std::string err;
    TEST_ASSERT_FALSE(castParseCommand("pair 12a4", c, err));
    TEST_ASSERT_EQUAL_STRING("bad pin", err.c_str());
}

static void test_parse_pair_rejects_wrong_length()
{
    CastCommand c; std::string err;
    TEST_ASSERT_FALSE(castParseCommand("pair 123", c, err));
    TEST_ASSERT_EQUAL_STRING("bad pin", err.c_str());
    err.clear();
    TEST_ASSERT_FALSE(castParseCommand("pair 12345", c, err));
    TEST_ASSERT_EQUAL_STRING("bad pin", err.c_str());
}

static void test_stream_pair_default_not_supported()
{
    auto d = std::make_shared<FakeDriver>();
    auto s = mk(d);
    put(*s, "pair 1234\r");
    uint32_t n;
    std::string a = get(*s, 512, n);
    TEST_ASSERT_TRUE(a == mstr::toPETSCII2("error,,,\"not supported\"\r"));
}

// Sonos local WebSocket API. These reply shapes follow Sonos's documented
// Control API and the sonos-websocket library; they are NOT captured from a
// speaker.
static void test_sonos_ws_requests()
{
    TEST_ASSERT_EQUAL_STRING("wss://192.168.1.7:1443/websocket/api", sonosWsUrl("192.168.1.7").c_str());
    TEST_ASSERT_EQUAL_STRING("[{},{}]", sonosWsHouseholdRequest().c_str());

    auto g = nlohmann::json::parse(sonosWsGroupsRequest("Sonos_abc"), nullptr, false);
    TEST_ASSERT_TRUE(g.is_array() && g.size() == 2);
    TEST_ASSERT_EQUAL_STRING("groups:1", g[0]["namespace"].get<std::string>().c_str());
    TEST_ASSERT_EQUAL_STRING("getGroups", g[0]["command"].get<std::string>().c_str());
    TEST_ASSERT_EQUAL_STRING("Sonos_abc", g[0]["householdId"].get<std::string>().c_str());

    auto c = nlohmann::json::parse(sonosWsClipRequest("RINCON_1", "http://x/a.mp3", 30), nullptr, false);
    TEST_ASSERT_TRUE(c.is_array() && c.size() == 2);
    TEST_ASSERT_EQUAL_STRING("audioClip:1", c[0]["namespace"].get<std::string>().c_str());
    TEST_ASSERT_EQUAL_STRING("loadAudioClip", c[0]["command"].get<std::string>().c_str());
    TEST_ASSERT_EQUAL_STRING("RINCON_1", c[0]["playerId"].get<std::string>().c_str());
    TEST_ASSERT_EQUAL_STRING("Meatloaf", c[1]["name"].get<std::string>().c_str());
    TEST_ASSERT_EQUAL_STRING("cc.meatloaf", c[1]["appId"].get<std::string>().c_str());
    TEST_ASSERT_EQUAL_STRING("http://x/a.mp3", c[1]["streamUrl"].get<std::string>().c_str());
    TEST_ASSERT_EQUAL(30, c[1]["volume"].get<int>());

    auto c2 = nlohmann::json::parse(sonosWsClipRequest("RINCON_1", "http://x/a.mp3", -1), nullptr, false);
    TEST_ASSERT_FALSE(c2[1].contains("volume"));
}

static void test_sonos_ws_household()
{
    std::string id;
    TEST_ASSERT_TRUE(sonosWsHouseholdId("[{\"householdId\":\"Sonos_abc\",\"success\":false,\"type\":\"globalError\"},"
                                        "{\"_objectType\":\"globalError\",\"errorCode\":\"ERROR_MISSING_PARAMETERS\"}]", id));
    TEST_ASSERT_EQUAL_STRING("Sonos_abc", id.c_str());
    TEST_ASSERT_FALSE(sonosWsHouseholdId("garbage", id));
}

static void test_sonos_ws_player()
{
    const char *r = "[{\"namespace\":\"groups:1\",\"response\":\"getGroups\",\"success\":true},"
                    "{\"groups\":[],\"players\":["
                    "{\"id\":\"RINCON_1\",\"websocketUrl\":\"wss://192.168.1.7:1443/websocket/api\",\"capabilities\":[\"PLAYBACK\",\"AUDIO_CLIP\"]},"
                    "{\"id\":\"RINCON_2\",\"websocketUrl\":\"wss://192.168.1.8:1443/websocket/api\",\"capabilities\":[\"PLAYBACK\"]}]}]";
    std::string id, err;
    TEST_ASSERT_TRUE(sonosWsPlayerId(r, "wss://192.168.1.7:1443/websocket/api", id, err));
    TEST_ASSERT_EQUAL_STRING("RINCON_1", id.c_str());
    TEST_ASSERT_FALSE(sonosWsPlayerId(r, "wss://192.168.1.8:1443/websocket/api", id, err));
    TEST_ASSERT_EQUAL_STRING("this sonos cannot play clips", err.c_str());
    TEST_ASSERT_FALSE(sonosWsPlayerId(r, "wss://192.168.1.9:1443/websocket/api", id, err));
    TEST_ASSERT_EQUAL_STRING("speaker not found", err.c_str());
}

static void test_sonos_ws_clip_result()
{
    std::string err;
    TEST_ASSERT_TRUE(sonosWsClipResult("[{\"namespace\":\"audioClip:1\",\"response\":\"loadAudioClip\",\"success\":true},"
                                       "{\"_objectType\":\"audioClip\",\"id\":\"1\",\"status\":\"ACTIVE\"}]", err));
    TEST_ASSERT_FALSE(sonosWsClipResult("[{\"success\":false},{\"_objectType\":\"globalError\",\"errorCode\":\"ERROR_INVALID_PARAMETER\",\"reason\":\"Bad streamUrl\"}]", err));
    TEST_ASSERT_EQUAL_STRING("bad streamurl", err.c_str());
    TEST_ASSERT_FALSE(sonosWsClipResult("garbage", err));
    TEST_ASSERT_EQUAL_STRING("bad response", err.c_str());
}

// ---- Roku: Meatloaf Player helpers (fixtures captured 2026-12-09, Roku Ultra OS 16.0.4) ----
static const char *DEVINFO_ON = "<device-info>\n\t<serial-number>YJ000A596013</serial-number>\n\t<developer-enabled>true</developer-enabled>\n</device-info>";
static const char *DEVINFO_OFF = "<device-info>\n\t<serial-number>X02500VCT8M4</serial-number>\n\t<developer-enabled>false</developer-enabled>\n</device-info>";
static const char *APPS_OURS = "<apps>\n\t<app id=\"12\" type=\"appl\" version=\"5.2.1\">Netflix</app>\n\t<app id=\"dev\" type=\"appl\" version=\"1.0.1\">Meatloaf Player</app>\n</apps>";
static const char *APPS_OTHER = "<apps>\n\t<app id=\"dev\" type=\"appl\" version=\"2.0.0\">Some Dev Channel</app>\n</apps>";
static const char *MP_OURS = "<player state=\"play\" error=\"false\">\t<plugin id=\"dev\" name=\"Meatloaf Player\" bandwidth=\"1 bps\" />\t<position>1054 ms</position>\t<duration>7927959 ms</duration></player>";
static const char *MP_YOUTUBE = "<player state=\"play\" error=\"false\">\t<plugin id=\"837\" name=\"YouTube\" bandwidth=\"1 bps\" /></player>";
static const char *MP_OTHER_DEV = "<player state=\"play\" error=\"false\">\t<plugin id=\"dev\" name=\"Some Dev Channel\" bandwidth=\"1 bps\" /></player>";
static const char *ACTIVE_OURS = "<active-app>\n\t<app id=\"dev\" type=\"appl\" version=\"1.0.1\" ui-location=\"dev\">Meatloaf Player</app>\n</active-app>";

void test_roku_device_info()
{
    TEST_ASSERT_TRUE(rokuDeveloperEnabled(DEVINFO_ON));
    TEST_ASSERT_FALSE(rokuDeveloperEnabled(DEVINFO_OFF));
    TEST_ASSERT_FALSE(rokuDeveloperEnabled("<device-info></device-info>"));
    TEST_ASSERT_EQUAL_STRING("YJ000A596013", rokuSerialNumber(DEVINFO_ON).c_str());
    TEST_ASSERT_EQUAL_STRING("", rokuSerialNumber("<device-info></device-info>").c_str());
}

void test_roku_player_version()
{
    TEST_ASSERT_EQUAL_STRING("1.0.1", rokuPlayerVersion(APPS_OURS).c_str());
    TEST_ASSERT_EQUAL_STRING("", rokuPlayerVersion(APPS_OTHER).c_str());
    TEST_ASSERT_EQUAL_STRING("", rokuPlayerVersion("<apps></apps>").c_str());
}

void test_roku_player_is_current()
{
    TEST_ASSERT_TRUE(rokuPlayerIsCurrent(MP_OURS));
    TEST_ASSERT_TRUE(rokuPlayerIsCurrent(ACTIVE_OURS));
    TEST_ASSERT_FALSE(rokuPlayerIsCurrent(MP_YOUTUBE));
    TEST_ASSERT_FALSE(rokuPlayerIsCurrent(MP_OTHER_DEV));
    TEST_ASSERT_FALSE(rokuPlayerIsCurrent(APPS_OTHER));
    TEST_ASSERT_FALSE(rokuPlayerIsCurrent(""));
}

void test_roku_input_paths()
{
    TEST_ASSERT_EQUAL_STRING("/input?seek=600", rokuInputSeek(600).c_str());
    TEST_ASSERT_EQUAL_STRING("/input?seek=0", rokuInputSeek(-5).c_str());
    TEST_ASSERT_EQUAL_STRING("/input?cmd=pause", rokuInputCmd("pause").c_str());
}

void test_roku_install_body()
{
    const uint8_t zip[] = {'P', 'K', 3, 4, 0, 0xFF, '\r', '\n'};
    std::string b = rokuInstallBody("XyZ", zip, sizeof(zip));
    TEST_ASSERT_TRUE(b.compare(0, 7, "--XyZ\r\n") == 0);
    TEST_ASSERT_TRUE(b.find("Content-Disposition: form-data; name=\"mysubmit\"\r\n\r\nInstall\r\n--XyZ\r\n") != std::string::npos);
    TEST_ASSERT_TRUE(b.find("Content-Disposition: form-data; name=\"archive\"; filename=\"meatloaf-player.zip\"\r\n"
                            "Content-Type: application/octet-stream\r\n\r\n") != std::string::npos);
    TEST_ASSERT_TRUE(b.find(std::string((const char *)zip, sizeof(zip)) + "\r\n--XyZ--\r\n") != std::string::npos);
    TEST_ASSERT_TRUE(b.size() >= 9 && b.compare(b.size() - 9, 9, "--XyZ--\r\n") == 0);
}

void test_roku_install_result()
{
    TEST_ASSERT_TRUE(rokuInstallResult(200, "<font color=\"red\">Install Success.</font>").ok);
    TEST_ASSERT_TRUE(rokuInstallResult(200, "<font>Identical to previous version -- not replacing.</font>").ok);
    CastResult r = rokuInstallResult(200, "Install Failure: Compilation Failed.");
    TEST_ASSERT_FALSE(r.ok);
    TEST_ASSERT_EQUAL_STRING("roku player install failed", r.error.c_str());
    r = rokuInstallResult(401, "");
    TEST_ASSERT_EQUAL_STRING("roku developer password rejected: install <password>", r.error.c_str());
    r = rokuInstallResult(500, "Install Success");
    TEST_ASSERT_EQUAL_STRING("roku player install failed", r.error.c_str());
}

void test_cc_stop_app_payload()
{
    TEST_ASSERT_EQUAL_STRING("{\"requestId\":9,\"sessionId\":\"sess-1\",\"type\":\"STOP\"}",
                             ccStopAppPayload(9, "sess-1").c_str());
}

// ---- AirPlay photos ----
void test_airplay_is_jpeg()
{
    const uint8_t jpg[] = {0xFF, 0xD8, 0xFF, 0xE0}, png[] = {0x89, 'P', 'N', 'G'};
    TEST_ASSERT_TRUE(airplayIsJpeg(jpg, 4));
    TEST_ASSERT_FALSE(airplayIsJpeg(png, 4));
    TEST_ASSERT_FALSE(airplayIsJpeg(jpg, 2));
}

void test_airplay_request_head()
{
    std::string h = airplayRequestHead("PUT", "/photo", "sid", 12345, "image/jpeg");
    std::string whole = airplayRequest("PUT", "/photo", "sid", std::string(12345, 'x'), "image/jpeg");
    TEST_ASSERT_EQUAL_STRING(whole.substr(0, h.size()).c_str(), h.c_str());
    TEST_ASSERT_EQUAL((int)(h.size() + 12345), (int)whole.size());
    TEST_ASSERT_TRUE(h.find("Content-Length: 12345\r\n") != std::string::npos);
    TEST_ASSERT_TRUE(h.size() >= 4 && h.compare(h.size() - 4, 4, "\r\n\r\n") == 0);
}

// ---- Roku installer digest auth (done by hand: the Roku closes the connection after its 401) ----
void test_roku_digest_challenge()
{
    RokuDigest d;
    TEST_ASSERT_TRUE(rokuParseDigestChallenge("Digest qop=\"auth\", realm=\"rokudev\", nonce=\"1796800367\"", d));
    TEST_ASSERT_EQUAL_STRING("rokudev", d.realm.c_str());
    TEST_ASSERT_EQUAL_STRING("1796800367", d.nonce.c_str());
    TEST_ASSERT_EQUAL_STRING("auth", d.qop.c_str());
    TEST_ASSERT_FALSE(rokuParseDigestChallenge("Basic realm=\"x\"", d));
    TEST_ASSERT_FALSE(rokuParseDigestChallenge("Digest realm=\"x\"", d)); // no nonce
}

void test_roku_digest_authorization()
{
    RokuDigest d;
    d.realm = "rokudev"; d.nonce = "123"; d.qop = "auth";
    auto fake = [](const std::string &in) { return "H(" + in + ")"; };
    std::string a = rokuDigestAuthorization(d, "rokudev", "pw", "POST", "/plugin_install", "cn", fake);
    TEST_ASSERT_EQUAL_STRING(
        "Digest username=\"rokudev\", realm=\"rokudev\", nonce=\"123\", uri=\"/plugin_install\", "
        "algorithm=\"MD5\", qop=auth, nc=00000001, cnonce=\"cn\", "
        "response=\"H(H(rokudev:rokudev:pw):123:00000001:cn:auth:H(POST:/plugin_install))\"",
        a.c_str());
}

// Only "no such file" lets a new key be made: any other failed open may hide a good one.
static void test_key_file_is_missing_only_for_enoent()
{
    TEST_ASSERT_TRUE(castKeyFileMissing(ENOENT));
    const int retry[] = {ENOMEM, ENFILE, EMFILE, EIO, EACCES, 0};
    for (int e : retry) TEST_ASSERT_FALSE_MESSAGE(castKeyFileMissing(e), strerror(e));
}

static void test_adb_key_parse_no_memory()
{
    const int rcs[] = {MBEDTLS_ERR_PK_ALLOC_FAILED, MBEDTLS_ERR_PEM_ALLOC_FAILED, MBEDTLS_ERR_MPI_ALLOC_FAILED,
                       MBEDTLS_ERR_ASN1_ALLOC_FAILED,
                       // as mbedtls_rsa_import() and mbedtls_rsa_check_pubkey() report it
                       MBEDTLS_ERR_RSA_BAD_INPUT_DATA + MBEDTLS_ERR_MPI_ALLOC_FAILED,
                       MBEDTLS_ERR_RSA_KEY_CHECK_FAILED + MBEDTLS_ERR_MPI_ALLOC_FAILED,
                       MBEDTLS_ERR_PK_KEY_INVALID_FORMAT + MBEDTLS_ERR_ASN1_ALLOC_FAILED};
    for (int rc : rcs) TEST_ASSERT_TRUE_MESSAGE(adbKeyParseNoMemory(rc), std::to_string(rc).c_str());
}

static void test_adb_key_parse_malformed()
{
    const int rcs[] = {0, MBEDTLS_ERR_PK_KEY_INVALID_FORMAT, MBEDTLS_ERR_PEM_INVALID_DATA,
                       MBEDTLS_ERR_PEM_NO_HEADER_FOOTER_PRESENT, MBEDTLS_ERR_RSA_BAD_INPUT_DATA,
                       MBEDTLS_ERR_PK_PASSWORD_REQUIRED, MBEDTLS_ERR_ASN1_OUT_OF_DATA,
                       MBEDTLS_ERR_PK_KEY_INVALID_FORMAT + MBEDTLS_ERR_ASN1_LENGTH_MISMATCH,
                       MBEDTLS_ERR_RSA_BAD_INPUT_DATA + MBEDTLS_ERR_MPI_BAD_INPUT_DATA};
    for (int rc : rcs) TEST_ASSERT_FALSE_MESSAGE(adbKeyParseNoMemory(rc), std::to_string(rc).c_str());
}

static bool keyFileExists(const std::string &path)
{
    struct stat st;
    return stat(path.c_str(), &st) == 0;
}

static std::string keyFileRead(const std::string &path)
{
    FILE *file = fopen(path.c_str(), "r");
    TEST_ASSERT_NOT_NULL_MESSAGE(file, path.c_str());
    char buf[64] = {};
    size_t len = fread(buf, 1, sizeof(buf), file);
    fclose(file);
    return std::string(buf, len);
}

static void keyFileWrite(const std::string &path, const char *text)
{
    FILE *file = fopen(path.c_str(), "w");
    TEST_ASSERT_NOT_NULL_MESSAGE(file, path.c_str());
    fputs(text, file);
    fclose(file);
}

static void test_adb_key_write_file()
{
    TEST_ASSERT_EQUAL_INT(0, mkdir(KEY_DIR.c_str(), 0755));
    keyFileWrite(KEY_TMP, "left over by a power cut");
    TEST_ASSERT_TRUE(adbKeyWriteFile(KEY_PATH.c_str(), KEY_TMP.c_str(), "first key"));
    TEST_ASSERT_EQUAL_STRING("first key", keyFileRead(KEY_PATH).c_str());
    TEST_ASSERT_FALSE(keyFileExists(KEY_TMP));
#ifndef _WIN32 // Windows rename() does not replace a file
    TEST_ASSERT_TRUE(adbKeyWriteFile(KEY_PATH.c_str(), KEY_TMP.c_str(), "second"));
    TEST_ASSERT_EQUAL_STRING("second", keyFileRead(KEY_PATH).c_str());
    TEST_ASSERT_FALSE(keyFileExists(KEY_TMP));
#endif
}

static void test_adb_key_write_file_failure_keeps_old()
{
    TEST_ASSERT_EQUAL_INT(0, mkdir(KEY_DIR.c_str(), 0755));
    keyFileWrite(KEY_PATH, "old key");
    std::string missing = KEY_DIR + "/missing/adbkey.tmp";
    TEST_ASSERT_FALSE(adbKeyWriteFile(KEY_PATH.c_str(), missing.c_str(), "new key"));
    TEST_ASSERT_EQUAL_STRING("old key", keyFileRead(KEY_PATH).c_str());
}

static void test_adb_key_write_file_rename_failure_removes_tmp()
{
    TEST_ASSERT_EQUAL_INT(0, mkdir(KEY_DIR.c_str(), 0755));
    TEST_ASSERT_EQUAL_INT(0, mkdir(KEY_BLOCKER.c_str(), 0755));
    keyFileWrite(KEY_BLOCKER + "/x", "x");
    TEST_ASSERT_FALSE(adbKeyWriteFile(KEY_BLOCKER.c_str(), KEY_TMP.c_str(), "new key"));
    TEST_ASSERT_FALSE(keyFileExists(KEY_TMP));
    TEST_ASSERT_EQUAL_STRING("x", keyFileRead(KEY_BLOCKER + "/x").c_str());
}

int main(int, char **)
{
    UNITY_BEGIN();
    RUN_TEST(test_yt_mdx_screen_id);
    RUN_TEST(test_yt_form_escape_and_token_body);
    RUN_TEST(test_yt_parse_lounge_token);
    RUN_TEST(test_yt_bind_url_and_body);
    RUN_TEST(test_yt_parse_bind);
    RUN_TEST(test_yt_set_playlist_body);
    RUN_TEST(test_parse_play_without_link_resumes);
    RUN_TEST(test_adb_encode_header); RUN_TEST(test_adb_take_message_whole_and_split);
    RUN_TEST(test_adb_take_message_bad); RUN_TEST(test_adb_connect_message);
    RUN_TEST(test_adb_n0inv); RUN_TEST(test_adb_base64); RUN_TEST(test_adb_public_key_blob);
    RUN_TEST(test_adb_shell_quote); RUN_TEST(test_adb_play_command); RUN_TEST(test_adb_classify_am_start);
    RUN_TEST(test_adb_key_command); RUN_TEST(test_adb_media_session_picks_active); RUN_TEST(test_adb_media_session_none);
    RUN_TEST(test_adb_silk_focused);
    RUN_TEST(test_adb_media_session_position_advances_while_playing);
    RUN_TEST(test_adb_media_session_position_without_uptime_or_when_paused);
    RUN_TEST(test_adb_stop_command);
    RUN_TEST(test_key_file_is_missing_only_for_enoent);
    RUN_TEST(test_adb_key_parse_no_memory);
    RUN_TEST(test_adb_key_parse_malformed);
    RUN_TEST(test_adb_key_write_file);
    RUN_TEST(test_adb_key_write_file_failure_keeps_old);
    RUN_TEST(test_adb_key_write_file_rename_failure_removes_tmp);
    RUN_TEST(test_parse_volume); RUN_TEST(test_cc_volume); RUN_TEST(test_sonos_rendering_envelope);
    RUN_TEST(test_sonos_hms); RUN_TEST(test_sonos_envelope_escapes_uri); RUN_TEST(test_sonos_parse_status);
    RUN_TEST(test_sonos_fault_and_names); RUN_TEST(test_sonos_stream_without_extension_uses_radio_form); RUN_TEST(test_sonos_mdns_name); RUN_TEST(test_dedupe_sonos_beats_airplay);
    RUN_TEST(test_parse_play_keeps_case); RUN_TEST(test_parse_seek_forms);
    RUN_TEST(test_parse_ff_rew_default); RUN_TEST(test_parse_unknown_verb);
    RUN_TEST(test_youtube_id_forms);
    RUN_TEST(test_status_cut_lands_on_character_boundary); RUN_TEST(test_local_url_encodes_segments);
    RUN_TEST(test_local_url_refuses_web_root); RUN_TEST(test_resolve_local_missing);
    RUN_TEST(test_resolve_kinds); RUN_TEST(test_local_url_rejects_dot_segments);
    RUN_TEST(test_local_url_collapses_slashes); RUN_TEST(test_status_control_chars_become_spaces);
    RUN_TEST(test_parse_seek_out_of_range); RUN_TEST(test_status_full);
    RUN_TEST(test_status_unknown_fields_empty); RUN_TEST(test_status_error_uses_message);
    RUN_TEST(test_status_quote_in_source); RUN_TEST(test_line_buffer_split_writes);
    RUN_TEST(test_line_buffer_overflow); RUN_TEST(test_assign_names_merge_dedupe); RUN_TEST(test_assign_names_path_hostile); RUN_TEST(test_dedupe_by_ip_prefers_a_driver); RUN_TEST(test_status_long_source_fits_input_buffer);
    RUN_TEST(test_name_matches_wildcard); RUN_TEST(test_unsupported_driver);
    RUN_TEST(test_stream_write_dispatches_play_youtube); RUN_TEST(test_stream_read_alternates_line_then_zero);
    RUN_TEST(test_stream_error_line_once); RUN_TEST(test_stream_write_discards_partial_line);
    RUN_TEST(test_stream_local_file_rejected); RUN_TEST(test_stream_unsupported_driver);
    RUN_TEST(test_stream_overlong_line_error);
    RUN_TEST(test_ssdp_request_format); RUN_TEST(test_ssdp_parse_roku_response);
    RUN_TEST(test_ssdp_friendly_name); RUN_TEST(test_roku_media_player_playing);
    RUN_TEST(test_roku_media_player_none_idle); RUN_TEST(test_roku_device_name_fallback);
    RUN_TEST(test_roku_play_paths); RUN_TEST(test_roku_play_key_decision); RUN_TEST(test_roku_plugin_id);
    RUN_TEST(test_castv2_encode_matches_protoc); RUN_TEST(test_castv2_decode_roundtrip_and_truncation);
    RUN_TEST(test_cc_receiver_status_transport); RUN_TEST(test_cc_media_status_playing);
    RUN_TEST(test_cc_media_status_empty_is_idle); RUN_TEST(test_cc_load_reply_idle_loading_keeps_session); RUN_TEST(test_cc_idle_error_is_reported); RUN_TEST(test_cc_load_progress);
    RUN_TEST(test_castv2_take_frame); RUN_TEST(test_cc_request_id_and_errors);
    RUN_TEST(test_cc_receiver_picks_media_app); RUN_TEST(test_cc_update_media_clears_dead_session);
    RUN_TEST(test_cc_seek_target); RUN_TEST(test_cc_payloads); RUN_TEST(test_cc_match_reply);
    RUN_TEST(test_cc_queue_jump_payload); RUN_TEST(test_parse_next_prev); RUN_TEST(test_stream_next_prev_dispatch); RUN_TEST(test_open_target_splits_device_and_fragment); RUN_TEST(test_dedupe_keeps_model_from_airplay_entry);
    RUN_TEST(test_airplay_request_play); RUN_TEST(test_airplay_request_no_body); RUN_TEST(test_airplay_response_complete); RUN_TEST(test_airplay_response_incomplete); RUN_TEST(test_airplay_scrub); RUN_TEST(test_airplay_info_playing); RUN_TEST(test_airplay_info_paused); RUN_TEST(test_airplay_info_buffering); RUN_TEST(test_airplay_info_idle); RUN_TEST(test_airplay_info_failed_load_is_idle); RUN_TEST(test_airplay_info_live_stream); RUN_TEST(test_airplay_info_not_plist); RUN_TEST(test_airplay_seek_target); RUN_TEST(test_airplay_http_error); RUN_TEST(test_airplay_info_captured_appletv3); RUN_TEST(test_airplay_info_reads_top_level_keys_only); RUN_TEST(test_airplay_resolve_state_failed_load);
    RUN_TEST(test_airplay_info_loading_item_is_buffering); RUN_TEST(test_airplay_info_malformed_tags); RUN_TEST(test_airplay_info_huge_values_clamp); RUN_TEST(test_airplay_seek_infinite_duration_is_live); RUN_TEST(test_airplay_response_oversized_length);
    RUN_TEST(test_content_type_images); RUN_TEST(test_resolve_media_image_with_query); RUN_TEST(test_sonos_refuses_images); RUN_TEST(test_firetv_image_is_typed);
    RUN_TEST(test_parse_install_keeps_password); RUN_TEST(test_open_target_install_is_decoded); RUN_TEST(test_stream_install_dispatch);
    RUN_TEST(test_roku_device_info); RUN_TEST(test_roku_player_version); RUN_TEST(test_roku_player_is_current); RUN_TEST(test_roku_input_paths); RUN_TEST(test_roku_install_body); RUN_TEST(test_roku_install_result);
    RUN_TEST(test_cc_stop_app_payload);
    RUN_TEST(test_airplay_is_jpeg); RUN_TEST(test_airplay_request_head);
    RUN_TEST(test_roku_digest_challenge); RUN_TEST(test_roku_digest_authorization);
    RUN_TEST(test_parse_clip_link_only); RUN_TEST(test_parse_clip_with_volume);
    RUN_TEST(test_parse_clip_volume_out_of_range); RUN_TEST(test_parse_clip_needs_link);
    RUN_TEST(test_stream_clip_default_not_supported);
    RUN_TEST(test_parse_pair_without_pin); RUN_TEST(test_parse_pair_keeps_leading_zero);
    RUN_TEST(test_parse_pair_rejects_non_digit); RUN_TEST(test_parse_pair_rejects_wrong_length);
    RUN_TEST(test_stream_pair_default_not_supported);
    RUN_TEST(test_appletv_is_tvos);
    RUN_TEST(test_sonos_ws_requests); RUN_TEST(test_sonos_ws_household);
    RUN_TEST(test_sonos_ws_player); RUN_TEST(test_sonos_ws_clip_result);
    return UNITY_END();
}
