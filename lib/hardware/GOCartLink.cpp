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

#include "GOCartLink.h"

#ifdef PIN_GOCART_CS

#include <algorithm>
#include <atomic>
#include <cstring>
#include <memory>
#include <strings.h>

#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_random.h"
#include "esp_rom_crc.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "string_utils.h"

#define PROTOCOL_VERSION    1

#define REQUEST_SIZE        528
#define REQUEST_MAGIC       0x47
#define PAYLOAD_OFFSET      12
#define BLOCK_SIZE          512
#define REQUEST_CRC         524

#define RESPONSE_MAGIC      0x67
#define RESPONSE_CRC        60

#define CMD_STATUS          0x01
#define CMD_BEGIN           0x10
#define CMD_DATA            0x11
#define CMD_END             0x12
#define CMD_ABORT           0x13

#define BEGIN_FLAG_START    0x01
#define BEGIN_FLAG_STORE    0x02    // on the SD card also with the PSRAM
#define BEGIN_NAME_OFFSET   8
#define MAX_NAME_BYTES      127

#define NO_ANSWER_US        10000000

// CS high between two transactions: the cartridge polls the end of a frame and
// prepares the next response. It must never be shorter than 20 us
#define FRAME_GAP_US        100

// The cartridge is busy about 2 ms for every SD card write, less than a tick:
// sleep only when it does not answer for longer (file creation, start)
#define LOST_BEFORE_SLEEP   20

static const char *error_names[] = {
    "no error",
    "unknown command or payload not valid",
    "protocol version not supported",
    "file name not valid",
    "file too large, or wrong size",
    "not a CRT file",
    "SD card missing or not writable",
    "SD card full",
    "wrong CRC of the file (or of the PSRAM)",
    "file stored, but the cartridge cannot be started",
    "wrong session",
    "timeout",
};

// The console and the drive run on different tasks
static std::atomic<bool> link_in_use{false};

static uint16_t get16(const uint8_t *p) { return p[0] | (p[1] << 8); }
static uint32_t get32(const uint8_t *p) { return get16(p) | ((uint32_t)get16(p + 2) << 16); }

static void put16(uint8_t *p, uint16_t v)
{
    p[0] = v & 0xFF;
    p[1] = v >> 8;
}

static void put32(uint8_t *p, uint32_t v)
{
    put16(p, v & 0xFFFF);
    put16(p + 2, v >> 16);
}

const char *GOCartLink::stateName(uint8_t state)
{
    static const char *names[] = {"IDLE", "RECEIVING", "STORED", "STARTING", "RUNNING", "ERROR"};
    return state < sizeof(names) / sizeof(names[0]) ? names[state] : "unknown";
}

std::string GOCartLink::makeName(const std::string &name)
{
    std::string base = name;
    if (base.size() >= 4 && strcasecmp(base.c_str() + base.size() - 4, ".crt") == 0)
        base.resize(base.size() - 4);

    for (auto &c : base)
        if ((uint8_t)c < 0x20 || c == 0x7F || strchr("/\\:*?\"<>|", c))
            c = '_';

    base.erase(0, std::min(base.find_first_not_of('.'), base.size()));
    if (base.empty())
        base = "cartridge";

    // shorten without splitting a UTF-8 character
    if (base.size() > MAX_NAME_BYTES - 4)
    {
        size_t len = MAX_NAME_BYTES - 4;
        while (len > 0 && ((uint8_t)base[len] & 0xC0) == 0x80)
            len--;
        base.resize(len);
    }
    return base + ".crt";
}

std::string GOCartLink::nameFromPath(const std::string &path)
{
    std::string name = path;
    if (name.find("://") != std::string::npos)
    {
        name = name.substr(0, name.find_first_of("?#"));
        name = mstr::urlDecode(name, false);
    }
    return makeName(name.substr(name.find_last_of('/') + 1));
}

bool GOCartLink::fail(const std::string &reason)
{
    _error = reason;
    return false;
}

