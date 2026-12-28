// Meatloaf - A Commodore 64/128 multi-device emulator
// https://github.com/idolpx/meatloaf
// Copyright(C) 2022 James Johnston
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

#ifndef PINMAP_WROOM32_H
#define PINMAP_WROOM32_H

// https://www.espressif.com/sites/default/files/documentation/esp32-wroom-32_datasheet_en.pdf

#ifdef PINMAP_WROOM32

// ESP32-WROOM-32
#define FLASH_SIZE              4
//#define PSRAM_SIZE              8

/* SD Card */
#define PIN_CARD_DETECT         GPIO_NUM_NC
#define PIN_CARD_DETECT_FIX     GPIO_NUM_NC

#define PIN_SD_HOST_CS          GPIO_NUM_4
#define PIN_SD_HOST_MISO        GPIO_NUM_19
#define PIN_SD_HOST_MOSI        GPIO_NUM_23
#define PIN_SD_HOST_SCK         GPIO_NUM_18

/* UART */
#define PIN_UART0_RX            GPIO_NUM_3
#define PIN_UART0_TX            GPIO_NUM_1
#define PIN_UART1_RX            GPIO_NUM_9
#define PIN_UART1_TX            GPIO_NUM_10
#define PIN_UART2_RX            GPIO_NUM_NC
#define PIN_UART2_TX            GPIO_NUM_NC

/* Buttons */
#define PIN_BUTTON_A            GPIO_NUM_0
#define PIN_BUTTON_B            GPIO_NUM_NC
#define PIN_BUTTON_C            GPIO_NUM_14

/* LEDs */
#define PIN_LED_WIFI            GPIO_NUM_2
#define PIN_LED_BT              GPIO_NUM_NC
#define PIN_LED_BUS             GPIO_NUM_5
#define PIN_LED_RGB             GPIO_NUM_13

/* Audio Output */
#define PIN_DAC1                GPIO_NUM_25 // samlib.h

/* Parallel cable */
#define PIN_XRA1405_CS          GPIO_NUM_21
#define PIN_PARALLEL_PC2        GPIO_NUM_27
#define PIN_PARALLEL_FLAG2      GPIO_NUM_22

/* Commodore IEC Pins */
// CLK & DATA lines in/out are split between two pins
//#define IEC_SPLIT_LINES

// Line values are inverted (7406 Hex Inverter Buffer)
//#define IEC_INVERTED_LINES

// Reset line is available
#define IEC_HAS_RESET

#define PIN_IEC_ATN             GPIO_NUM_32
#define PIN_IEC_CLK_IN          GPIO_NUM_33
#define PIN_IEC_CLK_OUT         GPIO_NUM_33
#define PIN_IEC_DATA_IN         GPIO_NUM_25
#define PIN_IEC_DATA_OUT        GPIO_NUM_25
#define PIN_IEC_SRQ             GPIO_NUM_26
#define PIN_IEC_RESET           GPIO_NUM_34
// GND - Be sure to connect GND of the IEC cable to GND on the ESP module


/* Modem/Parallel Switch */
#define PIN_MODEM_ENABLE        GPIO_NUM_12  // High = Modem enabled
#define PIN_MODEM_UP9600        GPIO_NUM_15 // High = UP9600 enabled


/* Cassette */
#define PIN_CASS_MOTOR          GPIO_NUM_39         // VN Cassette Motor is active if high
#define PIN_CASS_SENSE          PIN_IEC_CLK_IN      // key has been pressed if low
#define PIN_CASS_WRITE          PIN_IEC_DATA_IN     // DATA IN from 64
#define PIN_CASS_READ           PIN_IEC_SRQ         // DATA OUT to 64


#endif // PINMAP_WROOM32
#endif // PINMAP_WROOM32_H