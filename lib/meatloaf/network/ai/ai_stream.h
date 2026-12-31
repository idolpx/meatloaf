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

// AI:// on a C64 channel: a line written is a question or a "/" command, what is read is the
// answer. The server is behind AITransport, so this runs in the native tests.

#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include "meatloaf.h"

#include "ai_chat.h"
#include "ai_provider.h"
#include "ai_text.h"

class AITransport {
public:
    enum class Rx { Data, Timeout, End, Lost };
    static constexpr int NO_CONNECTION = 0, TOO_LATE = -1, NO_KEY = -2;
    virtual ~AITransport() = default;
    // HTTP status, or one of the above. Keeps to timeout_ms itself. When it returns 0 or less,
    // nothing is left running, and stop() is not called.
    virtual int start(const std::string &body, uint32_t timeout_ms) = 0;
    virtual bool eventStream() = 0;                                // reply is text/event-stream
    // Waits inside the call, up to timeout_ms, for the first bytes: the caller does not pause.
    virtual Rx read(std::string &bytes, uint32_t timeout_ms) = 0;
    virtual void stop() = 0;       // give up the running answer; also called after Lost
    virtual void close() = 0;      // disconnect, release the broker hold
    virtual uint32_t nowMs() = 0;
};

class AIMStream : public MStream {
public:
    AIMStream(std::string url, std::shared_ptr<AITransport> t, const AIProvider &p);
    ~AIMStream() override { close(); }

    bool open(std::ios_base::openmode mode) override;
    void close() override;
    bool isOpen() override { return _open; }
    // Waits for text the C64 can see. After each piece one read returns 0, so that the channel
    // hands it over; a fill that starts with 0 is the end of the answer.
    uint32_t read(uint8_t *buf, uint32_t size) override;
    uint32_t write(const uint8_t *buf, uint32_t size) override;
    bool seek(uint32_t) override { return false; }
    uint32_t size() override { return 0; }
    uint32_t available() override;
    bool eos() override { return _state == State::Ended && _out_pos == _out.size(); }
    bool isNetwork() override { return true; }

private:
    // Pending: a question not sent yet. Streaming: more of the answer is to come.
    // Ended: all there is to read is in _out.
    enum class State { Idle, Pending, Streaming, Ended };

    void line(const std::string &petscii);
    void command(const std::string &line);
    void drop();                                     // forget the question or stop its answer
    void ask();
    void receive();
    AITransport::Rx wait(std::string &bytes);        // Timeout: the time of this read is up
    void take(const std::string &utf8);              // a piece of the answer
    void end(int code = 0, const std::string &error = "");

    std::shared_ptr<AITransport> _t;
    std::string _provider;
    AIConversation _chat;
    AIEvents _events;
    AITextOut _text;
    State _state = State::Idle;
    bool _open = false;

    std::string _in;                                 // a line being written
    bool _too_long = false;
    std::string _question, _answer;                  // for the history
    bool _seen = false;                              // the C64 got some of the answer
    std::string _out;                                // PETSCII to be read
    size_t _out_pos = 0;
    bool _owe_zero = false;
    uint32_t _begin = 0, _limit = 0;                 // of the running read
    int _http = 0, _code = 0;
    std::string _result = "ok";                      // for /status, with _code
};

#endif
