#pragma once
#include <stdint.h>
uint32_t get_rand_32(void);
static inline uint64_t get_rand_64(void) { return ((uint64_t)get_rand_32() << 32) | get_rand_32(); }
