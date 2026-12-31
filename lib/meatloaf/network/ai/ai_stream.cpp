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

#include "ai_stream.h"

#include <algorithm>
#include <cstring>

#include "string_utils.h"

static constexpr size_t QUESTION_MAX = 4096;
static constexpr size_t BODY_MAX = 65536; // a reply that is not an event stream
static constexpr uint32_t FIRST_TEXT_MS = 60000;
static constexpr uint32_t NEXT_TEXT_MS = 30000;
static constexpr uint32_t LAST_BYTES_MS = 500; // from [DONE] to the end of the reply

// Codes of /status, beside 0 and the HTTP status.
enum { NO_CONNECTION = 1, TIMED_OUT = 2, REFUSED = 3 };

static std::string petscii(const std::string &utf8)
{
    AITextOut out;
    std::string text = out.feed(utf8);
    return text + out.finish();
}

AIMStream::AIMStream(std::string url, std::shared_ptr<AITransport> t, const AIProvider &p)
    : MStream(url), _t(std::move(t)), _provider(p.name), _chat(p.model, p.system) {}

bool AIMStream::open(std::ios_base::openmode m)
{
    mode = m;
    _open = _t && (m & std::ios_base::in) && (m & std::ios_base::out);
    return _open;
}

void AIMStream::close()
{
    if (!_open)
        return;
    drop();
    _chat.clear();
    _in.clear();
    _too_long = false;
    _t->close();
    _open = false;
}

uint32_t AIMStream::available()
{
    if (_out_pos < _out.size())
        return _out.size() - _out_pos;
    return _state == State::Pending || _state == State::Streaming ? 1 : 0;
}

uint32_t AIMStream::write(const uint8_t *buf, uint32_t size)
{
    if (!_open)
        return 0;
    for (uint32_t i = 0; i < size; i++)
    {
        if (buf[i] == '\r')
        {
            line(_in);
            _in.clear();
            _too_long = false;
        }
        else if (buf[i] == '\n')
            continue;
        else if (_in.size() < QUESTION_MAX)
            _in += (char)buf[i];
        else
            _too_long = true;
    }
    return size;
}

void AIMStream::line(const std::string &petscii_line)
{
    std::string text = mstr::toUTF8(petscii_line);
    if (text.empty())
        return;
    drop();
    if (_too_long)
        end(REFUSED, "?question too long");
    else if (text[0] == '/' && text[1] != '/')
        command(text);
    else
    {
        _question = text[0] == '/' ? text.substr(1) : text;
        _state = State::Pending;
    }
}

void AIMStream::command(const std::string &line)
{
    size_t space = std::min(line.find(' '), line.size());
    std::string word = mstr::toLowerCopy(line.substr(0, space));
    std::string argument;
    size_t start = line.find_first_not_of(' ', space);
    if (start != std::string::npos)
        argument = line.substr(start, line.find_last_not_of(' ') + 1 - start);

    std::string reply = "ok";
    if (word == "/new")
        _chat.clear();
    else if (word == "/model" && argument.empty())
        reply = "?model name missing";
    else if (word == "/model")
        _chat.setModel(argument);
    else if (word == "/system")
        _chat.setSystem(argument);
    else if (word == "/status")
    {
        // One field of at most 88 characters, for INPUT#.
        std::string text = petscii(_result).substr(0, 80);
        std::replace(text.begin(), text.end(), '"', '\'');
        _out = std::to_string(_code) + ",\"" + text + "\"";
        _state = State::Ended;
        return;
    }
    else
        reply = "?unknown command";

    _out = petscii(reply);
    _state = State::Ended;
}

void AIMStream::drop()
{
    if (_state == State::Streaming)
    {
        _t->stop();
        _chat.add(_question, _answer);
        _code = 0;
        _result = "ok";
    }
    _state = State::Idle;
    _events = AIEvents();
    _text = AITextOut();
    _answer.clear();
    _seen = false;
    _out.clear();
    _out_pos = 0;
    _owe_zero = false;
}

