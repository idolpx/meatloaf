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

// ws:// and wss:// on a C64 channel: each line written is one text message, each message received
// is one line. The connection is behind WSTransport, so the line logic is natively testable.

#pragma once

#include "meatloaf.h"

#include <memory>
#include <string>

#define WS_READ_WAIT_MS 1000 // a read with nothing queued waits this long, then answers an empty line
#define WS_LINE_MAX 1024     // a longer line written by the C64 is dropped

class WSTransport
{
public:
    enum class Rx { Message, Timeout, Closed };
    virtual ~WSTransport() = default;
    virtual bool sendText(const std::string &utf8) = 0;
    virtual Rx receive(std::string &msg, bool &binary, uint32_t timeout_ms) = 0;
    virtual bool connected() = 0;
    // Close frame (best effort), disconnect, and release any SessionBroker hold.
    virtual void close() = 0;
};

// One received message as the C64 reads it: a text message is converted to PETSCII with every CR
// dropped, so the only CR is the line's end; a binary message is passed through raw. Both end in CR.
std::string wsChannelLine(const std::string &msg, bool binary);

class WSMStream : public MStream
{
public:
    WSMStream(std::string url, std::shared_ptr<WSTransport> t);
    ~WSMStream() override { close(); }

    bool open(std::ios_base::openmode mode) override;
    void close() override;
    bool isOpen() override { return open_; }
    // Never two zeros in a row while connected: the channel handler latches EOS on a refill of 0.
    uint32_t read(uint8_t *buf, uint32_t size) override;
    uint32_t write(const uint8_t *buf, uint32_t size) override;
    bool seek(uint32_t) override { return false; }
    uint32_t size() override { return 0; }
    uint32_t available() override;
    uint32_t position() override { return pos_; }
    bool eos() override { return closed_; }
    bool isNetwork() override { return true; }
    // A message is not rebuilt on the next read the way a cast:// status is: never throw away
    // read-ahead bytes because the C64 wrote something.
    bool discardsReadAheadOnWrite() override { return false; }

private:
    std::shared_ptr<WSTransport> t_;
    bool open_ = false;
    bool closed_ = false;
    std::string line_;
    size_t line_pos_ = 0;
    bool line_active_ = false;
    std::string out_; // a line being written, not yet ended by CR
    bool out_over_ = false;
    uint32_t pos_ = 0;
};
