#include "qmi8658.h"

#include "board.h"
#include "i2c_bus.h"
#include "pico/stdlib.h"

#define Q I2C_ADDR_QMI8658
#define REG_WHO_AM_I 0x00
#define REG_CTRL1    0x02
#define REG_CTRL2    0x03
#define REG_CTRL5    0x06
#define REG_CTRL7    0x08
#define REG_AX_L     0x35
#define REG_RESET    0x60

bool qmi8658_init(void) {
    if (i2c_bus_read_reg(Q, REG_WHO_AM_I) != 0x05) return false;
    i2c_bus_write_reg(Q, REG_RESET, 0xB0);   // soft reset
    sleep_ms(20);
    i2c_bus_write_reg(Q, REG_CTRL1, 0x40);   // register auto-increment, little-endian
    i2c_bus_write_reg(Q, REG_CTRL2, 0x06);   // accel +-2 g, 125 Hz
    i2c_bus_write_reg(Q, REG_CTRL5, 0x03);   // accel low-pass filter on
    i2c_bus_write_reg(Q, REG_CTRL7, 0x01);   // accel enabled, gyro off
    sleep_ms(30);
    return true;
}

bool qmi8658_read_accel(float *ax, float *ay, float *az) {
    uint8_t b[6];
    if (!i2c_bus_read_regs(Q, REG_AX_L, b, 6)) return false;
    *ax = (int16_t)(b[0] | (b[1] << 8)) / 16384.0f;
    *ay = (int16_t)(b[2] | (b[3] << 8)) / 16384.0f;
    *az = (int16_t)(b[4] | (b[5] << 8)) / 16384.0f;
    return true;
}

void qmi8658_power_down(void) {
    if (i2c_bus_read_reg(Q, REG_WHO_AM_I) == 0x05) i2c_bus_write_reg(Q, REG_CTRL7, 0x00);
}
