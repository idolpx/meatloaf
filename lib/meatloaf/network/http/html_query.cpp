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

#if !defined(DISABLE_HTML_QUERY) && !defined(MIN_CONFIG) && !defined(MEATLOAF_FS)   // MEATLOAF-GATE

#include "html_query.h"

#include <Document.h>
#include <Node.h>
#include <Selection.h>
// <Parser.h> collides with gumbo's parser.h on case-insensitive filesystems
// (macOS): the preprocessor opens components/gumbo/parser.h and CParser /
// CSelector never appear. Include gumbo-query's header by path instead.
#include "../../../../components/gumbo-query/Parser.h"

#include <cctype>
#include <limits>

namespace {

char toLowerAscii(char c) {
    if (c >= 'A' && c <= 'Z') return static_cast<char>(c + ('a' - 'A'));
    return c;
}

std::string toLowerCopy(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) out.push_back(toLowerAscii(c));
    return out;
}

bool isAsciiSpace(unsigned char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v';
}

std::string trimCopy(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && isAsciiSpace(static_cast<unsigned char>(s[start]))) start++;
    size_t end = s.size();
    while (end > start && isAsciiSpace(static_cast<unsigned char>(s[end - 1]))) end--;
    return s.substr(start, end - start);
}

bool parseUnsigned32(const std::string& digits, uint32_t& out) {
    if (digits.empty()) return false;
    uint64_t val = 0;
    for (char c : digits) {
        if (c < '0' || c > '9') return false;
        val = val * 10 + static_cast<uint64_t>(c - '0');
        if (val > std::numeric_limits<uint32_t>::max()) return false;
    }
    out = static_cast<uint32_t>(val);
    return true;
}

} // namespace

bool isHtmlQueryCommand(const std::string& cmd) {
    if (cmd.size() < 2) return false;
    if (toLowerAscii(cmd[0]) != 'h' || toLowerAscii(cmd[1]) != 'q') return false;
    if (cmd.size() == 2) return true;
    char next = cmd[2];
    return next == ' ' || next == '\t' || next == '?' || next == '[' || next == '@' || next == ':';
}

bool parseHtmlQueryCommand(const std::string& cmd, HtmlQuerySpec& out, std::string& errOut) {
    out = HtmlQuerySpec{};
    errOut.clear();

    std::string trimmed = trimCopy(cmd);
    if (!isHtmlQueryCommand(trimmed)) {
        errOut = "HTML query syntax error";
        return false;
    }

    size_t sp = 0;
    while (sp < trimmed.size() && !isAsciiSpace(static_cast<unsigned char>(trimmed[sp]))) sp++;

    std::string verb = trimmed.substr(0, sp);
    std::string selector = (sp < trimmed.size()) ? trimCopy(trimmed.substr(sp + 1)) : std::string();

    if (selector.empty()) {
        errOut = "HTML empty selector";
        return false;
    }

    std::string mod = verb.substr(2);
    size_t pos = 0;

    if (mod == "?") {
        out.kind = HtmlQueryKind::Count;
        out.selector = selector;
        return true;
    }

    // Optional index modifier: [<n>] or [*]
    if (pos < mod.size() && mod[pos] == '[') {
        size_t close = mod.find(']', pos + 1);
        if (close == std::string::npos || close == pos + 1) {
            errOut = "HTML query syntax error";
            return false;
        }
        std::string inside = mod.substr(pos + 1, close - (pos + 1));
        if (inside == "*") {
            out.kind = HtmlQueryKind::All;
        } else {
            uint32_t idx = 0;
            if (!parseUnsigned32(inside, idx)) {
                errOut = "HTML query syntax error";
                return false;
            }
            out.kind = HtmlQueryKind::Single;
            out.index = idx;
        }
        pos = close + 1;
    }

    // Optional extractor modifier: @<attr> or :<mode>
    if (pos < mod.size()) {
        if (mod[pos] == '@') {
            std::string attr = mod.substr(pos + 1);
            if (attr.empty()) {
                errOut = "HTML query syntax error";
                return false;
            }
            out.extract = HtmlExtractMode::Attr;
            out.attrName = toLowerCopy(attr);
        } else if (mod[pos] == ':') {
            std::string mode = toLowerCopy(mod.substr(pos + 1));
            if (mode == "text") {
                out.extract = HtmlExtractMode::Text;
            } else if (mode == "raw") {
                out.extract = HtmlExtractMode::RawText;
            } else if (mode == "own") {
                out.extract = HtmlExtractMode::OwnText;
            } else if (mode == "html") {
                out.extract = HtmlExtractMode::InnerHtml;
            } else if (mode == "outer") {
                out.extract = HtmlExtractMode::OuterHtml;
            } else if (mode == "tag") {
                out.extract = HtmlExtractMode::Tag;
            } else {
                errOut = "HTML query syntax error";
                return false;
            }
        } else {
            errOut = "HTML query syntax error";
            return false;
        }
    }

    out.selector = selector;
    return true;
}

