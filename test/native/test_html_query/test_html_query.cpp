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

#include <unity.h>
#include <cstring>
#include <string>
#include "network/http/html_query.h"

void setUp() {}
void tearDown() {}

// --- Grammar & command detection tests ---

static void test_isHtmlQueryCommand_detection() {
    TEST_ASSERT_TRUE(isHtmlQueryCommand("hq title"));
    TEST_ASSERT_TRUE(isHtmlQueryCommand("HQ title"));
    TEST_ASSERT_TRUE(isHtmlQueryCommand("hq? a"));
    TEST_ASSERT_TRUE(isHtmlQueryCommand("hq[0] li"));
    TEST_ASSERT_TRUE(isHtmlQueryCommand("hq[*]@href a"));
    TEST_ASSERT_TRUE(isHtmlQueryCommand("hq@content meta"));
    TEST_ASSERT_TRUE(isHtmlQueryCommand("hq:html div"));
    TEST_ASSERT_TRUE(isHtmlQueryCommand("hq"));

    // Must NOT match HTTP request header commands or other verbs
    TEST_ASSERT_FALSE(isHtmlQueryCommand("h accept: text/html"));
    TEST_ASSERT_FALSE(isHtmlQueryCommand("h+ user-agent: test"));
    TEST_ASSERT_FALSE(isHtmlQueryCommand("hq-custom: header"));
    TEST_ASSERT_FALSE(isHtmlQueryCommand("j /title"));
    TEST_ASSERT_FALSE(isHtmlQueryCommand("status"));
    TEST_ASSERT_FALSE(isHtmlQueryCommand(""));
}

static void test_parse_valid_commands() {
    HtmlQuerySpec spec;
    std::string err;

    // Default: index 0, Text
    TEST_ASSERT_TRUE(parseHtmlQueryCommand("hq title", spec, err));
    TEST_ASSERT_EQUAL(HtmlQueryKind::Single, spec.kind);
    TEST_ASSERT_EQUAL(HtmlExtractMode::Text, spec.extract);
    TEST_ASSERT_EQUAL_UINT32(0, spec.index);
    TEST_ASSERT_EQUAL_STRING("title", spec.selector.c_str());

    // Count
    TEST_ASSERT_TRUE(parseHtmlQueryCommand("hq? tr.athing a.titleline", spec, err));
    TEST_ASSERT_EQUAL(HtmlQueryKind::Count, spec.kind);
    TEST_ASSERT_EQUAL_STRING("tr.athing a.titleline", spec.selector.c_str());

    // Explicit index
    TEST_ASSERT_TRUE(parseHtmlQueryCommand("hq[12] ul > li:nth-child(2)", spec, err));
    TEST_ASSERT_EQUAL(HtmlQueryKind::Single, spec.kind);
    TEST_ASSERT_EQUAL(HtmlExtractMode::Text, spec.extract);
    TEST_ASSERT_EQUAL_UINT32(12, spec.index);
    TEST_ASSERT_EQUAL_STRING("ul > li:nth-child(2)", spec.selector.c_str());

    // Attribute on match 0 (lowercased)
    TEST_ASSERT_TRUE(parseHtmlQueryCommand("HQ@HREF a[data-id=\"42\"]", spec, err));
    TEST_ASSERT_EQUAL(HtmlQueryKind::Single, spec.kind);
    TEST_ASSERT_EQUAL(HtmlExtractMode::Attr, spec.extract);
    TEST_ASSERT_EQUAL_UINT32(0, spec.index);
    TEST_ASSERT_EQUAL_STRING("href", spec.attrName.c_str());
    TEST_ASSERT_EQUAL_STRING("a[data-id=\"42\"]", spec.selector.c_str());

    // Index + attribute
    TEST_ASSERT_TRUE(parseHtmlQueryCommand("hq[3]@src img.thumb", spec, err));
    TEST_ASSERT_EQUAL(HtmlQueryKind::Single, spec.kind);
    TEST_ASSERT_EQUAL(HtmlExtractMode::Attr, spec.extract);
    TEST_ASSERT_EQUAL_UINT32(3, spec.index);
    TEST_ASSERT_EQUAL_STRING("src", spec.attrName.c_str());
    TEST_ASSERT_EQUAL_STRING("img.thumb", spec.selector.c_str());

    // All + mode
    TEST_ASSERT_TRUE(parseHtmlQueryCommand("hq[*]:OWN div.card", spec, err));
    TEST_ASSERT_EQUAL(HtmlQueryKind::All, spec.kind);
    TEST_ASSERT_EQUAL(HtmlExtractMode::OwnText, spec.extract);
    TEST_ASSERT_EQUAL_STRING("div.card", spec.selector.c_str());

    // Other modes
    TEST_ASSERT_TRUE(parseHtmlQueryCommand("hq:raw pre", spec, err));
    TEST_ASSERT_EQUAL(HtmlExtractMode::RawText, spec.extract);
    TEST_ASSERT_TRUE(parseHtmlQueryCommand("hq:html p", spec, err));
    TEST_ASSERT_EQUAL(HtmlExtractMode::InnerHtml, spec.extract);
    TEST_ASSERT_TRUE(parseHtmlQueryCommand("hq:outer p", spec, err));
    TEST_ASSERT_EQUAL(HtmlExtractMode::OuterHtml, spec.extract);
    TEST_ASSERT_TRUE(parseHtmlQueryCommand("hq:tag #main > *", spec, err));
    TEST_ASSERT_EQUAL(HtmlExtractMode::Tag, spec.extract);
    TEST_ASSERT_TRUE(parseHtmlQueryCommand("hq:text h1", spec, err));
    TEST_ASSERT_EQUAL(HtmlExtractMode::Text, spec.extract);
}

