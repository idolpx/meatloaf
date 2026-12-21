#ifndef PINMAP_BCD_S3_MEATLOAF_H
#define PINMAP_BCD_S3_MEATLOAF_H

// BCD-S3-Meatloaf (Beaupré Circuit Design) rev 2.0
// Hardware design files (KiCad, Gerbers, JLCPCB BOM/CPL), CC BY-NC-SA 4.0:
// https://github.com/Beaupre-Circuit-Design/BCD-S3-Meatloaf
// https://www.espressif.com/sites/default/files/documentation/esp32-s3-wroom-1_wroom-1u_datasheet_en.pdf
//
// Standalone IEC drive: two DIN-6 sockets with buffered, 5V-safe bus lines
// (74LVC3G17 Schmitt inputs, BSS138W N-MOSFET open-drain inverting outputs),
// 4-bit SDMMC microSD with card detect, BSS138W-shifted parallel cable
// (Dolphin DOS / SpeedDOS / WiC64), CH343P USB-UART console.
//
// GPIO35/36/37 are taken by the octal PSRAM of the N16R8 module.

#ifdef PINMAP_BCD_S3_MEATLOAF

// ESP32-S3-WROOM-1-N16R8
#define FLASH_SIZE              16
#define PSRAM_SIZE              8

/* SD Card (4-bit SDMMC) */
#define PIN_CARD_DETECT         GPIO_NUM_20 // low = card present, 10k pull-up on board
#define PIN_CARD_DETECT_FIX     GPIO_NUM_NC

#define SDMMC_HOST_WIDTH        4
#define PIN_SD_HOST_CLK         GPIO_NUM_10
#define PIN_SD_HOST_CMD         GPIO_NUM_11
#define PIN_SD_HOST_D0          GPIO_NUM_9
#define PIN_SD_HOST_D1          GPIO_NUM_3   // strapping pin (JTAG source, eFuse only): 10k pull-up is harmless
#define PIN_SD_HOST_D2          GPIO_NUM_13
#define PIN_SD_HOST_D3          GPIO_NUM_12
#define PIN_SD_HOST_WP          GPIO_NUM_NC

// SDSPI names are still referenced by the firmware updater (SDMMC not supported there yet)
#define PIN_SD_HOST_CS          GPIO_NUM_NC
#define PIN_SD_HOST_MISO        GPIO_NUM_NC
#define PIN_SD_HOST_MOSI        GPIO_NUM_NC
#define PIN_SD_HOST_SCK         GPIO_NUM_NC

/* UART (CH343P) */
#define PIN_UART0_RX            GPIO_NUM_44  // fnUART.cpp
#define PIN_UART0_TX            GPIO_NUM_43
#define PIN_UART1_RX            GPIO_NUM_NC
#define PIN_UART1_TX            GPIO_NUM_NC
#define PIN_UART2_RX            GPIO_NUM_NC
#define PIN_UART2_TX            GPIO_NUM_NC

/* Buttons */
#define PIN_BUTTON_A            GPIO_NUM_0   // BOOT button
#define PIN_BUTTON_B            GPIO_NUM_NC
#define PIN_BUTTON_C            GPIO_NUM_NC

/* LEDs (active low) */
#define PIN_LED_WIFI            GPIO_NUM_8   // led.cpp
#define PIN_LED_BUS             GPIO_NUM_19
#define PIN_LED_BT              GPIO_NUM_NC
#define PIN_LED_RGB             GPIO_NUM_NC  // no RGB LED on this board

/* Audio Output */
#define PIN_DAC1                GPIO_NUM_NC
#define PIN_I2S                 GPIO_NUM_NC

/* Parallel cable (C64 user port), direct GPIO through 11 BSS138W MOSFET level shifters */
#ifdef ENABLE_PARALLEL
#define PIN_PARALLEL_PC2        GPIO_NUM_47  // Handshake: C64 => ESP (BSS138W, 10k pull-ups on both sides)
#define PIN_PARALLEL_FLAG2      GPIO_NUM_21  // Handshake: ESP => C64 (BSS138W, 10k pull-ups on both sides)
#define PIN_PARALLEL_PA2        GPIO_NUM_14  // Direction: HIGH = C64 => ESP (BSS138W, 10k pull-ups on both sides)
#define PIN_PARALLEL_DATA0      GPIO_NUM_1
#define PIN_PARALLEL_DATA1      GPIO_NUM_2
#define PIN_PARALLEL_DATA2      GPIO_NUM_42
#define PIN_PARALLEL_DATA3      GPIO_NUM_41
#define PIN_PARALLEL_DATA4      GPIO_NUM_40
#define PIN_PARALLEL_DATA5      GPIO_NUM_39
#define PIN_PARALLEL_DATA6      GPIO_NUM_38
#define PIN_PARALLEL_DATA7      GPIO_NUM_48
#endif

/* Commodore IEC Pins */
// CLK & DATA in/out are split: inputs through 74LVC3G17, outputs through BSS138W N-MOSFETs
#define IEC_SPLIT_LINES

// Output drivers are open-drain INVERTERS (5 BSS138W N-MOSFETs): HIGH = pull line low
#define IEC_INVERTED_LINES

// ATN, SRQ and RESET are also buffered in/out. The ATN output lets Meatloaf act
// as bus controller (IECHost), e.g. "iec scan" to find real drives on the bus.
#define IEC_SPLIT_ATN
#define IEC_SPLIT_SRQ
#define IEC_SPLIT_RESET
#define IEC_HAS_RESET
                                                //  WIRING  DIN6
#define PIN_IEC_ATN_IN          GPIO_NUM_7      //  ATN     3
#define PIN_IEC_ATN_OUT         GPIO_NUM_18     //
#define PIN_IEC_ATN             PIN_IEC_ATN_IN
#define PIN_IEC_CLK_IN          GPIO_NUM_4      //  CLK     4
#define PIN_IEC_CLK_OUT         GPIO_NUM_17     //
#define PIN_IEC_DATA_IN         GPIO_NUM_6      //  DATA    5
#define PIN_IEC_DATA_OUT        GPIO_NUM_16     //
#define PIN_IEC_SRQ_IN          GPIO_NUM_15     //  SRQ     1
#define PIN_IEC_SRQ_OUT         GPIO_NUM_45     //
#define PIN_IEC_SRQ             PIN_IEC_SRQ_IN  //  (PIN_DEBUG default)
#define PIN_IEC_RESET_IN        GPIO_NUM_5      //  RESET   6
#define PIN_IEC_RESET_OUT       GPIO_NUM_46     //
#define PIN_IEC_RESET           PIN_IEC_RESET_IN
                                                //  GND     2

#endif // PINMAP_BCD_S3_MEATLOAF
#endif // PINMAP_BCD_S3_MEATLOAF_H
