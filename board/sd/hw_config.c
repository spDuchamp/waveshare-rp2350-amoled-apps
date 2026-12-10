// microSD wiring for the RP2350-Touch-AMOLED-1.8, for carlk3's
// no-OS-FatFS-SD-SDIO-SPI-RPi-Pico library (Apache-2.0).
#include "hw_config.h"

#include "board.h"

static spi_t s_spi = {
    .hw_inst = spi1,
    .sck_gpio = PIN_SD_SCK,
    .mosi_gpio = PIN_SD_MOSI,
    .miso_gpio = PIN_SD_MISO,
    .baud_rate = 25 * 1000 * 1000,
    .set_drive_strength = true,
    .mosi_gpio_drive_strength = GPIO_DRIVE_STRENGTH_4MA,
    .sck_gpio_drive_strength = GPIO_DRIVE_STRENGTH_8MA,
    .no_miso_gpio_pull_up = true,   // board has a 10k pull-up
};

static sd_spi_if_t s_spi_if = {
    .spi = &s_spi,
    .ss_gpio = PIN_SD_CS,
};

static sd_card_t s_card = {
    .type = SD_IF_SPI,
    .spi_if_p = &s_spi_if,
    .use_card_detect = false,   // CD pin is not wired to the RP2350
};

size_t sd_get_num(void) { return 1; }

sd_card_t *sd_get_by_num(size_t num) { return num == 0 ? &s_card : NULL; }

// Shorter timeouts than the library defaults (2 s x 3 retries per command), so
// a missing or unreadable card is reported in about a second instead of
// freezing the launcher for many seconds. A working card answers in milliseconds.
#include "sd_timeouts.h"
sd_timeouts_t sd_timeouts = {
    .sd_command = 250,
    .sd_command_retries = 1,
    .sd_lock = 2000,
    .sd_spi_read = 500,
    .sd_spi_write = 500,
    .sd_spi_write_read = 500,
    .spi_lock = 2000,
    .rp2040_sdio_command_R1 = 5,
    .rp2040_sdio_command_R2 = 2,
    .rp2040_sdio_command_R3 = 2,
    .rp2040_sdio_rx_poll = 1000,
    .rp2040_sdio_tx_poll = 5000,
    .sd_sdio_begin = 1000,
    .sd_sdio_stopTransmission = 200,
};
