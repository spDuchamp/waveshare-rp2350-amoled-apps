#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void i2c_bus_init(void);
bool i2c_bus_probe(uint8_t addr);
bool i2c_bus_write_reg(uint8_t addr, uint8_t reg, uint8_t val);
bool i2c_bus_write_regs(uint8_t addr, uint8_t reg, const uint8_t *buf, size_t len);
bool i2c_bus_read_regs(uint8_t addr, uint8_t reg, uint8_t *buf, size_t len);
int  i2c_bus_read_reg(uint8_t addr, uint8_t reg);   // -1 on error
