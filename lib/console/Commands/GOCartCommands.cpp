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

#include "GOCartCommands.h"

#ifdef PIN_GOCART_CS

#include <cstring>
#include <memory>
#include <string>

#include "esp_timer.h"

#include "../Console.h"
#include "../console_cancel.h"
#include "../Helpers/PWDHelpers.h"
#include "GOCartLink.h"
#include "meatloaf.h"
#include "string_utils.h"

static int usage()
{
    Serial.printf("gocart status\r\n"
                  "gocart send [-n] {file|url}   (-n: store only, do not start)\r\n");
    return EXIT_FAILURE;
}

static int gocart_error(const GOCartLink &link)
{
    Serial.printf("gocart: %s\r\n", link.error().c_str());
    return EXIT_FAILURE;
}

static int gocart_status()
{
    GOCartLink link;
    GOCartLink::Response rsp;
    if (!link.begin() || !link.status(rsp))
        return gocart_error(link);

    Serial.printf("protocol %u, %s, PSRAM: %s, SD card: %s, max file size: %lu\r\n",
                  rsp.version, GOCartLink::stateName(rsp.state),
                  (rsp.flags & GOCartLink::FLAG_PSRAM) ? "yes" : "no",
                  (rsp.flags & GOCartLink::FLAG_SD) ? "yes" : "no",
                  (unsigned long)rsp.max_size);
    return EXIT_SUCCESS;
}

static int gocart_send(const char *arg, bool start)
{
    std::unique_ptr<MFile> file(ESP32Console::resolveConsolePath(arg));
    auto in = file ? file->getSourceStream(std::ios_base::in) : nullptr;
    if (!in || !in->isOpen())
    {
        Serial.printf("gocart: cannot read '%s'\r\n", arg);
        return EXIT_FAILURE;
    }

    // Name on the cartridge: the last part of the path, or the one given by the
    // server if the url does not end with a CRT file
    std::string name = arg;
    if (mstr::contains(name, "://"))
    {
        name = name.substr(0, name.find_first_of("?#"));
        name = mstr::urlDecode(name, false);
    }
    name = name.substr(name.find_last_of('/') + 1);
    if (!mstr::endsWith(name, ".crt", false))
        name = file->getDownloadFilename();
    name = GOCartLink::makeName(name);

    GOCartLink link;
    if (!link.begin())
        return gocart_error(link);

    const uint32_t size = in->size();
    Serial.printf("sending %s (%lu bytes)\r\n", name.c_str(), (unsigned long)size);

    ESP32Console::cancel_begin();
    in->setSequentialAccess(true);

    const uint32_t step = 64 * 1024;
    uint32_t next = step;
    uint32_t sent = 0;
    int64_t t0 = esp_timer_get_time();

    bool ok = link.send(name, size, start,
        [&](uint8_t *buf, uint32_t n) { return in->read(buf, n); },
        [&](uint32_t bytes) {
            sent = bytes;
            if (bytes < next)
                return true;
            next += step;
            Serial.printf("\r%lu / %lu KB", (unsigned long)(bytes / 1024), (unsigned long)(size / 1024));
            return !ESP32Console::cancel_requested();
        });

    in->setSequentialAccess(false);
    in->close();
    if (sent >= step)
        Serial.printf("\r\n");
    if (!ok)
        return gocart_error(link);

    Serial.printf("%s in %.2f seconds, %lu transactions, %lu without answer\r\n",
                  start ? "started" : "stored", (esp_timer_get_time() - t0) / 1e6,
                  (unsigned long)link.transactions(), (unsigned long)link.lost());
    return EXIT_SUCCESS;
}

static int gocart(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "status") == 0)
        return gocart_status();
    if (argc == 3 && strcmp(argv[1], "send") == 0)
        return gocart_send(argv[2], true);
    if (argc == 4 && strcmp(argv[1], "send") == 0 && strcmp(argv[2], "-n") == 0)
        return gocart_send(argv[3], false);
    return usage();
}

namespace ESP32Console::Commands
{
    const ConsoleCommand getGOCartCommand()
    {
        return ConsoleCommand("gocart", &gocart, "Send a CRT file to the GOCart.64 cartridge");
    }
}

#endif // PIN_GOCART_CS