std::string normalizeHtmlText(const std::string& utf8) {
    std::string out;
    out.reserve(utf8.size());
    bool pendingSpace = false;

    auto emitChar = [&](char c) {
        if (isAsciiSpace(static_cast<unsigned char>(c))) {
            if (!out.empty()) pendingSpace = true;
            return;
        }
        if (pendingSpace) {
            out.push_back(' ');
            pendingSpace = false;
        }
        out.push_back(c);
    };

    auto emitLiteral = [&](const char* s) {
        if (pendingSpace) {
            out.push_back(' ');
            pendingSpace = false;
        }
        while (*s) out.push_back(*s++);
    };

    const size_t n = utf8.size();
    for (size_t i = 0; i < n; ) {
        unsigned char b0 = static_cast<unsigned char>(utf8[i]);

        // 2-byte UTF-8: U+00A0 (NBSP) = C2 A0
        if (b0 == 0xC2 && i + 1 < n && static_cast<unsigned char>(utf8[i + 1]) == 0xA0) {
            emitChar(' ');
            i += 2;
            continue;
        }

        // 3-byte UTF-8 punctuation: E2 80 xx
        if (b0 == 0xE2 && i + 2 < n && static_cast<unsigned char>(utf8[i + 1]) == 0x80) {
            unsigned char b2 = static_cast<unsigned char>(utf8[i + 2]);
            if (b2 == 0x98 || b2 == 0x99) {        // U+2018 / U+2019 ‘ ’
                emitChar('\'');
                i += 3;
                continue;
            }
            if (b2 == 0x9C || b2 == 0x9D) {        // U+201C / U+201D “ ”
                emitChar('"');
                i += 3;
                continue;
            }
            if (b2 == 0x93 || b2 == 0x94) {        // U+2013 / U+2014 – —
                emitChar('-');
                i += 3;
                continue;
            }
            if (b2 == 0xA6) {                      // U+2026 …
                emitLiteral("...");
                i += 3;
                continue;
            }
            if (b2 == 0xA2) {                      // U+2022 •
                emitChar('*');
                i += 3;
                continue;
            }
        }

        emitChar(static_cast<char>(b0));
        i++;
    }

    return out;
}

HtmlQueryEngine::HtmlQueryEngine() = default;
HtmlQueryEngine::~HtmlQueryEngine() = default;

void HtmlQueryEngine::reset() {
    _lastNodes.clear();
    _lastSelector.clear();
    _hasCachedSelector = false;
    _doc.reset();
    _sourceData = nullptr;
    _sourceLen = 0;
}

bool HtmlQueryEngine::parse(const char* data, size_t len, std::string& errOut) {
    reset();
    errOut.clear();

    if (data == nullptr || len == 0) {
        errOut = "HTML parse error";
        return false;
    }

    if (_maxDocumentBytes > 0 && len > _maxDocumentBytes) {
        errOut = "HTML too large";
        return false;
    }

    auto doc = std::unique_ptr<CDocument>(new (std::nothrow) CDocument());
    if (!doc) {
        errOut = "HTML parse error";
        return false;
    }

    std::string input(data, len);
    doc->parse(input);

    // Gumbo always produces at least an <html> root on valid allocation; if
    // allocation failed inside gumbo_parse_with_options, mpOutput is NULL and
    // find("html") returns 0 nodes.
    if (doc->find("html").nodeNum() == 0) {
        errOut = "HTML parse error";
        return false;
    }

    _doc = std::move(doc);
    _sourceData = data;
    _sourceLen = len;
    return true;
}

