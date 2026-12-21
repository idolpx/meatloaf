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

#ifndef MEATLOAF_NETWORK_HTML_QUERY_H
#define MEATLOAF_NETWORK_HTML_QUERY_H

#if !defined(DISABLE_HTML_QUERY) && !defined(MIN_CONFIG) && !defined(MEATLOAF_FS)   // MEATLOAF-GATE

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

class CDocument;
class CNode;

enum class HtmlQueryKind {
    Single,
    Count,
    All,
};

enum class HtmlExtractMode {
    Text,       // normalized text (whitespace collapsed + UTF-8 punctuation cleanup)
    RawText,    // raw Gumbo node.text()
    OwnText,    // normalized direct text only (node.ownText())
    Attr,       // HTML attribute value (name in attrName)
    InnerHtml,  // source slice [startPos, endPos)
    OuterHtml,  // source slice [startPosOuter, endPosOuter)
    Tag,        // normalized tag name
};

struct HtmlQuerySpec {
    HtmlQueryKind kind = HtmlQueryKind::Single;
    HtmlExtractMode extract = HtmlExtractMode::Text;
    uint32_t index = 0;
    std::string attrName;
    std::string selector;
};

// Returns true if a trimmed, UTF-8 full-mode HTTP command line is an `hq` HTML query.
bool isHtmlQueryCommand(const std::string& cmd);

// Parses an `hq` command line into an HtmlQuerySpec.
// Returns true on success; on failure sets errOut and returns false.
bool parseHtmlQueryCommand(const std::string& cmd, HtmlQuerySpec& out, std::string& errOut);

// Normalizes UTF-8 punctuation to ASCII equivalents, collapses consecutive
// whitespace (including NBSP) to single spaces, and trims leading/trailing spaces.
std::string normalizeHtmlText(const std::string& utf8);

// Default maximum HTML body size parsed by HtmlQueryEngine.
#if defined(ESP_PLATFORM) && !defined(CONFIG_SPIRAM)
static constexpr size_t HTML_QUERY_DEFAULT_MAX_BYTES = 32 * 1024;
#else
static constexpr size_t HTML_QUERY_DEFAULT_MAX_BYTES = 512 * 1024;
#endif

// Stateful HTML document + last-selector cache for a single HTTP response.
// Non-owning view of source bytes is used only for :html / :outer slicing;
// caller must call reset() before invalidating the source buffer.
class HtmlQueryEngine {
public:
    HtmlQueryEngine();
    ~HtmlQueryEngine();

    HtmlQueryEngine(const HtmlQueryEngine&) = delete;
    HtmlQueryEngine& operator=(const HtmlQueryEngine&) = delete;

    void setMaxDocumentBytes(size_t maxBytes) { _maxDocumentBytes = maxBytes; }
    size_t maxDocumentBytes() const { return _maxDocumentBytes; }

    // Parses HTML into a Gumbo DOM (routed to PSRAM on ESP32).
    // Returns false and populates errOut on size overflow or parse failure.
    bool parse(const char* data, size_t len, std::string& errOut);

    bool isParsed() const { return _doc != nullptr; }

    // Drops DOM, source view, and selector cache.
    void reset();

    // Runs a parsed HtmlQuerySpec against the parsed document.
    // Returns true on valid query (resultOut may be empty if 0 matches / out of range,
    // except Count which always returns a decimal string such as "0").
    // Returns false and sets errOut on invalid CSS selector or unparsed document.
    bool query(const HtmlQuerySpec& spec, std::string& resultOut, std::string& errOut);

    // Exposed for unit testing cache hits.
    uint32_t selectorEvalCount() const { return _selectorEvalCount; }

private:
    std::string extractNode(CNode& node, const HtmlQuerySpec& spec) const;

    std::unique_ptr<CDocument> _doc;
    const char* _sourceData = nullptr;
    size_t _sourceLen = 0;
    size_t _maxDocumentBytes = HTML_QUERY_DEFAULT_MAX_BYTES;

    bool _hasCachedSelector = false;
    std::string _lastSelector;
    std::vector<CNode> _lastNodes;
    uint32_t _selectorEvalCount = 0;
};

#endif // !DISABLE_HTML_QUERY && !MIN_CONFIG && !MEATLOAF_FS  MEATLOAF-GATE

#endif // MEATLOAF_NETWORK_HTML_QUERY_H
