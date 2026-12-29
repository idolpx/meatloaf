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

// GOCart.64 - multicart for the C64 expansion port (RP2350)
//
// Sends a CRT file to the cartridge with SPI: the cartridge starts it from its
// PSRAM, or stores it on its SD card and starts it. This is the master side of the protocol described in
// https://github.com/gtortone/GOCart.64/blob/main/docs/spi_protocol.md
//
// Only for the boards that define the PIN_GOCART_* pins in their pinmap.

#ifndef GOCART_LINK_H
#define GOCART_LINK_H

#include "../../include/pinmap.h"

#ifdef PIN_GOCART_CS

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

#include "driver/spi_master.h"

class GOCartLink
{
public:
    enum State : uint8_t
    {
        IDLE = 0,
        RECEIVING,
        STORED,
        STARTING,
        RUNNING,
        FAILED
    };

    struct Response
    {
        uint8_t version;
        uint16_t ack_seq;
        uint32_t next_offset;
        uint16_t session;
        uint8_t state;
        uint8_t error;
        uint16_t flags;         // bit 0: PSRAM, bit 1: SD card, bit 2: file in the PSRAM
        uint32_t max_size;
    };

    static constexpr uint16_t FLAG_PSRAM = 0x0001;
    static constexpr uint16_t FLAG_SD = 0x0002;
    static constexpr uint16_t FLAG_IN_PSRAM = 0x0004;   // not stored on the SD card

    // Reads up to size bytes of the file, returns 0 at the end
    using Reader = std::function<uint32_t(uint8_t *buf, uint32_t size)>;

    // Called during the transfer, returns false to cancel it
    using Progress = std::function<bool(uint32_t bytes)>;

    ~GOCartLink() { end(); }

    // Take and release the SPI bus and the pins. Only one link at a time: begin()
    // fails while another task is using it
    bool begin();
    void end();

    // Quick check: false if there is no answer in timeout_ms
    bool present(uint32_t timeout_ms = 300);

    // Current status of the cartridge
    bool status(Response &rsp);

    // Send a file. size is 0 if it is not known, name is the one on the SD card
    // of the cartridge (see makeName()). True if the file has been stored and,
    // if requested, started. Without wait_start it returns when the cartridge is
    // about to start, before the reset of the C64.
    // A file to start goes to the PSRAM of the cartridge, if it has one, and is
    // not stored (its saves still go to the SD card of the cartridge): store
    // asks for the copy of the CRT on the SD card too, to have it in the menu of
    // the cartridge. See lastFlags()
    bool send(const std::string &name, uint32_t size, bool start,
              const Reader &read, const Progress &progress, bool wait_start = true,
              bool store = false);

    // flags of the last response (FLAG_IN_PSRAM: the file sent is in the PSRAM)
    uint16_t lastFlags() const { return _last_flags; }

    // Reason of the last failure
    const std::string &error() const { return _error; }

    uint32_t transactions() const { return _transactions; }
    uint32_t lost() const { return _lost; }

    // File name accepted by the cartridge: no directory, ".crt" extension
    static std::string makeName(const std::string &name);

    // The same from a path or a url
    static std::string nameFromPath(const std::string &path);

    static const char *stateName(uint8_t state);

private:
    spi_device_handle_t _spi = nullptr;
    bool _owner = false;        // this object has the link
    bool _bus = false;
    uint8_t *_tx = nullptr;     // DMA buffers
    uint8_t *_rx = nullptr;

    uint16_t _seq = 0;
    uint16_t _session = 0;
    uint32_t _transactions = 0;
    uint32_t _lost = 0;         // transactions without a valid response
    uint32_t _lost_in_a_row = 0;
    int64_t _lost_since = 0;
    uint32_t _answer_timeout;   // us
    uint16_t _last_flags = 0;
    std::string _error;

    bool fail(const std::string &reason);
    bool transfer();

    // One transaction. valid is false if the cartridge was busy: the request
    // has been lost. Returns false if the link is down (reason in _error).
    // The response is about the request BEFORE this one
    bool request(uint8_t cmd, uint32_t offset, const uint8_t *payload, uint16_t length,
                 Response &rsp, bool &valid);

    void abort();
};

#endif // PIN_GOCART_CS
#endif // GOCART_LINK_H
