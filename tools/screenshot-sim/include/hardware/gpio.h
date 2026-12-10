#pragma once
#include <stdbool.h>
#define GPIO_IN 0
#define GPIO_OUT 1
static inline void gpio_init(int p) { (void)p; }
static inline void gpio_pull_up(int p) { (void)p; }
static inline void gpio_set_dir(int p, int d) { (void)p; (void)d; }
static inline bool gpio_get(int p) { (void)p; return true; }
static inline void gpio_put(int p, bool v) { (void)p; (void)v; }
