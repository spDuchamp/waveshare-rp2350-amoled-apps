// Board support for the Waveshare RP2350-Touch-AMOLED-1.8.
//
// Pin numbers come from Waveshare's schematic (hardware/schematic in
// github.com/waveshareteam/RP2350-Touch-AMOLED-1.8) and their C examples.
#pragma once

#include <stdbool.h>
#include <stdint.h>

// ---- AMOLED (QSPI, driven by PIO0) -----------------------------------------
#define PIN_LCD_CS      9
#define PIN_LCD_SCLK    10
#define PIN_LCD_D0      11   // D0..D3 must be consecutive: 11,12,13,14
#define PIN_LCD_RST     15
#define PIN_LCD_TE      16
#define PIN_LCD_PWR_EN  17   // DSI_PWR_EN: panel power switch

#define LCD_WIDTH       368
#define LCD_HEIGHT      448

// ---- Shared I2C bus (i2c1) ---------------------------------------------------
// Touch, AXP2101 PMU, PCF85063A RTC, QMI8658 IMU and ES8311 codec all share it.
#define PIN_I2C_SDA     6
#define PIN_I2C_SCL     7
#define I2C_BAUD        400000

#define I2C_ADDR_FT3168   0x38   // touch, board V1
#define I2C_ADDR_CST820   0x15   // touch, board V2
#define I2C_ADDR_AXP2101  0x34
#define I2C_ADDR_PCF85063 0x51
#define I2C_ADDR_QMI8658  0x6B

#define PIN_TP_INT      4
#define PIN_TP_RST      5
#define PIN_AXP_IRQ     2    // open drain, pulled up
#define PIN_RTC_INT     3
#define PIN_IMU_INT1    8

// Power key. The key drives the AXP2101 PWRON pin directly; a MOSFET mirrors
// it onto GPIO18 (SYS_OUT), which reads HIGH while the key is held down.
#define PIN_PWR_KEY     18

// ---- microSD (SPI1) ----------------------------------------------------------
#define PIN_SD_SCK      26
#define PIN_SD_MOSI     27
#define PIN_SD_MISO     28   // per schematic. Waveshare's MicroPython SD demo uses 24;
                             // if the card never mounts, try 24 here.
#define PIN_SD_CS       25

// Board revision: V1 = SH8601 panel + FT3168 touch, V2 = CO5300 panel + CST820 touch.
typedef enum { BOARD_REV_UNKNOWN = 0, BOARD_REV_V1 = 1, BOARD_REV_V2 = 2 } board_rev_t;

// Force a revision at build time with -DBOARD_FORCE_REV=1 or 2 (0 = auto-detect).
#ifndef BOARD_FORCE_REV
#define BOARD_FORCE_REV 0
#endif

// Brings up I2C, PMU, RTC, touch and the display. Returns the detected revision.
board_rev_t board_init(void);
board_rev_t board_rev(void);
// Feeds the watchdog started by board_init() (8 s). Only needed in a long job
// that neither draws nor reads touch or keys.
void board_feed_watchdog(void);
// True if the last reset came from the watchdog (something froze).
bool board_restarted_after_freeze(void);

// True while the power key is held down.
bool board_pwr_key_down(void);
