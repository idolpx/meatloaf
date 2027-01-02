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

#ifndef LED_STRIP_H
#define LED_STRIP_H

#include "driver/gpio.h"
#include <atomic>
#include <stdio.h>
#include <string.h>
#include <vector>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "display.h"

#include "../../include/global_defines.h"
#include "../../include/pinmap.h"
#include "../../include/debug.h"

typedef struct {
    union {
        struct {
            union {
                uint8_t r;
                uint8_t red;
            };

            union {
                uint8_t g;
                uint8_t green;
            };

            union {
                uint8_t b;
                uint8_t blue;
            };
        };

        uint8_t raw[3];
        uint32_t num;
    };
} LEDColor;


typedef enum {
    WS2812B = 0,
    WS2815,
} led_strip_model_t;



//static QueueHandle_t display_evt_queue = NULL;
    
class DisplayLEDs : public Display
{


private:

    //BaseType_t m_task_handle;
    uint8_t m_statusCode = 0;
    uint8_t m_progress = 100;
    bool m_activity = false;
    // Guards the pixel buffers against a concurrent resize(); the RMT
    // transport is synchronous so it needs no bus lock of its own.
    SemaphoreHandle_t strip_mutex = nullptr;
    std::atomic<int> m_pending_count = -1;
    esp_err_t init(int pin, led_strip_model_t model, int num_of_leds);
    bool resize(int num_of_leds);

    // Array of segements that contain index and length
    std::vector<std::pair<uint8_t, uint8_t>> segments;
    std::vector<uint8_t> pixel_brightness;

    // Use properties to change state and let the task call these functions
    void show_progress();
    void show_activity();
    void blink();
    void rotate();
    void fill_all(LEDColor color);

    void meatloaf();

public:

    enum Mode {
        MODE_CLEAR   = -2,
        MODE_STATUS  = -1,
        MODE_IDLE    = 0,
        MODE_SEND    = 1,
        MODE_RECEIVE = 2,
        MODE_CUSTOM  = 3
    };

    Mode mode = MODE_IDLE;
    uint16_t speed = 300;
    uint8_t direction = 1;  // 0 = left (SEND), 1 = right (RECEIVE)
    uint8_t brightness = 100;
    uint8_t segment = 0;    // Segment 0 is the first 5 LEDs

    DisplayLEDs();

    void start(void) override;
    void service();
    esp_err_t update();

    // Persist current live settings (enabled/count/brightness) into
    // mlConfig's devices.led_strip section; caller invokes mlConfig.save().
    void persistConfig() override;
    // Apply devices.led_strip settings from mlConfig to the live strip.
    // Returns true if a led_strip section was found and applied.
    bool reloadConfig() override;

    void idle(void) override;
    void activity(void) override;
    void progress(uint8_t percent) override;
    void status(uint8_t code) override;
    void send(void) override { mode = MODE_SEND; direction = 0; };
    void receive(void) override { mode = MODE_RECEIVE; direction = 1; };

    void set_speed(uint16_t frame_ms) override { speed = frame_ms; }

    // Applied by the display task on its next pass
    void set_count(uint8_t count) override { m_pending_count = count; }

    void set_pixel(uint16_t index, LEDColor color);
    void set_pixel(uint16_t index, uint8_t r, uint8_t g, uint8_t b) override;
    void set_pixels(uint16_t index, LEDColor *colors, uint16_t count);
    void set_brightness(uint8_t value) override;
    void set_pixel_brightness(uint16_t index, uint8_t value) override;
    void set_all_pixel_brightness(uint8_t value) override;

    // Returns segment index
    uint8_t add_segment(uint8_t index, uint8_t length) { 
        segments.push_back(std::make_pair(index, length)); 
        return segments.size() - 1;
    }
    void clear_segments() { segments.clear(); }
    void set_segment(uint16_t index, LEDColor color);
};

#endif // LED_STRIP_H