uint32_t AIMStream::read(uint8_t *buf, uint32_t size)
{
    if (!_open || size == 0)
        return 0;
    if (_owe_zero)
    {
        _owe_zero = false;
        return 0;
    }
    if (_out_pos == _out.size())
    {
        _out.clear();
        _out_pos = 0;
        _begin = _t->nowMs();
        if (_state == State::Pending)
            ask();
        else if (_state == State::Streaming)
        {
            _limit = NEXT_TEXT_MS;
            receive();
        }
    }
    size_t n = std::min<size_t>(_out.size() - _out_pos, size);
    memcpy(buf, _out.data() + _out_pos, n);
    _out_pos += n;
    _position += n;
    // A full buffer is handed over without another read, so then no 0 is owed. It would start
    // the next fill, which means the end of the answer.
    _owe_zero = n > 0 && n < size;
    return n;
}

void AIMStream::ask()
{
    _limit = FIRST_TEXT_MS;
    _http = _t->start(_chat.request(_question), _limit);
    if (_http <= 0)
    {
        int code = _http == AITransport::NO_CONNECTION ? NO_CONNECTION
                 : _http == AITransport::TOO_LATE      ? TIMED_OUT
                                                       : REFUSED;
        return end(code, aiErrorText(_http, "", _provider));
    }
    const bool ok = _http / 100 == 2;
    if (ok && _t->eventStream())
        return receive();

    std::string body, bytes;
    AITransport::Rx rx;
    while ((rx = wait(bytes)) == AITransport::Rx::Data && body.size() + bytes.size() <= BODY_MAX)
        body += bytes;
    if (rx != AITransport::Rx::End)
        _t->stop();

    if (!ok)
        return end(_http, aiErrorText(_http, body, _provider));
    take(aiPlainReply(body));
    std::string error = aiErrorMessage(body);
    if (!_out.empty())
        end();
    else if (!error.empty())
        end(_http, "?" + error);
    else if (rx == AITransport::Rx::Lost)
        end(NO_CONNECTION, "?connection lost");
    else
        end();
}

void AIMStream::receive()
{
    for (bool last = false;;)
    {
        std::string bytes;
        while (_events.error().empty() && _events.next(bytes))
            take(bytes);

        if (!_events.error().empty())
        {
            if (!last)
                _t->stop();
            return end(_http, "?" + _events.error());
        }
        if (last)
            return end();
        if (_events.done())
        {
            // Read the reply to its end, so that the connection can be used again.
            _limit = std::min(_limit, _t->nowMs() - _begin + LAST_BYTES_MS);
            AITransport::Rx rx;
            while ((rx = wait(bytes)) == AITransport::Rx::Data)
                ;
            if (rx != AITransport::Rx::End)
                _t->stop();
            return end();
        }
        if (!_out.empty())
        {
            _state = State::Streaming;
            return;
        }

        switch (wait(bytes))
        {
        case AITransport::Rx::Data:
            _events.feed(bytes);
            break;
        case AITransport::Rx::End:
            _events.feed("\n"); // the last line may have none
            last = true;
            break;
        case AITransport::Rx::Timeout:
            _t->stop();
            return end(TIMED_OUT, "?no answer");
        case AITransport::Rx::Lost:
            _t->stop();
            return end(NO_CONNECTION, "?connection lost");
        }
    }
}

AITransport::Rx AIMStream::wait(std::string &bytes)
{
    for (;;)
    {
        uint32_t spent = _t->nowMs() - _begin; // right when the clock wraps, too
        if (spent >= _limit)
            return AITransport::Rx::Timeout;
        bytes.clear();
        AITransport::Rx rx = _t->read(bytes, _limit - spent);
        if (rx != AITransport::Rx::Timeout)
            return rx;
    }
}

void AIMStream::take(const std::string &utf8)
{
    // One byte more than is remembered, so that AIConversation sees where to cut.
    _answer.append(utf8, 0, AI_ANSWER_MAX + 1 - _answer.size());
    _out += _text.feed(utf8);
    _seen |= !_out.empty();
}

void AIMStream::end(int code, const std::string &error)
{
    _out += _text.finish();
    _seen |= !_out.empty();
    if (_seen)
        _chat.add(_question, _answer);
    else if (error.empty())
        return end(TIMED_OUT, "?no answer");

    if (!error.empty())
        _out += (_seen ? "\r" : "") + petscii(error);
    _code = code;
    _result = error.empty() ? "ok" : error.substr(1);
    _state = State::Ended;
}

#endif
