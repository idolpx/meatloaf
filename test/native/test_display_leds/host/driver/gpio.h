// Host stub: led_strip.cpp gets ESP-IDF's error codes through it, as from the real one.
#pragma once
#include "esp_err.h"
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_TIMEOUT 0x107
inline const char *esp_err_to_name(esp_err_t) { return "error"; }
