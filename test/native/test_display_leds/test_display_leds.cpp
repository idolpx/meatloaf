// The LED animations of lib/display/led_strip.cpp, drawn on a stand-in for the
// LED strip driver that keeps the frame it was last given.

#include <unity.h>

#include <array>
#include <cstdlib>
#include <vector>

// What a board's settings define
#define ENABLE_DISPLAY
#define PIN_LED_RGB 4
#define RGB_LED_COUNT 5
#define portTICK_PERIOD_MS 1
#include "../../../lib/display/led_strip.cpp"

MeatloafConfig mlConfig;
void util_debug_printf(const char *, ...) {}

static std::vector<std::array<uint32_t, 3>> frame;

struct led_strip_t {};
static led_strip_t strip;

esp_err_t led_strip_new_rmt_device(const led_strip_config_t *config, const led_strip_rmt_config_t *,
                                   led_strip_handle_t *handle)
{
    frame.assign(config->max_leds, {});
    *handle = &strip;
    return ESP_OK;
}

esp_err_t led_strip_del(led_strip_handle_t) { return ESP_OK; }
esp_err_t led_strip_refresh(led_strip_handle_t) { return ESP_OK; }

esp_err_t led_strip_set_pixel(led_strip_handle_t, uint32_t index, uint32_t red, uint32_t green,
                              uint32_t blue)
{
    frame.at(index) = {red, green, blue};
    return ESP_OK;
}

void setUp() {}
void tearDown() {}

// Draws the next frame and returns the position of the only lit LED, or -1
static int only_lit_led(DisplayLEDs &leds)
{
    leds.service();
    int lit = -1;
    for (size_t idx = 0; idx < frame.size(); idx++)
    {
        if (frame[idx] == std::array<uint32_t, 3>{})
            continue;
        if (lit != -1)
            return -1;
        lit = static_cast<int>(idx);
    }
    return lit;
}

// Wherever the light was when the activity ended, it goes on from there one LED
// at a time when the next one starts.
static void test_running_light_never_jumps()
{
    DisplayLEDs leds;
    leds.start();
    leds.activity();
    int previous = only_lit_led(leds);

    for (int frames = 1; frames <= RGB_LED_COUNT; frames++)
    {
        for (int round = 0; round < 2 * RGB_LED_COUNT; round++)
        {
            leds.idle();
            leds.activity();
            for (int step = 0; step < frames; step++)
            {
                int lit = only_lit_led(leds);
                TEST_ASSERT_NOT_EQUAL(-1, lit);
                TEST_ASSERT_EQUAL_MESSAGE(1, std::abs(lit - previous), "the light jumped");
                previous = lit;
            }
        }
    }
}

static void test_running_light_with_one_led()
{
    DisplayLEDs leds;
    leds.start();
    leds.set_count(1);
    leds.activity();
    for (int step = 0; step < 4; step++)
        TEST_ASSERT_EQUAL(0, only_lit_led(leds));
}

int main()
{
    UNITY_BEGIN();
    RUN_TEST(test_running_light_never_jumps);
    RUN_TEST(test_running_light_with_one_led);
    return UNITY_END();
}
