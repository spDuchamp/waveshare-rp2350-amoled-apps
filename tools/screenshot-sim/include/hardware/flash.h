#pragma once
#include <stdint.h>
#include <stddef.h>
#define FLASH_SECTOR_SIZE 4096u
#define FLASH_PAGE_SIZE 256u
#define XIP_BASE 0x10000000u
extern uint8_t sim_flash[];
static inline void flash_range_erase(uint32_t off, size_t n) { (void)off; (void)n; }
static inline void flash_range_program(uint32_t off, const uint8_t *d, size_t n) { (void)off; (void)d; (void)n; }
