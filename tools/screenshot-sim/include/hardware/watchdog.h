#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "hardware/structs/watchdog.h"
void watchdog_reboot(uint32_t pc, uint32_t sp, uint32_t delay_ms);
static inline void watchdog_enable(uint32_t ms, bool p) { (void)ms; (void)p; }
static inline void watchdog_update(void) {}
static inline bool watchdog_caused_reboot(void) { return false; }
