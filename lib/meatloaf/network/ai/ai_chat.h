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

#pragma once

#include <deque>
#include <string>
#include <utility>
#include <vector>

static constexpr size_t AI_ANSWER_MAX = 8192; // bytes of an answer that are remembered

// The conversation of one AI:// channel and the protocol it travels in.
class AIConversation {
public:
    AIConversation(std::string model, std::string system);
    void setModel(const std::string &m);
    void setSystem(const std::string &s);      // empty restores the one given to the constructor
    std::string request(const std::string &question) const;       // the JSON body
    void add(const std::string &question, const std::string &answer); // trims to the limits
    void clear();

private:
    std::string _model, _system, _default_system;
    std::vector<std::pair<std::string, std::string>> _history; // question, answer
};

// One event line or whole reply at a time.
class AIEvents {
public:
    void feed(const std::string &bytes);
    bool next(std::string &text);              // visible text, possibly empty; false = need more bytes
    bool done() const { return _done; }        // [DONE] seen
    std::string error() const { return _error; } // the server's message inside the stream, else ""

private:
    std::deque<std::string> _lines; // complete lines not yet parsed
    std::string _line, _error;
    bool _too_long = false, _done = false;
};

std::string aiPlainReply(const std::string &json);  // choices[0].message.content, else ""
std::string aiErrorMessage(const std::string &json); // the server's message as one line, else ""

// The one line answer for a failed question. status: HTTP status, or
// 0 no connection, -1 timed out, -2 no key.
std::string aiErrorText(int status, const std::string &body, const std::string &provider);

#endif