static void test_parse_invalid_commands() {
    HtmlQuerySpec spec;
    std::string err;

    TEST_ASSERT_FALSE(parseHtmlQueryCommand("hq", spec, err));
    TEST_ASSERT_EQUAL_STRING("HTML empty selector", err.c_str());

    TEST_ASSERT_FALSE(parseHtmlQueryCommand("hq   ", spec, err));
    TEST_ASSERT_EQUAL_STRING("HTML empty selector", err.c_str());

    TEST_ASSERT_FALSE(parseHtmlQueryCommand("hq[] div", spec, err));
    TEST_ASSERT_FALSE(parseHtmlQueryCommand("hq[abc] div", spec, err));
    TEST_ASSERT_FALSE(parseHtmlQueryCommand("hq[-1] div", spec, err));
    TEST_ASSERT_FALSE(parseHtmlQueryCommand("hq[0 div", spec, err));
    TEST_ASSERT_FALSE(parseHtmlQueryCommand("hq[99999999999] div", spec, err));
    TEST_ASSERT_FALSE(parseHtmlQueryCommand("hq@ div", spec, err));
    TEST_ASSERT_FALSE(parseHtmlQueryCommand("hq:unknown div", spec, err));
    TEST_ASSERT_FALSE(parseHtmlQueryCommand("hq?@href div", spec, err));
    TEST_ASSERT_FALSE(parseHtmlQueryCommand("hq[0]extra div", spec, err));
}

// --- Normalization tests ---

static void test_normalizeHtmlText() {
    TEST_ASSERT_EQUAL_STRING("Hello World", normalizeHtmlText("  \n\t Hello   \r\n  World \t ").c_str());

    // NBSP (U+00A0 = C2 A0) collapses with spaces
    std::string nbsp = "Foo\xC2\xA0\xC2\xA0" "Bar\xC2\xA0";
    TEST_ASSERT_EQUAL_STRING("Foo Bar", normalizeHtmlText(nbsp).c_str());

    // Smart quotes, dashes, ellipsis, bullet
    std::string punct = "\xE2\x80\x9C" "Hello\xE2\x80\x9D \xE2\x80\x98" "world\xE2\x80\x99 "
                        "\xE2\x80\x93 a \xE2\x80\x94 b\xE2\x80\xA6 \xE2\x80\xA2 item";
    TEST_ASSERT_EQUAL_STRING("\"Hello\" 'world' - a - b... * item", normalizeHtmlText(punct).c_str());

    TEST_ASSERT_EQUAL_STRING("", normalizeHtmlText("   \t\r\n  ").c_str());
}

// --- End-to-end DOM + CSS selector tests ---

static const char* SAMPLE_HTML =
    "<!doctype html><html><head>"
    "<title>  Meatloaf &amp; C64\n  News </title>"
    "<meta name=\"description\" content=\"Retro computing &quot;hub&quot;\">"
    "</head><body>"
    "<div id=\"main\">"
    "  <h1>Welcome \xE2\x80\x94 <span>Commodore 64</span></h1>"
    "  <ul class=\"stories\">"
    "    <li><a href=\"https://example.com/1\" class=\"story\">First &nbsp; Story</a></li>"
    "    <li><a href=\"https://example.com/2\" class=\"story\">Second\xE2\x80\xA6</a></li>"
    "    <li><a class=\"story\">No Link</a></li>"
    "  </ul>"
    "  <div class=\"price\">$19<b>.99</b></div>"
    "  <p>Unclosed paragraph with <br>break and <img src=\"logo.png\" alt=\"Logo\">"
    "  <p class=\"second\">Second paragraph"
    "</div></body></html>";

