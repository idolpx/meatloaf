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

#if !defined(DISABLE_WS) && !defined(MIN_CONFIG) // MEATLOAF-GATE

#include "ws_stream.h"

#include "../../../include/debug.h"
#include "string_utils.h"

#include <cstring>

std::string wsChannelLine(const std::string &msg, bool binary)
{
    if (binary) return msg + "\r";
    std::string text;
    text.reserve(msg.size());
    for (char c : msg)
        if (c != '\r') text += c;
    return mstr::toPETSCII2(text) + "\r";
}

WSMStream::WSMStream(std::string url, std::shared_ptr<WSTransport> t) : MStream(url), t_(std::move(t)) {}

bool WSMStream::open(std::ios_base::openmode m)
{
    mode = m;
    open_ = t_ && t_->connected();
    closed_ = !open_;
    return open_;
}

void WSMStream::close()
{
    if (open_ && t_) t_->close();
    open_ = false;
    closed_ = true;
    line_active_ = false;
    line_.clear();
    out_.clear();
}

uint32_t WSMStream::available()
{
    if (closed_) return 0;
    if (line_active_ && line_pos_ < line_.size()) return (uint32_t)(line_.size() - line_pos_);
    return 1; // a line (a message or an empty one) is always coming
}

uint32_t WSMStream::read(uint8_t *buf, uint32_t size)
{
    if (!open_ || size == 0) return 0;
    if (line_active_ && line_pos_ >= line_.size())
    {
        line_active_ = false;
        return 0;
    }
    if (!line_active_)
    {
        if (closed_) return 0;
        std::string msg;
        bool binary = false;
        switch (t_->receive(msg, binary, WS_READ_WAIT_MS))
        {
        case WSTransport::Rx::Message: line_ = wsChannelLine(msg, binary); break;
        case WSTransport::Rx::Timeout: line_ = "\r"; break;
        case WSTransport::Rx::Closed: closed_ = true; return 0;
        }
        line_pos_ = 0;
        line_active_ = true;
    }
    size_t n = line_.size() - line_pos_;
    if (n > size) n = size;
    memcpy(buf, line_.data() + line_pos_, n);
    line_pos_ += n;
    pos_ += (uint32_t)n;
    // The line ended exactly at the requested size: the caller's buffer is full
    // and its fill ends without another read(), so no 0 is owed. Owing one
    // would make the NEXT fill start with 0, which latches EOS.
    if (line_pos_ >= line_.size() && n == size) line_active_ = false;
    return (uint32_t)n;
}

uint32_t WSMStream::write(const uint8_t *buf, uint32_t size)
{
    if (!open_ || closed_ || !t_->connected()) return 0;
    for (uint32_t i = 0; i < size; i++)
    {
        char c = (char)buf[i];
        if (c == '\n') continue;
        if (c != '\r')
        {
            if (out_.size() < WS_LINE_MAX) out_ += c;
            else out_over_ = true;
            continue;
        }
        if (out_over_)
        {
            Debug_printv("ws: line over %d bytes dropped", WS_LINE_MAX);
        }
        else if (!t_->sendText(mstr::toUTF8(out_)))
        {
            Debug_printv("ws: send failed");
        }
        out_.clear();
        out_over_ = false;
    }
    return size;
}

#endif // DISABLE_WS