std::string HtmlQueryEngine::extractNode(CNode& node, const HtmlQuerySpec& spec) const {
    if (!node.valid()) return std::string();

    switch (spec.extract) {
        case HtmlExtractMode::Text:
            return normalizeHtmlText(node.text());
        case HtmlExtractMode::RawText:
            return node.text();
        case HtmlExtractMode::OwnText:
            return normalizeHtmlText(node.ownText());
        case HtmlExtractMode::Attr:
            return node.attribute(spec.attrName);
        case HtmlExtractMode::Tag:
            return node.tag();
        case HtmlExtractMode::InnerHtml: {
            if (_sourceData == nullptr || _sourceLen == 0) return std::string();
            size_t s = node.startPos();
            size_t e = node.endPos();
            if (s <= e && e <= _sourceLen) {
                return std::string(_sourceData + s, e - s);
            }
            return std::string();
        }
        case HtmlExtractMode::OuterHtml: {
            if (_sourceData == nullptr || _sourceLen == 0) return std::string();
            size_t s = node.startPosOuter();
            size_t e = node.endPosOuter();
            // Void / implicitly closed tags have end_pos.offset <= start_pos;
            // ensure outer HTML always includes at least the opening tag.
            size_t openEnd = node.startPos();
            if (e < openEnd) {
                e = openEnd;
            }
            if (s <= e && e <= _sourceLen) {
                return std::string(_sourceData + s, e - s);
            }
            return std::string();
        }
    }
    return std::string();
}

bool HtmlQueryEngine::query(const HtmlQuerySpec& spec, std::string& resultOut, std::string& errOut) {
    resultOut.clear();
    errOut.clear();

    if (!_doc) {
        errOut = "HTML parse error";
        return false;
    }

    if (!_hasCachedSelector || _lastSelector != spec.selector) {
        // Validate CSS selector explicitly so malformed syntax is reported
        // rather than silently returning 0 matches.
        CSelector* check = CParser::create(spec.selector);
        if (check == nullptr) {
            errOut = "HTML selector error";
            return false;
        }
        check->release();

        CSelection sel = _doc->find(spec.selector);
        _lastNodes.clear();
        size_t count = sel.nodeNum();
        _lastNodes.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            CNode node = sel.nodeAt(i);
            // gumbo-query's universal selector '*' (EDummy) also visits text/whitespace
            // nodes; CSS selectors match elements only. Every element has either a
            // normalized tag name (standard/synthetic) or an opening tag in source
            // (custom elements like <my-widget>).
            if (!node.tag().empty() || node.startPos() > node.startPosOuter()) {
                _lastNodes.push_back(node);
            }
        }
        _lastSelector = spec.selector;
        _hasCachedSelector = true;
        _selectorEvalCount++;
    }

    if (spec.kind == HtmlQueryKind::Count) {
        resultOut = std::to_string(_lastNodes.size());
        return true;
    }

    if (spec.kind == HtmlQueryKind::Single) {
        if (spec.index >= _lastNodes.size()) {
            return true;  // empty result -> immediate EOI
        }
        CNode node = _lastNodes[spec.index];
        resultOut = extractNode(node, spec);
        return true;
    }

    // HtmlQueryKind::All — join all matches with '\r'
    for (size_t i = 0; i < _lastNodes.size(); ++i) {
        if (i > 0) resultOut.push_back('\r');
        CNode node = _lastNodes[i];
        resultOut += extractNode(node, spec);
    }
    return true;
}

#endif // !DISABLE_HTML_QUERY && !MIN_CONFIG && !MEATLOAF_FS  MEATLOAF-GATE