bool GOCartLink::begin()
{
    if (_owner)
        return true;
    if (link_in_use.exchange(true))
        return fail("link already in use");
    _owner = true;
    _answer_timeout = NO_ANSWER_US;

    _tx = (uint8_t *)heap_caps_calloc(1, REQUEST_SIZE, MALLOC_CAP_DMA);
    _rx = (uint8_t *)heap_caps_calloc(1, REQUEST_SIZE, MALLOC_CAP_DMA);
    if (!_tx || !_rx)
    {
        end();
        return fail("out of memory");
    }

    gpio_set_level(PIN_GOCART_CS, 1);
    gpio_set_direction(PIN_GOCART_CS, GPIO_MODE_OUTPUT);

    spi_bus_config_t bus = {};
    bus.mosi_io_num = PIN_GOCART_MOSI;
    bus.miso_io_num = PIN_GOCART_MISO;
    bus.sclk_io_num = PIN_GOCART_SCK;
    bus.quadwp_io_num = -1;
    bus.quadhd_io_num = -1;
    bus.max_transfer_sz = REQUEST_SIZE;

    esp_err_t err = spi_bus_initialize(GOCART_SPI_HOST, &bus, SPI_DMA_CH_AUTO);
    if (err != ESP_OK)
    {
        end();
        return fail(std::string("SPI bus: ") + esp_err_to_name(err));
    }
    _bus = true;

    spi_device_interface_config_t dev = {};
    dev.mode = 3;
    dev.clock_speed_hz = GOCART_SPI_CLOCK_MHZ * 1000 * 1000;
    dev.spics_io_num = -1;      // CS is driven by transfer()
    dev.queue_size = 1;
    err = spi_bus_add_device(GOCART_SPI_HOST, &dev, &_spi);
    if (err != ESP_OK)
    {
        _spi = nullptr;
        end();
        return fail(std::string("SPI device: ") + esp_err_to_name(err));
    }

    // no cartridge connected: a level that is not a valid response
    gpio_pullup_en(PIN_GOCART_MISO);

    // SCK gets the idle level of mode 3 with the first transaction: do it with
    // CS high, the cartridge must not see that edge
    spi_transaction_t t = {};
    t.length = 8;
    t.tx_buffer = _tx;
    t.rx_buffer = _rx;
    spi_device_transmit(_spi, &t);

    _transactions = _lost = _lost_in_a_row = 0;
    return true;
}

void GOCartLink::end()
{
    if (!_owner)
        return;

    if (_spi)
        spi_bus_remove_device(_spi);
    if (_bus)
        spi_bus_free(GOCART_SPI_HOST);
    _spi = nullptr;
    _bus = false;

    // inputs with a pull-up: do not power the cartridge while the C64 is off
    gpio_reset_pin(PIN_GOCART_CS);
    gpio_reset_pin(PIN_GOCART_SCK);
    gpio_reset_pin(PIN_GOCART_MOSI);
    gpio_reset_pin(PIN_GOCART_MISO);

    heap_caps_free(_tx);
    heap_caps_free(_rx);
    _tx = _rx = nullptr;

    _owner = false;
    link_in_use = false;
}

bool GOCartLink::transfer()
{
    spi_transaction_t t = {};
    t.length = REQUEST_SIZE * 8;
    t.tx_buffer = _tx;
    t.rx_buffer = _rx;

    esp_rom_delay_us(FRAME_GAP_US);
    gpio_set_level(PIN_GOCART_CS, 0);
    esp_rom_delay_us(1);
    esp_err_t err = spi_device_transmit(_spi, &t);
    esp_rom_delay_us(1);
    gpio_set_level(PIN_GOCART_CS, 1);

    if (err != ESP_OK)
        return fail(std::string("SPI transfer: ") + esp_err_to_name(err));
    return true;
}

bool GOCartLink::request(uint8_t cmd, uint32_t offset, const uint8_t *payload, uint16_t length,
                         Response &rsp, bool &valid)
{
    memset(_tx, 0, REQUEST_SIZE);
    _tx[0] = REQUEST_MAGIC;
    _tx[1] = cmd;
    put16(_tx + 2, ++_seq);
    put32(_tx + 4, offset);
    put16(_tx + 8, length);
    put16(_tx + 10, cmd == CMD_STATUS ? 0 : _session);
    if (length)
        memcpy(_tx + PAYLOAD_OFFSET, payload, length);
    put32(_tx + REQUEST_CRC, esp_rom_crc32_le(0, _tx, REQUEST_CRC));

    if (!transfer())
        return false;
    _transactions++;

    valid = _rx[0] == RESPONSE_MAGIC && get32(_rx + RESPONSE_CRC) == esp_rom_crc32_le(0, _rx, RESPONSE_CRC);
    if (!valid)
    {
        _lost++;
        // the time spent reading the file does not count
        if (_lost_in_a_row == 0)
            _lost_since = esp_timer_get_time();
        else if (esp_timer_get_time() - _lost_since > _answer_timeout)
            return fail("no answer from GOCart.64");
        if (++_lost_in_a_row > LOST_BEFORE_SLEEP)
            vTaskDelay(1);
        return true;
    }

    _lost_in_a_row = 0;
    rsp.version = _rx[1];
    rsp.ack_seq = get16(_rx + 2);
    rsp.next_offset = get32(_rx + 4);
    rsp.session = get16(_rx + 8);
    rsp.state = _rx[10];
    rsp.error = _rx[11];
    rsp.flags = get16(_rx + 12);
    rsp.max_size = get32(_rx + 14);
    return true;
}

bool GOCartLink::present(uint32_t timeout_ms)
{
    Response rsp;
    if (!_spi)
        return fail("link not started");

    _answer_timeout = timeout_ms * 1000;
    bool ok = status(rsp);
    _answer_timeout = NO_ANSWER_US;
    _lost_in_a_row = 0;
    return ok;
}

bool GOCartLink::status(Response &rsp)
{
    // the first valid response is about an older request
    for (int n = 0; n < 2;)
    {
        bool valid;
        if (!request(CMD_STATUS, 0, nullptr, 0, rsp, valid))
            return false;
        if (valid)
            n++;
    }
    return true;
}

