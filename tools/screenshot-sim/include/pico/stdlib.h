#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include "hardware/gpio.h"
typedef uint64_t absolute_time_t;
uint64_t time_us_64(void);
static inline uint32_t time_us_32(void) { return (uint32_t)time_us_64(); }
void sleep_ms(uint32_t ms);
void sleep_us(uint64_t us);
static inline absolute_time_t get_absolute_time(void) { return time_us_64(); }
static inline absolute_time_t make_timeout_time_ms(uint32_t ms) { return time_us_64() + (uint64_t)ms * 1000; }
static inline absolute_time_t make_timeout_time_us(uint64_t us) { return time_us_64() + us; }
static inline bool time_reached(absolute_time_t t) { return time_us_64() >= t; }
static inline int64_t absolute_time_diff_us(absolute_time_t a, absolute_time_t b) { return (int64_t)(b - a); }
static inline uint32_t to_ms_since_boot(absolute_time_t t) { return (uint32_t)(t / 1000); }
static inline bool stdio_init_all(void) { return true; }
static inline void stdio_flush(void) {}
int getchar_timeout_us(uint32_t us);
#define PICO_ERROR_TIMEOUT (-1)
static inline void tight_loop_contents(void) { sleep_us(10); }
static inline void busy_wait_us(uint64_t us) { sleep_us(us); }
static inline void busy_wait_ms(uint32_t ms) { sleep_ms(ms); }
#define __not_in_flash_func(f) f
#define __no_inline_not_in_flash_func(f) f
#define nil_time ((absolute_time_t)0)
#define at_the_end_of_time ((absolute_time_t)~0ull)
static inline bool is_nil_time(absolute_time_t t) { return t == 0; }
