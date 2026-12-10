// Include this in apps launched from the SD card.
#pragma once

#include "hardware/watchdog.h"

// Reboots the board. The launcher always runs after a reset, so this returns
// to the app list. Call it e.g. when the power key is pressed briefly.
static inline void return_to_launcher(void) {
    watchdog_hw->scratch[0] = 0;
    watchdog_reboot(0, 0, 0);
    for (;;) { }
}
