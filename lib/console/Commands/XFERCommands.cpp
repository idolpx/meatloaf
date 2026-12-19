#include "XFERCommands.h"

#include <cstring>
#include <cstdarg>
#include <cerrno>
#include <stdio.h>
#include <stdlib.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/syslimits.h>
#include <esp_rom_crc.h>
#include <esp_timer.h>
#include <esp_rom_sys.h>
#include <iostream>
#include <sstream>
#include <sys/fcntl.h>
#include <sys/select.h>
#include <unistd.h>
#include <errno.h>
#include <esp_heap_caps.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/uart_vfs.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_vfs_cdcacm.h"

static inline void *psram_malloc(size_t sz) {
    void *p = heap_caps_malloc(sz, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : malloc(sz);
}

#include "string_utils.h"
#include "private_files.h"

#include "../Console.h"
#include "../Helpers/PWDHelpers.h"
#include "../../include/debug.h"

#define ChunkSize              64   //bytes to send in chunk before ack
#define ChunkAckChar          '+'   //char sent to ack chunk

#include "../console_rawio.h"
#include <esp_log.h>

// Protocol and error lines go straight to stdout: while a transfer runs the
// console object is quiet and drops everything sent through it.
static void xout(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vfprintf(stdout, fmt, ap);
    va_end(ap);
}

static int drop_log(const char *, va_list) { return 0; }

// No log line may land in the data: Debug_printv/Serial.printf from any task
// (through the console object) and ESP_LOG output are dropped while a
// transfer runs.
class ConsoleQuietGuard
{
public:
    ConsoleQuietGuard() : prev_(esp_log_set_vprintf(drop_log)) { console.setQuiet(true); }
    ~ConsoleQuietGuard()
    {
        fflush(stdout);
        console.setQuiet(false);
        esp_log_set_vprintf(prev_);
    }
private:
    vprintf_like_t prev_;
};

// Wire protocol: tx sends "<size>\r\n", the data, then "\r\n<crc32 hex>\r\n"
// once every ack is in, and waits for the host's "0 OK"; rx takes
// "<size> <crc32 hex>\n" and the data, and answers "0 OK" or an error. One
// ack ('+') goes back per ChunkSize bytes and one for a final partial chunk. Each ack is
// a credit, so a sender may run ahead of them: the board keeps up to TxWindow
// bytes unacknowledged when sending, and acks bytes as soon as it takes them
// out of the UART buffer when receiving (the host keeps fewer than the RX ring
// holds in flight, console_settings.c).
//
// The serial link itself can drop bytes at sustained speed (seen with a CH340
// on macOS, even with nothing sent the other way), so both commands take a
// byte range. A host moves a large file in segments, each with its own CRC,
// and sends only a damaged segment again:
//   tx <file> [offset [length [rate]]]   send that range, at most rate bytes/s
//   rx <file> [offset]            write at offset (0 creates or truncates)
#define TxWindow   4096
#define TxBurst    4      // bytes sent back to back when pacing
#define IoBlock    16384

// On a UART or USB Serial/JTAG console, read and write the driver directly:
// through stdio every byte is its own VFS call and driver call, which held a
// transfer to about 40 KB/s on a UART whatever the baud rate, and 60-70 KB/s
// on USB. Other transports (USB-CDC) use stdio.
#if defined(CONFIG_ESP_CONSOLE_UART_DEFAULT) || defined(CONFIG_ESP_CONSOLE_UART_CUSTOM)
#include "driver/uart.h"
#define XFER_UART ((uart_port_t)CONFIG_ESP_CONSOLE_UART_NUM)
#elif defined(CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG)
#include "driver/usb_serial_jtag.h"
#define XFER_USJ
#endif

// Read what is available, at least one byte, waiting up to timeout_ms.
// 0 on timeout.
static int console_read(uint8_t *buf, size_t max, int timeout_ms)
{
#ifdef XFER_UART
    size_t avail = 0;
    uart_get_buffered_data_len(XFER_UART, &avail);
    int n = 0;
    if (avail == 0)
    {
        n = uart_read_bytes(XFER_UART, buf, 1, pdMS_TO_TICKS(timeout_ms));
        if (n <= 0)
            return 0;
        uart_get_buffered_data_len(XFER_UART, &avail);
    }
    if (avail > max - n)
        avail = max - n;
    if (avail > 0)
    {
        int m = uart_read_bytes(XFER_UART, buf + n, avail, 0);
        if (m > 0)
            n += m;
    }
    return n;
#elif defined(XFER_USJ)
    int n = usb_serial_jtag_read_bytes(buf, max, pdMS_TO_TICKS(timeout_ms));
    return n > 0 ? n : 0;
#else
    // stdin is unbuffered (console_settings.c) and non-blocking for the
    // transfer (StdinNonBlock), so read() returns what is there.
    int fd = fileno(stdin);
    for (;;)
    {
        int n = read(fd, buf, max);
        if (n > 0)
            return n;
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(fd, &rfds);
        struct timeval tv = { timeout_ms / 1000, (timeout_ms % 1000) * 1000 };
        if (select(fd + 1, &rfds, nullptr, nullptr, &tv) <= 0)
            return 0;
    }
#endif
}

static void console_write(const void *buf, size_t len)
{
    fflush(stdout);         // anything xout() left in the stdio buffer first
#ifdef XFER_UART
    uart_write_bytes(XFER_UART, buf, len);
#elif defined(XFER_USJ)
    const uint8_t *p = (const uint8_t *)buf;
    while (len > 0)
    {
        int n = usb_serial_jtag_write_bytes(p, len, pdMS_TO_TICKS(1000));
        if (n <= 0)
            break;      // host gone: the acks will time out
        p += n;
        len -= n;
    }
#else
    fwrite(buf, 1, len, stdout);
    fflush(stdout);
#endif
}

class StdinNonBlock
{
public:
    StdinNonBlock() : fd_(fileno(stdin)), flags_(fcntl(fd_, F_GETFL, 0))
    {
        if (flags_ >= 0) fcntl(fd_, F_SETFL, flags_ | O_NONBLOCK);
    }
    ~StdinNonBlock() { if (flags_ >= 0) fcntl(fd_, F_SETFL, flags_); }
private:
    int fd_, flags_;
};

static std::string read_until(char delimiter)
{
    uint8_t byte = 0;
    std::string response;
    while (byte != delimiter)
    {
        if (console_read(&byte, 1, pdTICKS_TO_MS(MAX_READ_WAIT_TICKS)) != 1)
        {
            xout("3 Error: Response Timeout\r\n");
            return "";
        }

        if (byte != delimiter)
            response.push_back(byte);
    }
    return response;
}

static void send_acks(int n)
{
    static const char acks[16] = { '+','+','+','+','+','+','+','+','+','+','+','+','+','+','+','+' };
    while (n > 0)
    {
        int k = n < (int)sizeof(acks) ? n : (int)sizeof(acks);
        console_write(acks, k);
        n -= k;
    }
}

// When a transfer fails, the other side may still be sending: discard input
// until the line has been quiet for 100 ms, so none of it reaches the shell
// as command lines.
class DrainOnError
{
public:
    bool ok = false;
    ~DrainOnError()
    {
        if (ok) return;
        fflush(stdout);
        uint8_t junk[64];
        while (console_read(junk, sizeof(junk), 100) > 0) {}
    }
};

// Parse a non-negative decimal argument; false if it is not one.
static bool parse_offset(const char *s, long &out)
{
    char *end = nullptr;
    errno = 0;
    long v = strtol(s, &end, 10);
    if (errno || end == s || *end != '\0' || v < 0)
        return false;
    out = v;
    return true;
}

/* rx test.txt (then paste this data into the console)
10 261daee5
1234567890
*/
int rx(int argc, char **argv)
{
    // rx {filename} [offset]
    long offset = 0;
    if (argc < 2 || argc > 3 || (argc == 3 && !parse_offset(argv[2], offset)))
    {
        xout("rx {filename} [offset]\r\n");
        return EXIT_SUCCESS;
    }

    ConsoleRawIOGuard raw_io;
    ConsoleQuietGuard quiet;
    StdinNonBlock nonblock;
    DrainOnError drain;

    char filename[PATH_MAX];
    ESP32Console::console_realpath(argv[1], filename);

    // Open before reading the header: the host sends data right behind it,
    // and SD work while it arrives is what overflowed the UART RX FIFO.
    // Offset 0 creates or truncates; any other offset writes into the file
    // that earlier segments made.
    FILE *file = fopenUnlessPrivate(filename, offset ? "r+" : "w");
    if (file && offset && fseek(file, offset, SEEK_SET) != 0)
    {
        fclose(file);
        file = nullptr;
    }
    uint8_t *buffer = (uint8_t *)psram_malloc(IoBlock);
    if (file == nullptr || buffer == nullptr)
    {
        if (file) fclose(file);
        free(buffer);
        xout("2 Error: Can't open file!\r\n");
        return 2;
    }

    // get file size and checksum
    std::string s = read_until(' ');
    int size = atoi(s.c_str());
    std::string src_checksum = read_until('\n');
    mstr::trim(src_checksum);

    // Receive: ack each ChunkSize bytes as soon as they are out of the UART
    // buffer, then write the block to the file.
    int count = 0;
    uint32_t dest_checksum = 0;
    while (count < size)
    {
        int want = size - count;
        if (want > IoBlock) want = IoBlock;
        int fill = 0;
        while (fill < want)
        {
            int n = console_read(buffer + fill, want - fill, pdTICKS_TO_MS(MAX_READ_WAIT_TICKS));
            if (n == 0)
            {
                xout("3 Error: Receive Timeout at %d bytes\r\n", count + fill);
                fclose(file);
                free(buffer);
                return 3;
            }
            int before = count + fill;
            fill += n;
            int after = count + fill;
            int acks = after / ChunkSize - before / ChunkSize;
            if (after == size && after % ChunkSize) acks++;
            send_acks(acks);
        }
        if (fwrite(buffer, 1, fill, file) != (size_t)fill)
        {
            xout("2 Error: File write failed at %d bytes\r\n", count);
            fclose(file);
            free(buffer);
            return 2;
        }
        dest_checksum = esp_rom_crc32_le(dest_checksum, buffer, fill);
        count += fill;
    }
    fclose(file);
    free(buffer);

    // Check checksum
    if (strtoul(src_checksum.c_str(), nullptr, 16) != dest_checksum)
    {
        xout("2 Error: Checksum mismatch! src[%s] != dest[%08x]\r\n", src_checksum.c_str(), (unsigned) dest_checksum);
        return 2;
    }

    drain.ok = true;
    xout("0 OK\r\n");
    return EXIT_SUCCESS;
}

int tx(int argc, char **argv)
{
    // tx {filename} [offset [length [rate]]]
    long offset = 0, length = -1, rate = 0;
    if (argc < 2 || argc > 5
        || (argc >= 3 && !parse_offset(argv[2], offset))
        || (argc >= 4 && !parse_offset(argv[3], length))
        || (argc == 5 && !parse_offset(argv[4], rate)))
    {
        xout("tx {filename} [offset [length [rate]]]\r\n");
        return EXIT_SUCCESS;
    }

    ConsoleRawIOGuard raw_io;
    ConsoleQuietGuard quiet;
    StdinNonBlock nonblock;
    DrainOnError drain;

    char filename[PATH_MAX];
    ESP32Console::console_realpath(argv[1], filename);
    struct stat file_stat;
    if (stat(filename, &file_stat) != 0)
    {
        xout("2 Error: Can't open file!\r\n");
        return 2;
    }
    long size = file_stat.st_size > offset ? file_stat.st_size - offset : 0;
    if (length >= 0 && length < size)
        size = length;

    uint8_t *buffer = (uint8_t *)psram_malloc(IoBlock);
    FILE *file = fopenUnlessPrivate(filename, "r");
    if (file == nullptr || buffer == nullptr || fseek(file, offset, SEEK_SET) != 0)
    {
        if (file) fclose(file);
        free(buffer);
        xout("2 Error: Can't open file!\r\n");
        return 2;
    }

    // The CRC follows the data (computed while sending), so the range is
    // read from the card once.
    xout("%ld\r\n", size);
    uint32_t src_checksum = 0;

    // Send, keeping at most TxWindow bytes ahead of the acks. Each ack
    // acknowledges ChunkSize bytes (the last one, the rest of the range).
    int sent = 0, acks = 0;
    const int total_acks = (size + ChunkSize - 1) / ChunkSize;
    const int64_t t0 = esp_timer_get_time();
    auto take_acks = [&](int timeout_ms) -> bool {
        // Never read past the last ack: the host's "0 OK" line follows it.
        uint8_t a[64];
        int due = total_acks - acks;
        if (due <= 0) return false;
        int n = console_read(a, due < (int)sizeof(a) ? due : (int)sizeof(a), timeout_ms);
        for (int i = 0; i < n; i++)
            if (a[i] != ChunkAckChar)
                return false;
        acks += n;
        return n > 0;
    };
    while (sent < size)
    {
        long left = size - sent;
        size_t n = fread(buffer, 1, left < IoBlock ? left : IoBlock, file);
        if (n == 0) break;
        src_checksum = esp_rom_crc32_le(src_checksum, buffer, n);
        size_t off = 0;
        while (off < n)
        {
            // room in the window?
            while (sent - acks * ChunkSize >= TxWindow)
                if (!take_acks(pdTICKS_TO_MS(MAX_READ_WAIT_TICKS)))
                {
                    xout("\r\n3 Error: Ack Timeout at %d bytes\r\n", acks * ChunkSize);
                    fclose(file);
                    free(buffer);
                    return 3;
                }
            int room = TxWindow - (sent - acks * ChunkSize);
            int len = (int)(n - off) < room ? (int)(n - off) : room;
#ifdef XFER_UART
            // Only a UART needs pacing; USB transports have flow control.
            if (rate > 0)
            {
                // A USB-serial bridge may not take back-to-back bytes at
                // the line rate: a CH340 on macOS at 2 Mbps dropped runs of
                // bytes from bursts of 8 or more, never from 4 (measured).
                // Send TxBurst bytes at a time, no faster than rate.
                if (len > TxBurst) len = TxBurst;
                int64_t due = t0 + (int64_t)sent * 1000000 / rate;
                int64_t wait = due - esp_timer_get_time();
                if (wait >= 2 * portTICK_PERIOD_MS * 1000)
                    vTaskDelay(wait / (portTICK_PERIOD_MS * 1000));
                else if (wait > 0)
                    esp_rom_delay_us(wait);
            }
#endif
            console_write(buffer + off, len);
            off += len;
            sent += len;
            take_acks(0);       // collect whatever has come back
        }
    }
    fclose(file);
    free(buffer);

    while (acks < total_acks)
        if (!take_acks(pdTICKS_TO_MS(MAX_READ_WAIT_TICKS)))
        {
            xout("\r\n3 Error: Ack Timeout at %d bytes\r\n", acks * ChunkSize);
            return 3;
        }

    // End file data with CRLF and the CRC of what was sent
    xout("\r\n%08x\r\n", (unsigned) src_checksum);
    fflush(stdout);

    // Read response
    std::string response = read_until('\n');

    if (!mstr::startsWith(response, "0 OK"))
    {
        xout("2 Error: %s\r\n", response.c_str());
        return 2;
    }

    drain.ok = true;
    return EXIT_SUCCESS;
}


namespace ESP32Console::Commands
{
    const ConsoleCommand getRXCommand()
    {
        return ConsoleCommand("rx", &rx, "Receive file");
    }

    const ConsoleCommand getTXCommand()
    {
        return ConsoleCommand("tx", &tx, "Transmit file");
    }
}