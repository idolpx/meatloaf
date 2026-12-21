// Meatloaf File Flasher (MLFF)
// https://github.com/idolpx/mlff
// Copyright(C) 2025 James Johnston
//
// MLFF is free software : you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// MLFF is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with MLFF. If not, see <http://www.gnu.org/licenses/>.
#ifndef MLFF_H
#define MLFF_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdbool.h>
#include "esp_err.h"

#define BUFFER_SIZE 4096
#define SD_MOUNT_POINT "/sd"
#define FIRMWARE_PATH "/sd/.bin"
#define PROGRESS_INTERVAL 10 // Log progress every 10%
#define MAX_PATH_LEN 1024
#define MAX_NAME_LEN 32
#define NVS_NAMESPACE "system"
#define NVS_UPDATE_KEY "update"

typedef struct {
    uint8_t gpio_miso;
    uint8_t gpio_mosi;
    uint8_t gpio_sck;
    uint8_t gpio_cs; // 0 selects 1-bit SDMMC mode
} sdcard_pins_t;

// Host app use. The SD card must already be mounted at SD_MOUNT_POINT.
// Stores the pins and update flag in NVS, updates all partitions except main,
// and restarts.
void mlff_update(uint8_t sd_cs, uint8_t sd_miso, uint8_t sd_mosi, uint8_t sd_sck);

// Update app use. Mounts the SD card with the pins in NVS, updates all
// partitions except update, clears the NVS update flag, and restarts.
void mlff_update_main(void);

#ifdef __cplusplus
}
#endif

#endif // MLFF_H
