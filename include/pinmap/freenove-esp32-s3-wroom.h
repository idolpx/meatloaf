// Meatloaf - A Commodore 64/128 multi-device emulator
// https://github.com/idolpx/meatloaf
// Copyright(C) 2024 James Johnston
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

#ifndef PINMAP_FREENOVE_ESP32S3_H
#define PINMAP_FREENOVE_ESP32S3_H

// https://github.com/Freenove/Freenove_ESP32_S3_WROOM_Board
// https://www.espressif.com/sites/default/files/documentation/esp32-s3-wroom-1_wroom-1u_datasheet_en.pdf

#ifdef PINMAP_FREENOVE_ESP32S3

// ESP32-S3-WROOM-1-N16R8
#define FLASH_SIZE              16
#define PSRAM_SIZE              8

/* SD Card */
#define PIN_CARD_DETECT         GPIO_NUM_NC
#define PIN_CARD_DETECT_FIX     GPIO_NUM_NC

#define PIN_SD_HOST_CS          GPIO_NUM_41
#define PIN_SD_HOST_MISO        GPIO_NUM_40  // SD_DATA (MISO/DAT0/DATA OUT)
#define PIN_SD_HOST_MOSI        GPIO_NUM_38  // SD_CMD (MOSI/CMD/DATA IN)
#define PIN_SD_HOST_SCK         GPIO_NUM_39  // SD_CLK (SCK/CLK)

/* UART */
#define PIN_UART0_RX            GPIO_NUM_44  // fnUART.cpp
#define PIN_UART0_TX            GPIO_NUM_43
#define PIN_UART1_RX            GPIO_NUM_NC
#define PIN_UART1_TX            GPIO_NUM_NC
#define PIN_UART2_RX            GPIO_NUM_NC
#define PIN_UART2_TX            GPIO_NUM_NC

/* Buttons */
#define PIN_BUTTON_A            GPIO_NUM_0
#define PIN_BUTTON_B            GPIO_NUM_NC
#define PIN_BUTTON_C            GPIO_NUM_NC

/* LEDs */
#define PIN_LED_WIFI            GPIO_NUM_2  // led.cpp
#define PIN_LED_BUS             GPIO_NUM_NC
#define PIN_LED_BT              GPIO_NUM_NC
#define PIN_LED_RGB             GPIO_NUM_48

/* Audio Output */
#define PIN_DAC1                GPIO_NUM_NC
#define PIN_I2S                 GPIO_NUM_NC

/* PS/2 Keyboard Output */
#define PIN_KB_CLK              GPIO_NUM_15
#define PIN_KB_DATA             GPIO_NUM_16

/* I2C GPIO Expander */
#ifdef PARALLEL_BUS
#define PIN_GPIOX_SCL           GPIO_NUM_5
#define PIN_GPIOX_SDA           GPIO_NUM_6
#define PIN_GPIOX_INT           GPIO_NUM_42
#define GPIOX_ADDRESS           0x20  // PCF8575
//#define GPIOX_ADDRESS           0x24  // PCA9673
#define GPIOX_SPEED             400   // PCF8575 - 400Khz
//#define GPIOX_SPEED             1000  // PCA9673 - 1000Khz / 1Mhz
#endif

/* Ethernet W5500 */
// https://www.pusr.com/download/ES1/USR-ES1-EN%20V1.3.pdf
// https://mischianti.org/integrating-w5500-with-esp32-using-core-3-native-ethernet-protocol-support-with-ssl-and-other-features/
// SPI3, not SPI2: the SD card holds SPI2 (SDSPI_DEFAULT_HOST) on its own pins
// 41/40/38/39, and a bus binds its pins at initialize() time, so two devices on
// different pins cannot share one host.  SPI3 is free because the RGB strip now
// drives WS2812 over RMT instead of SPI.
#define ETHERNET_SPI_HOST       SPI3_HOST
#define ETHERNET_SPI_CLOCK_MHZ  40
#define PIN_ETHERNET_CS         GPIO_NUM_10
#define PIN_ETHERNET_MISO       GPIO_NUM_13
#define PIN_ETHERNET_MOSI       GPIO_NUM_11
#define PIN_ETHERNET_SCK        GPIO_NUM_12
#define PIN_ETHERNET_INT        GPIO_NUM_9
#define PIN_ETHERNET_RESET      GPIO_NUM_NC

/* GOCart.64 cartridge (SPI, see lib/hardware/GOCartLink.h) */
// Not with ENABLE_ETHERNET (same SPI host) or PARALLEL_BUS (GPIO 42)
#if !defined(ENABLE_ETHERNET) && !defined(PARALLEL_BUS)
#define GOCART_SPI_HOST         SPI3_HOST
#define GOCART_SPI_CLOCK_MHZ    16
#define PIN_GOCART_SCK          GPIO_NUM_21
#define PIN_GOCART_MOSI         GPIO_NUM_47  // cartridge RX
#define PIN_GOCART_MISO         GPIO_NUM_1   // cartridge TX
#define PIN_GOCART_CS           GPIO_NUM_42
#endif

/* Commodore IEC Pins */
// CLK & DATA lines in/out are split between two pins
//#define IEC_SPLIT_LINES

// Line values are inverted (7406 Hex Inverter Buffer)
//#define IEC_INVERTED_LINES

// Reset line is available
#define IEC_HAS_RESET
                                                //    WIRING
//                              ESP32 S3        //  C64    DIN6
#define PIN_IEC_ATN             GPIO_NUM_4      //  ATN    3
#define PIN_IEC_CLK_IN          GPIO_NUM_5      //  CLK    4
#define PIN_IEC_CLK_OUT         GPIO_NUM_5      //
#define PIN_IEC_DATA_IN         GPIO_NUM_6      //  DATA   5
#define PIN_IEC_DATA_OUT        GPIO_NUM_6      //
#define PIN_IEC_SRQ             GPIO_NUM_7      //  SRQ    1
#define PIN_IEC_RESET           GPIO_NUM_8      //  RESET  6
//                            SIDE OF SD SLOT   //  GND    2

/* Modem/Parallel Switch */
/* Unused with Nugget    */
#define PIN_MODEM_ENABLE        GPIO_NUM_17 // High = Modem enabled
#define PIN_MODEM_UP9600        GPIO_NUM_18 // High = UP9600 enabled

#endif // PINMAP_FREENOVE_ESP32S3
#endif // PINMAP_FREENOVE_ESP32S3_H
