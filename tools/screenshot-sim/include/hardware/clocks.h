#pragma once
#include <stdint.h>
#include <stdbool.h>
static inline uint32_t clock_get_hz(int c) { (void)c; return 150000000; }
static inline bool set_sys_clock_khz(uint32_t k, bool r) { (void)k; (void)r; return true; }
#define clk_sys 0
#define SYS_CLK_KHZ 150000
#define USB_CLK_KHZ 48000
