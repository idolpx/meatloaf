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

#if !defined(DISABLE_AI) && !defined(MIN_CONFIG) // MEATLOAF-GATE

#include "ai_provider.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>

static const char *const OPENAI = "openai";

static std::string lower(std::string s)
{
    for (char &c : s)
        c = tolower((unsigned char)c);
    return s;
}

// node[key] when it is an object, else null.
static const psram_json &child(const psram_json &node, const char *key)
{
    static const psram_json none;
    if (!node.is_object() || !node.contains(key) || !node.at(key).is_object())
        return none;
    return node.at(key);
}

std::string aiDefaultName(const psram_json &root)
{
    std::string name = lower(json_str(child(root, "ai"), "default"));
    return name.empty() ? OPENAI : name;
}

bool aiFindProvider(const psram_json &root, const std::string &name, AIProvider &out)
{
    out = {name.empty() ? aiDefaultName(root) : lower(name), "", "",
           "Answer in plain text without Markdown. Be brief, the reader has a 40 column screen."};
    if (out.name == OPENAI)
    {
        out.url = "https://api.openai.com/v1/chat/completions";
        out.model = "gpt-5.4-nano";
    }

    // Names edited by hand may have capitals. The lower case entry sorts last and wins.
    const psram_json &providers = child(child(root, "ai"), "providers");
    if (providers.is_object())
        for (auto it = providers.begin(); it != providers.end(); ++it)
        {
            if (lower(it.key().c_str()) != out.name)
                continue;
            const struct { const char *key; std::string &value; } fields[] = {
                {"url", out.url}, {"model", out.model}, {"system", out.system}};
            for (const auto &field : fields)
            {
                std::string value = json_str(it.value(), field.key);
                if (!value.empty())
                    field.value = value;
            }
        }
    return !out.url.empty();
}

std::vector<std::string> aiProviderNames(const psram_json &root)
{
    std::vector<std::string> names = {OPENAI};
    const psram_json &providers = child(child(root, "ai"), "providers");
    if (providers.is_object())
        for (auto it = providers.begin(); it != providers.end(); ++it)
        {
            const std::string name = lower(it.key().c_str());
            if (it.value().is_object() && std::find(names.begin(), names.end(), name) == names.end())
                names.push_back(name);
        }
    return names;
}

std::string aiOrigin(const std::string &url)
{
    size_t sep = url.find("://");
    if (sep == std::string::npos)
        return "";
    std::string scheme = lower(url.substr(0, sep));
    if (scheme != "http" && scheme != "https")
        return "";

    std::string authority = lower(url.substr(sep + 3));
    authority = authority.substr(0, authority.find_first_of("/?#"));

    // Only the characters of a host name or address: no user@, no backslash.
    size_t end;
    const char *allowed;
    if (!authority.empty() && authority[0] == '[')
    {
        end = authority.find(']');
        if (end == std::string::npos || end == 1)
            return "";
        allowed = "0123456789abcdef:.";
        if (authority.substr(1, end - 1).find_first_not_of(allowed) != std::string::npos)
            return "";
        end++;
    }
    else
    {
        end = authority.find(':');
        if (end == std::string::npos)
            end = authority.size();
        allowed = "abcdefghijklmnopqrstuvwxyz0123456789-._";
        if (end == 0 || authority.substr(0, end).find_first_not_of(allowed) != std::string::npos)
            return "";
    }

    std::string origin = scheme + "://" + authority.substr(0, end);
    if (end == authority.size())
        return origin;

    std::string port = authority.substr(end + 1);
    if (authority[end] != ':' || port.empty() || port.size() > 5 ||
        port.find_first_not_of("0123456789") != std::string::npos)
        return "";
    long n = strtol(port.c_str(), nullptr, 10);
    if (n < 1 || n > 65535)
        return "";
    if (n != (scheme == "http" ? 80 : 443))
        origin += ":" + std::to_string(n);
    return origin;
}

std::string aiNameFromUrl(const std::string &url)
{
    size_t start = url.find(':');
    start = url.find_first_not_of('/', start == std::string::npos ? 0 : start + 1);
    if (start == std::string::npos)
        return "";
    return lower(url.substr(start, url.find('/', start) - start));
}

bool aiValidName(const std::string &name)
{
    for (char c : name)
        if (!isalnum((unsigned char)c) && c != '-' && c != '_' && c != '.')
            return false;
    return !name.empty();
}

bool aiValidText(const std::string &text)
{
    const psram_json j = text;
    // Replacing and dropping bad bytes only agree when there are none.
    return j.dump(-1, ' ', false, psram_json::error_handler_t::replace) ==
           j.dump(-1, ' ', false, psram_json::error_handler_t::ignore);
}

// Where the command starts: a web socket frame may start with a framing byte.
static size_t commandStart(const std::string &line)
{
    size_t pos = 0;
    while (pos < line.size() && (line[pos] <= ' ' || line[pos] > '~'))
        pos++;
    return pos;
}

// The word at pos without its quotes; pos moves to the next one.
static std::string nextWord(const std::string &line, size_t &pos)
{
    std::string word;
    for (; pos < line.size() && line[pos] != ' '; pos++)
        if (line[pos] != '"')
            word += line[pos];
    while (pos < line.size() && line[pos] == ' ')
        pos++;
    return word;
}

bool aiIsKeyLine(const std::string &line)
{
    size_t pos = commandStart(line);
    return nextWord(line, pos) == "ai" && nextWord(line, pos) == "key";
}

std::string aiHideKey(const std::string &line)
{
    const bool keyLine = aiIsKeyLine(line);
    std::string out = line;
    size_t pos = commandStart(line);
    for (int n = 0; pos < line.size(); n++)
    {
        size_t at = pos;
        const bool secret = nextWord(line, pos).compare(0, 3, "sk-") == 0;
        // The fourth word of "ai key <name> <key>" and all after it.
        const bool rest = keyLine && n == 3;
        if (!secret && !rest)
            continue;
        for (const size_t end = rest ? line.size() : pos; at < end; at++)
            if (out[at] != ' ')
                out[at] = '*';
        if (rest)
            break;
    }
    return out;
}

#endif
