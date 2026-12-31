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

#include "ai_chat.h"

#include "mlConfig.h"

static constexpr size_t HISTORY_MAX = 16384;
static constexpr size_t ANSWER_MAX = 8192;
static constexpr size_t LINE_MAX_BYTES = 65536;
static constexpr size_t ERROR_MAX = 200;

// s cut to max bytes, never inside a UTF-8 character.
static std::string cut(const std::string &s, size_t max)
{
    if (s.size() <= max)
        return s;
    size_t end = max;
    while (end > 0 && max - end < 3 && (s[end] & 0xC0) == 0x80)
        end--;
    return s.substr(0, end);
}

// node[key], else null. Safe on any shape.
static const psram_json &member(const psram_json &node, const char *key)
{
    static const psram_json none;
    return node.is_object() && node.contains(key) ? node.at(key) : none;
}

// root.choices[0].<key>.content
static std::string content(const psram_json &root, const char *key)
{
    const psram_json &choices = member(root, "choices");
    if (!choices.is_array() || choices.empty())
        return "";
    return json_str(member(choices.at(0), key), "content");
}

// error.message, or error itself when it is a string: one line that fits
// in ERROR_MAX behind a "?". "" when there is none.
static std::string errorMessage(const psram_json &root)
{
    const psram_json &error = member(root, "error");
    std::string message = error.is_string() ? error.get<std::string>() : json_str(error, "message");
    for (char &c : message)
        if ((unsigned char)c < ' ' || c == 0x7f)
            c = ' ';
    return cut(message, ERROR_MAX - 1);
}

AIConversation::AIConversation(std::string model, std::string system)
    : _model(model), _system(system), _default_system(system) {}

void AIConversation::setModel(const std::string &m) { _model = m; }

void AIConversation::setSystem(const std::string &s) { _system = s.empty() ? _default_system : s; }

std::string AIConversation::request(const std::string &question) const
{
    psram_json messages = psram_json::array();
    auto message = [&messages](const char *role, const std::string &text) {
        messages.push_back({{"role", role}, {"content", text}});
    };
    message("system", _system);
    for (const auto &pair : _history)
    {
        message("user", pair.first);
        message("assistant", pair.second);
    }
    message("user", question);

    psram_json root = {{"model", _model}, {"messages", std::move(messages)}, {"stream", true}};
    return root.dump(-1, ' ', false, psram_json::error_handler_t::replace);
}

void AIConversation::add(const std::string &question, const std::string &answer)
{
    _history.emplace_back(question, cut(answer, ANSWER_MAX));

    size_t size = 0;
    for (const auto &pair : _history)
        size += pair.first.size() + pair.second.size();
    while (size > HISTORY_MAX)
    {
        size -= _history.front().first.size() + _history.front().second.size();
        _history.erase(_history.begin());
    }
}

void AIConversation::clear() { _history.clear(); }

void AIEvents::feed(const std::string &bytes)
{
    for (size_t pos = 0; pos < bytes.size();)
    {
        size_t end = bytes.find('\n', pos);
        size_t len = (end == std::string::npos ? bytes.size() : end) - pos;
        if (_line.size() + len > LINE_MAX_BYTES)
        {
            _too_long = true;
            _line.clear();
        }
        if (!_too_long)
            _line.append(bytes, pos, len);
        if (end == std::string::npos)
            break;
        if (!_too_long)
            _lines.push_back(std::move(_line));
        _line.clear();
        _too_long = false;
        pos = end + 1;
    }
}

bool AIEvents::next(std::string &text)
{
    text.clear();
    while (!_done && !_lines.empty())
    {
        std::string line = std::move(_lines.front());
        _lines.pop_front();
        if (line.compare(0, 5, "data:") != 0) // blank line, comment, other field
            continue;

        size_t start = line.find_first_not_of(' ', 5);
        if (start == std::string::npos)
            continue;
        if (line.compare(start, 6, "[DONE]") == 0)
        {
            _done = true;
            break;
        }

        psram_json root = psram_json::parse(line.begin() + start, line.end(), nullptr, false);
        if (root.is_discarded())
            continue;
        if (_error.empty())
            _error = errorMessage(root);
        text = content(root, "delta");
        return true;
    }
    return false;
}

std::string aiPlainReply(const std::string &json)
{
    return content(psram_json::parse(json, nullptr, false), "message");
}

std::string aiErrorMessage(const std::string &json)
{
    return errorMessage(psram_json::parse(json, nullptr, false));
}

std::string aiErrorText(int status, const std::string &body, const std::string &provider)
{
    switch (status)
    {
    case 0: return "?cannot connect";
    case -1: return "?no answer";
    case -2: return "?no key for " + provider;
    case 401:
    case 403: return "?key refused";
    case 429: return "?no credit or too many requests";
    }

    std::string message = aiErrorMessage(body);
    return message.empty() ? "?server error " + std::to_string(status) : "?" + message;
}

#endif