static std::string runCmd(HtmlQueryEngine& eng, const std::string& cmd, bool* okOut = nullptr, std::string* errOut = nullptr) {
    HtmlQuerySpec spec;
    std::string err, res;
    bool ok = parseHtmlQueryCommand(cmd, spec, err);
    if (ok) ok = eng.query(spec, res, err);
    if (okOut) *okOut = ok;
    if (errOut) *errOut = err;
    return res;
}

static void test_basic_queries_and_entities() {
    HtmlQueryEngine eng;
    std::string err;
    TEST_ASSERT_TRUE(eng.parse(SAMPLE_HTML, strlen(SAMPLE_HTML), err));
    TEST_ASSERT_TRUE(eng.isParsed());

    bool ok = false;
    TEST_ASSERT_EQUAL_STRING("Meatloaf & C64 News", runCmd(eng, "hq title", &ok).c_str());
    TEST_ASSERT_TRUE(ok);

    TEST_ASSERT_EQUAL_STRING("Welcome - Commodore 64", runCmd(eng, "hq #main > h1", &ok).c_str());
    TEST_ASSERT_TRUE(ok);

    TEST_ASSERT_EQUAL_STRING("Retro computing \"hub\"", runCmd(eng, "hq@content meta[name=description]", &ok).c_str());
    TEST_ASSERT_TRUE(ok);
}

static void test_count_and_indexing() {
    HtmlQueryEngine eng;
    std::string err;
    TEST_ASSERT_TRUE(eng.parse(SAMPLE_HTML, strlen(SAMPLE_HTML), err));

    bool ok = false;
    TEST_ASSERT_EQUAL_STRING("3", runCmd(eng, "hq? ul.stories a.story", &ok).c_str());
    TEST_ASSERT_TRUE(ok);

    // 0 matches returns "0" for count
    TEST_ASSERT_EQUAL_STRING("0", runCmd(eng, "hq? div.nonexistent", &ok).c_str());
    TEST_ASSERT_TRUE(ok);

    // Indexed text & attributes
    TEST_ASSERT_EQUAL_STRING("First Story", runCmd(eng, "hq[0] ul.stories a.story", &ok).c_str());
    TEST_ASSERT_EQUAL_STRING("https://example.com/1", runCmd(eng, "hq[0]@href ul.stories a.story", &ok).c_str());
    TEST_ASSERT_EQUAL_STRING("Second...", runCmd(eng, "hq[1] ul.stories a.story", &ok).c_str());
    TEST_ASSERT_EQUAL_STRING("https://example.com/2", runCmd(eng, "hq[1]@href ul.stories a.story", &ok).c_str());
    TEST_ASSERT_EQUAL_STRING("No Link", runCmd(eng, "hq[2] ul.stories a.story", &ok).c_str());
    // Missing attribute yields empty string (valid, EOI)
    TEST_ASSERT_EQUAL_STRING("", runCmd(eng, "hq[2]@href ul.stories a.story", &ok).c_str());
    TEST_ASSERT_TRUE(ok);

    // Out of range yields empty string (valid, EOI)
    TEST_ASSERT_EQUAL_STRING("", runCmd(eng, "hq[3] ul.stories a.story", &ok).c_str());
    TEST_ASSERT_TRUE(ok);
}

static void test_extract_modes_and_void_elements() {
    HtmlQueryEngine eng;
    std::string err;
    TEST_ASSERT_TRUE(eng.parse(SAMPLE_HTML, strlen(SAMPLE_HTML), err));

    bool ok = false;
    // ownText vs text
    TEST_ASSERT_EQUAL_STRING("$19.99", runCmd(eng, "hq div.price", &ok).c_str());
    TEST_ASSERT_EQUAL_STRING("$19", runCmd(eng, "hq:own div.price", &ok).c_str());

    // raw text preserves original whitespace/newlines
    TEST_ASSERT_EQUAL_STRING("  Meatloaf & C64\n  News ", runCmd(eng, "hq:raw title", &ok).c_str());

    // inner and outer HTML
    TEST_ASSERT_EQUAL_STRING("$19<b>.99</b>", runCmd(eng, "hq:html div.price", &ok).c_str());
    TEST_ASSERT_EQUAL_STRING("<div class=\"price\">$19<b>.99</b></div>", runCmd(eng, "hq:outer div.price", &ok).c_str());

    // Void element (:html empty, :outer opening tag, no crash/underflow)
    TEST_ASSERT_EQUAL_STRING("", runCmd(eng, "hq:html img", &ok).c_str());
    TEST_ASSERT_TRUE(ok);
    TEST_ASSERT_EQUAL_STRING("<img src=\"logo.png\" alt=\"Logo\">", runCmd(eng, "hq:outer img", &ok).c_str());
    TEST_ASSERT_TRUE(ok);
    TEST_ASSERT_EQUAL_STRING("img", runCmd(eng, "hq:tag img", &ok).c_str());

    // Malformed unclosed <p> tags recovered by HTML5 parser
    TEST_ASSERT_EQUAL_STRING("Second paragraph", runCmd(eng, "hq p.second", &ok).c_str());
}

