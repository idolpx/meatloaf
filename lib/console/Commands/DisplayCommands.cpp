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

#include "DisplayCommands.h"

#ifdef ENABLE_DISPLAY

#include "display.h"
#include "lcd.h"
#include "string_utils.h"
#include "meatloaf.h"
#include "mlConfig.h"
#include "../Helpers/PWDHelpers.h"

static int led(Display &display, int argc, char **argv)
{
    if (argc < 2) {
        Serial.printf("led {idle|send|receive|activity|count {0-255}|progress {0-100}|status {1-255}|speed {0-255}|pixel {index} {r} {g} {b}|brightness {*|index} {0-255}}\r\n");
        return EXIT_FAILURE;
    }

    if (mstr::startsWith(argv[1], "idle"))
    {
        display.idle();
    }
    else if (mstr::startsWith(argv[1], "send"))
    {
        display.send();
    }
    else if (mstr::startsWith(argv[1], "receive"))
    {
        display.receive();
    }
    else if (mstr::startsWith(argv[1], "activity"))
    {
        display.activity();
    }
    else if (mstr::startsWith(argv[1], "count"))
    {
        if (argc == 3 && mstr::isNumeric(argv[2]))
        {
            int count = atoi(argv[2]);
            if (count < 0 || count > 255)
            {
                Serial.printf("led count {0-255}\r\n");
                return EXIT_FAILURE;
            }
            display.set_count(static_cast<uint8_t>(count));
            display.persistConfig();
            mlConfig.save();
        }
        else
        {
            Serial.printf("led count {0-255}\r\n");
            return EXIT_FAILURE;
        }
    }
    else if (mstr::startsWith(argv[1], "progress"))
    {
        if (argc == 3)
            display.progress(atoi(argv[2]));
        else
            display.idle();
    }
    else if (mstr::startsWith(argv[1], "status"))
    {
        if (argc == 3)
            display.status(atoi(argv[2]));
        else
            display.idle();
    }
    else if (mstr::startsWith(argv[1], "speed"))
    {
        if (argc == 3)
            display.set_speed(atoi(argv[2]));
        else
            display.idle();
    }
    else if (mstr::startsWith(argv[1], "pixel"))
    {
        if (argc == 6)
            display.set_pixel(atoi(argv[2]), atoi(argv[3]), atoi(argv[4]), atoi(argv[5]));
        else
            display.idle();
    }
    else if (mstr::startsWith(argv[1], "brightness"))
    {
        if (argc == 3)
        {
            uint8_t brightness = static_cast<uint8_t>(atoi(argv[2]));
            display.set_brightness(brightness);
            display.persistConfig();
            mlConfig.save();
        }
        else if (argc == 4)
        {
            uint8_t brightness = static_cast<uint8_t>(atoi(argv[3]));
            if (strcmp(argv[2], "*") == 0)
                display.set_all_pixel_brightness(brightness);
            else
                display.set_pixel_brightness(static_cast<uint16_t>(atoi(argv[2])), brightness);
        }
        else
        {
            Serial.printf("led brightness [*|index] {0-255}\r\n");
            return EXIT_FAILURE;
        }
    }
    else
    {
        return EXIT_FAILURE;
    }

    return EXIT_SUCCESS;
}

static int show(int argc, char **argv)
{
    if (argc != 2)
    {
        Serial.printf("show {filename}\r\n");
        return EXIT_FAILURE;
    }

    std::unique_ptr<MFile> f(ESP32Console::resolveConsolePath(argv[1]));
    if (f == nullptr || !f->exists())
    {
        Serial.printf("show: file not found: %s\r\n", argv[1]);
        return EXIT_FAILURE;
    }

    std::string path = f->url;
    Debug_printv("path[%s]", path.c_str());
    // strip scheme prefix for local flash/sd paths (e.g. "/flash/..." or "/sd/...")
    // hagl expects a native filesystem path
    LCD.show_image(path);

    return EXIT_SUCCESS;
}

namespace ESP32Console::Commands
{
    const ConsoleCommandD getLEDCommand(Display &display)
    {
        return ConsoleCommandD(
            "led", [&display](int argc, char **argv) { return led(display, argc, argv); },
            "Change LED display settings");
    }

    const ConsoleCommand getShowCommand()
    {
        return ConsoleCommand("show", &show, "Display a PNG or JPG image on the LCD");
    }
}

#endif
