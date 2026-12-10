#include "i2c_bus.h"

#include <string.h>

#include "board.h"
#include "hardware/gpio.h"
#include "hardware/i2c.h"

#define I2C_INST i2c1
#define I2C_TIMEOUT_US 5000

void i2c_bus_init(void) {
    i2c_init(I2C_INST, I2C_BAUD);
    gpio_set_function(PIN_I2C_SDA, GPIO_FUNC_I2C);
    gpio_set_function(PIN_I2C_SCL, GPIO_FUNC_I2C);
    gpio_pull_up(PIN_I2C_SDA);
    gpio_pull_up(PIN_I2C_SCL);
}

bool i2c_bus_probe(uint8_t addr) {
    uint8_t dummy;
    return i2c_read_timeout_us(I2C_INST, addr, &dummy, 1, false, I2C_TIMEOUT_US) == 1;
}

bool i2c_bus_write_reg(uint8_t addr, uint8_t reg, uint8_t val) {
    uint8_t b[2] = {reg, val};
    return i2c_write_timeout_us(I2C_INST, addr, b, 2, false, I2C_TIMEOUT_US) == 2;
}

bool i2c_bus_write_regs(uint8_t addr, uint8_t reg, const uint8_t *buf, size_t len) {
    uint8_t b[17];
    if (len > 16) return false;
    b[0] = reg;
    memcpy(b + 1, buf, len);
    return i2c_write_timeout_us(I2C_INST, addr, b, len + 1, false, I2C_TIMEOUT_US) == (int)(len + 1);
}

bool i2c_bus_read_regs(uint8_t addr, uint8_t reg, uint8_t *buf, size_t len) {
    if (i2c_write_timeout_us(I2C_INST, addr, &reg, 1, true, I2C_TIMEOUT_US) != 1) return false;
    return i2c_read_timeout_us(I2C_INST, addr, buf, len, false, I2C_TIMEOUT_US * 4) == (int)len;
}

int i2c_bus_read_reg(uint8_t addr, uint8_t reg) {
    uint8_t v;
    return i2c_bus_read_regs(addr, reg, &v, 1) ? v : -1;
}
