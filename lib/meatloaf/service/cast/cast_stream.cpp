// Meatloaf - A Commodore 64/128 multi-device emulator
// https://github.com/idolpx/meatloaf
// Copyright(C) 2020 James Johnston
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

// MEATLOAF-GATE
#if !defined(DISABLE_CAST) && !defined(MIN_CONFIG)

#include "cast_stream.h"
#include "string_utils.h"
#include <cstring>

CASTMStream::CASTMStream(std::string u, std::shared_ptr<CastDriver> driver, std::string meatloaf_ip,
                         std::vector<std::string> web_roots,
                         std::function<bool(const std::string &)> local_file_ok)
    : MStream(u), driver_(std::move(driver)), ip_(std::move(meatloaf_ip)),
      roots_(std::move(web_roots)), local_ok_(std::move(local_file_ok))
{
}

bool CASTMStream::open(std::ios_base::openmode m)
{
    mode = m;
    open_ = true;
    return true;
}

void CASTMStream::close()
{
    open_ = false;
    lb_.clear();
    has_error_ = false;
    error_.clear();
    line_active_ = false;
    line_.clear();
    line_pos_ = 0;
}

uint32_t CASTMStream::available()
{
    return line_active_ && line_pos_ < line_.size() ? (uint32_t)(line_.size() - line_pos_) : 0;
}

void CASTMStream::buildLine()
{
    CastStatus st;
    if (has_error_)
    {
        st.state = CastState::Error;
        st.error = error_;
        has_error_ = false;
        error_.clear();
    }
    else if (driver_)
    {
        CastResult r = driver_->status(st);
        if (!r.ok)
        {
            st = CastStatus();
            st.state = CastState::Error;
            st.error = r.error;
        }
    }
    else
    {
        st.state = CastState::Error;
        st.error = "not supported";
    }
    line_ = mstr::toPETSCII2(castFormatStatus(st));
    line_pos_ = 0;
    line_active_ = true;
}

uint32_t CASTMStream::read(uint8_t *buf, uint32_t size)
{
    if (!open_ || size == 0)
        return 0;
    // A fully delivered line ends the refill; the next read starts a new one.
    // Never two zeros in a row: the channel handler latches EOS on a refill of 0.
    if (line_active_ && line_pos_ >= line_.size())
    {
        line_active_ = false;
        return 0;
    }
    if (!line_active_)
        buildLine();
    size_t n = line_.size() - line_pos_;
    if (n > size)
        n = size;
    memcpy(buf, line_.data() + line_pos_, n);
    line_pos_ += n;
    pos_ += (uint32_t)n;
    return (uint32_t)n;
}

uint32_t CASTMStream::write(const uint8_t *buf, uint32_t size)
{
    if (!open_)
        return 0;
    // A new command invalidates any partially delivered status line.
    line_active_ = false;
    line_.clear();
    line_pos_ = 0;

    std::string utf8 = mstr::toUTF8(std::string((const char *)buf, size));
    lb_.feed((const uint8_t *)utf8.data(), utf8.size());
    std::string line;
    bool overflow = false;
    while (lb_.next(line, overflow))
    {
        if (overflow)
        {
            has_error_ = true;
            error_ = "line too long";
        }
        else
            execute(line);
    }
    return size;
}

void CASTMStream::execute(const std::string &line)
{
    has_error_ = false;
    error_.clear();
    CastCommand c;
    std::string err;
    if (!castParseCommand(line, c, err))
    {
        has_error_ = true;
        error_ = err;
        return;
    }
    if (!driver_)
    {
        has_error_ = true;
        error_ = "not supported";
        return;
    }
    CastResult r = CastResult::Ok();
    switch (c.verb)
    {
    case CastVerb::Play:
    {
        CastMedia m;
        if (!castResolveMedia(c.arg, ip_, roots_, local_ok_, m, err))
        {
            has_error_ = true;
            error_ = err;
            return;
        }
        r = driver_->play(m);
        break;
    }
    case CastVerb::Clip:
    {
        CastMedia m;
        if (!castResolveMedia(c.arg, ip_, roots_, local_ok_, m, err))
        {
            has_error_ = true;
            error_ = err;
            return;
        }
        r = driver_->clip(m, c.level);
        break;
    }
    case CastVerb::Pause: r = driver_->pause(); break;
    case CastVerb::Resume: r = driver_->resume(); break;
    case CastVerb::Stop: r = driver_->stop(); break;
    case CastVerb::Seek:
        r = c.relative ? driver_->seekBy(c.seconds) : driver_->seekTo(c.seconds);
        break;
    case CastVerb::FastForward: r = driver_->fastForward(c.seconds); break;
    case CastVerb::Rewind: r = driver_->rewind(c.seconds); break;
    case CastVerb::Next: r = driver_->next(); break;
    case CastVerb::Prev: r = driver_->previous(); break;
    case CastVerb::Volume: r = c.relative ? driver_->stepVolume(c.level) : driver_->setVolume(c.level); break;
    case CastVerb::Mute: r = driver_->setMuted(true); break;
    case CastVerb::Unmute: r = driver_->setMuted(false); break;
    case CastVerb::Install: r = driver_->installPlayer(c.arg); break;
    case CastVerb::Pair: r = driver_->pair(c.arg); break;
    }
    if (!r.ok)
    {
        has_error_ = true;
        error_ = r.error;
    }
}

#endif // DISABLE_CAST
