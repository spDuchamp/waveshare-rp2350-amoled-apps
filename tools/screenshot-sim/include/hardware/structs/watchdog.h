#pragma once
#include <stdint.h>
typedef struct { volatile uint32_t scratch[8]; volatile uint32_t reason; } sim_watchdog_hw_t;
extern sim_watchdog_hw_t sim_watchdog;
#define watchdog_hw (&sim_watchdog)
