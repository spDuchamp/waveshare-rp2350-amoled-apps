#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "board.h"

// Resets the touch controller and returns which one answered:
// FT3168 -> BOARD_REV_V1, CST820 -> BOARD_REV_V2, none -> BOARD_REV_UNKNOWN.
board_rev_t touch_init(void);

// Polls the controller. Returns true while a finger is down and fills x/y in
// display coordinates.
bool touch_read(int *x, int *y);
// Lowest-power mode for sleep; call touch_init() to wake it.
void touch_sleep(void);
