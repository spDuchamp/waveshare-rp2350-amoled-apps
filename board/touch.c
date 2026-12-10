// FT3168 (board V1) and CST820 (board V2) touch drivers, register usage taken
// from Waveshare's examples (Apache-2.0).
#include "touch.h"

#include "hardware/gpio.h"
#include "i2c_bus.h"
#include "pico/stdlib.h"

static board_rev_t s_chip = BOARD_REV_UNKNOWN;

static void reset_pulse(void) {
    gpio_init(PIN_TP_RST);
    gpio_set_dir(PIN_TP_RST, GPIO_OUT);
    gpio_put(PIN_TP_RST, 1);
    sleep_ms(20);
    gpio_put(PIN_TP_RST, 0);
    sleep_ms(20);
    gpio_put(PIN_TP_RST, 1);
    sleep_ms(80);
}

board_rev_t touch_init(void) {
    gpio_init(PIN_TP_INT);
    gpio_set_dir(PIN_TP_INT, GPIO_IN);
    gpio_pull_up(PIN_TP_INT);
    reset_pulse();

    if (i2c_bus_probe(I2C_ADDR_FT3168)) {
        s_chip = BOARD_REV_V1;
        i2c_bus_write_reg(I2C_ADDR_FT3168, 0xA5, 0x01);   // power mode: monitor/active
    } else if (i2c_bus_probe(I2C_ADDR_CST820)) {
        s_chip = BOARD_REV_V2;
        i2c_bus_write_reg(I2C_ADDR_CST820, 0x15, 0x01);   // data start
        sleep_ms(100);
        i2c_bus_write_reg(I2C_ADDR_CST820, 0xFE, 0xFF);   // disable auto sleep
        i2c_bus_write_reg(I2C_ADDR_CST820, 0x00, 0x00);   // work mode normal
        i2c_bus_write_reg(I2C_ADDR_CST820, 0xFA, 0x60);   // report points
    } else {
        s_chip = BOARD_REV_UNKNOWN;
    }
    return s_chip;
}

bool touch_read(int *x, int *y) {
    board_feed_watchdog();
    uint8_t b[6];
    int px, py;
    if (s_chip == BOARD_REV_V1) {
        if (!i2c_bus_read_regs(I2C_ADDR_FT3168, 0x02, b, 5)) return false;
        if ((b[0] & 0x0F) == 0) return false;
        px = ((b[1] & 0x0F) << 8) | b[2];
        py = ((b[3] & 0x0F) << 8) | b[4];
    } else if (s_chip == BOARD_REV_V2) {
        if (!i2c_bus_read_regs(I2C_ADDR_CST820, 0x01, b, 6)) return false;
        if ((b[1] & 0x0F) == 0) return false;
        px = ((b[2] & 0x0F) << 8) | b[3];
        py = ((b[4] & 0x0F) << 8) | b[5];
    } else {
        return false;
    }
    if (px >= LCD_WIDTH) px = LCD_WIDTH - 1;
    if (py >= LCD_HEIGHT) py = LCD_HEIGHT - 1;
    *x = px;
    *y = py;
    return true;
}

// Puts the touch chip in its lowest-power mode. touch_init() wakes it (reset).
void touch_sleep(void) {
    if (s_chip == BOARD_REV_V1) i2c_bus_write_reg(I2C_ADDR_FT3168, 0xA5, 0x03);        // hibernate
    else if (s_chip == BOARD_REV_V2) i2c_bus_write_reg(I2C_ADDR_CST820, 0xE5, 0x03);   // deep sleep
}