void GOCartLink::abort()
{
    std::string reason = _error;    // keep the reason of the abort
    Response rsp;
    bool valid = false;

    for (int i = 0; i < 100; i++)
    {
        if (!request(CMD_ABORT, 0, nullptr, 0, rsp, valid))
            break;
        if (valid && rsp.state != RECEIVING)
            break;
    }
    _error = reason;
}

bool GOCartLink::send(const std::string &name, uint32_t size, bool start,
                      const Reader &read, const Progress &progress, bool wait_start,
                      bool store)
{
    Response rsp = {};
    bool valid = false;

    if (!_spi)
        return fail("link not started");
    if (!status(rsp))
        return false;
    if (rsp.version != PROTOCOL_VERSION)
        return fail("protocol version not supported");
    if (size > rsp.max_size)
        return fail("file too large");

    // The cartridge can ask again only for the last block sent before the
    // current one: two blocks are enough
    static_assert(BLOCK_SIZE == 512, "protocol");
    struct FreeCaps { void operator()(uint8_t *p) const { heap_caps_free(p); } };
    std::unique_ptr<uint8_t, FreeCaps> window((uint8_t *)heap_caps_malloc(2 * BLOCK_SIZE, MALLOC_CAP_8BIT));
    if (!window)
        return fail("out of memory");

    uint32_t loaded = 0;        // bytes read from the source
    uint32_t crc = 0;
    bool complete = false;      // the whole file has been read

    auto load = [&]() -> bool {
        uint8_t *block = window.get() + loaded % (2 * BLOCK_SIZE);
        uint32_t want = size ? std::min<uint32_t>(BLOCK_SIZE, size - loaded) : BLOCK_SIZE;
        uint32_t n = 0;
        while (n < want)
        {
            uint32_t r = read(block + n, want - n);
            if (r == 0)
                break;
            n += r;
        }
        crc = esp_rom_crc32_le(crc, block, n);
        loaded += n;
        complete = size ? loaded == size : n < want;
        if (size && n < want)
            return fail("the file is incomplete");
        return true;
    };

    // before BEGIN: a wrong file has no effect on the cartridge
    if (!load())
        return false;
    if (loaded < 16 || memcmp(window.get(), "C64 CARTRIDGE   ", 16) != 0)
        return fail("not a CRT file");

    // open the session
    do
        _session = esp_random() & 0xFFFF;
    while (_session == 0 || _session == rsp.session);

    uint8_t begin_payload[BEGIN_NAME_OFFSET + MAX_NAME_BYTES + 1] = {};
    if (name.size() > MAX_NAME_BYTES)
        return fail("file name too long");
    begin_payload[0] = PROTOCOL_VERSION;
    begin_payload[1] = (start ? BEGIN_FLAG_START : 0) | (store ? BEGIN_FLAG_STORE : 0);
    put32(begin_payload + 4, size);
    memcpy(begin_payload + BEGIN_NAME_OFFSET, name.c_str(), name.size());

    do
    {
        if (!request(CMD_BEGIN, 0, begin_payload, BEGIN_NAME_OFFSET + name.size() + 1, rsp, valid) ||
            !request(CMD_STATUS, 0, nullptr, 0, rsp, valid))
            return false;
    }
    while (!valid || rsp.session != _session);

    uint32_t offset = 0;
    while (true)
    {
        if (offset == loaded && !complete && !load())
        {
            abort();
            return false;
        }

        bool ok;
        if (offset < loaded)
        {
            uint16_t length = std::min<uint32_t>(BLOCK_SIZE, loaded - offset);
            ok = request(CMD_DATA, offset, window.get() + offset % (2 * BLOCK_SIZE), length, rsp, valid);
        }
        else
        {
            uint8_t end_payload[8];
            put32(end_payload, loaded);
            put32(end_payload + 4, crc);
            ok = request(CMD_END, 0, end_payload, sizeof(end_payload), rsp, valid);
        }
        if (!ok)
            return false;
        if (!valid)
            continue;               // not received: same request again
        if (rsp.session != _session)
            return fail("GOCart.64 has been reset during the transfer");
        if (rsp.state != RECEIVING)
            break;

        if (progress && !progress(rsp.next_offset))
        {
            fail("cancelled");
            abort();
            return false;
        }

        // the response does not include the request just sent
        if (offset == rsp.next_offset)
            offset = std::min(offset + BLOCK_SIZE, loaded);
        else
            offset = rsp.next_offset;
    }

    _last_flags = rsp.flags;

    // the cartridge starts now: it has received the request of this response
    if (rsp.state == STARTING && !wait_start)
        return true;

    while (!valid || rsp.state == STARTING)
    {
        vTaskDelay(pdMS_TO_TICKS(100));
        if (!request(CMD_STATUS, 0, nullptr, 0, rsp, valid))
            return false;
    }

    _last_flags = rsp.flags;
    if (rsp.state == FAILED)
        return fail(rsp.error < sizeof(error_names) / sizeof(error_names[0]) ? error_names[rsp.error] : "unknown error");
    return true;
}

#endif // PIN_GOCART_CS