static void test_all_mode_cr_joined() {
    HtmlQueryEngine eng;
    std::string err;
    TEST_ASSERT_TRUE(eng.parse(SAMPLE_HTML, strlen(SAMPLE_HTML), err));

    bool ok = false;
    TEST_ASSERT_EQUAL_STRING("First Story\rSecond...\rNo Link",
                             runCmd(eng, "hq[*] ul.stories a.story", &ok).c_str());
    TEST_ASSERT_TRUE(ok);

    // 1:1 alignment with nodes even when 3rd has no href
    TEST_ASSERT_EQUAL_STRING("https://example.com/1\rhttps://example.com/2\r",
                             runCmd(eng, "hq[*]@href ul.stories a.story", &ok).c_str());
    TEST_ASSERT_TRUE(ok);

    TEST_ASSERT_EQUAL_STRING("h1\rul\rdiv\rp\rp",
                             runCmd(eng, "hq[*]:tag #main > *", &ok).c_str());
    TEST_ASSERT_TRUE(ok);
}

static void test_selector_cache_and_reset() {
    HtmlQueryEngine eng;
    std::string err;
    TEST_ASSERT_TRUE(eng.parse(SAMPLE_HTML, strlen(SAMPLE_HTML), err));
    TEST_ASSERT_EQUAL_UINT32(0, eng.selectorEvalCount());

    // Same selector across count, text, and attr hits cache after 1st eval
    TEST_ASSERT_EQUAL_STRING("3", runCmd(eng, "hq? ul.stories a.story").c_str());
    TEST_ASSERT_EQUAL_STRING("First Story", runCmd(eng, "hq[0] ul.stories a.story").c_str());
    TEST_ASSERT_EQUAL_STRING("https://example.com/1", runCmd(eng, "hq[0]@href ul.stories a.story").c_str());
    TEST_ASSERT_EQUAL_STRING("Second...", runCmd(eng, "hq[1] ul.stories a.story").c_str());
    TEST_ASSERT_EQUAL_UINT32(1, eng.selectorEvalCount());

    // Different selector triggers a new eval
    TEST_ASSERT_EQUAL_STRING("Meatloaf & C64 News", runCmd(eng, "hq title").c_str());
    TEST_ASSERT_EQUAL_UINT32(2, eng.selectorEvalCount());

    // reset clears parsed state
    eng.reset();
    TEST_ASSERT_FALSE(eng.isParsed());
    bool ok = true;
    runCmd(eng, "hq title", &ok, &err);
    TEST_ASSERT_FALSE(ok);
}

static void test_invalid_css_selector_and_size_cap() {
    HtmlQueryEngine eng;
    std::string err;

    // Size cap enforcement
    eng.setMaxDocumentBytes(16);
    TEST_ASSERT_FALSE(eng.parse(SAMPLE_HTML, strlen(SAMPLE_HTML), err));
    TEST_ASSERT_EQUAL_STRING("HTML too large", err.c_str());
    TEST_ASSERT_FALSE(eng.isParsed());

    // Valid parse with normal cap
    eng.setMaxDocumentBytes(HTML_QUERY_DEFAULT_MAX_BYTES);
    TEST_ASSERT_TRUE(eng.parse(SAMPLE_HTML, strlen(SAMPLE_HTML), err));

    // Malformed CSS selector returns error instead of silent empty match
    bool ok = true;
    runCmd(eng, "hq div[unclosed", &ok, &err);
    TEST_ASSERT_FALSE(ok);
    TEST_ASSERT_EQUAL_STRING("HTML selector error", err.c_str());

    runCmd(eng, "hq div..bad", &ok, &err);
    TEST_ASSERT_FALSE(ok);
    TEST_ASSERT_EQUAL_STRING("HTML selector error", err.c_str());
}

int main(int, char**) {
    UNITY_BEGIN();
    RUN_TEST(test_isHtmlQueryCommand_detection);
    RUN_TEST(test_parse_valid_commands);
    RUN_TEST(test_parse_invalid_commands);
    RUN_TEST(test_normalizeHtmlText);
    RUN_TEST(test_basic_queries_and_entities);
    RUN_TEST(test_count_and_indexing);
    RUN_TEST(test_extract_modes_and_void_elements);
    RUN_TEST(test_all_mode_cr_joined);
    RUN_TEST(test_selector_cache_and_reset);
    RUN_TEST(test_invalid_css_selector_and_size_cap);
    return UNITY_END();
}
