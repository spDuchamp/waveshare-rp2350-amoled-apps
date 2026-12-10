#include "hardware/watchdog.h"
#include "board.h"

#include <stdio.h>

#include "amoled.h"
#include "axp2101.h"
#include "hardware/gpio.h"
#include "i2c_bus.h"
#include "pcf85063.h"
#include "touch.h"

static board_rev_t s_rev = BOARD_REV_UNKNOWN;

// Watchdog: if the launcher or an app stops running its main loop for this
// long, the chip resets and the launcher starts again. The drivers feed it
// (sys_poll, touch_read, the PWR key and screen updates), so any loop that
// still checks the keys, the touch screen or draws keeps the board alive.
#define WATCHDOG_MS 8000
static bool s_froze;

bool board_restarted_after_freeze(void) { return s_froze; }
void board_feed_watchdog(void) { watchdog_update(); }

board_rev_t board_init(void) {
    s_froze = watchdog_enable_caused_reboot();
    watchdog_enable(WATCHDOG_MS, true);   // paused while a debugger halts the chip
    gpio_init(PIN_PWR_KEY);
    gpio_set_dir(PIN_PWR_KEY, GPIO_IN);   // external 10k pull-up on SYS_OUT

    i2c_bus_init();
    if (!axp2101_init()) printf("board: AXP2101 not found\n");
    if (!pcf85063_init()) printf("board: PCF85063 not found\n");

    board_rev_t touch_rev = touch_init();
    s_rev = BOARD_FORCE_REV ? (board_rev_t)BOARD_FORCE_REV : touch_rev;
    if (s_rev == BOARD_REV_UNKNOWN) {
        printf("board: no touch controller answered, assuming V2\n");
        s_rev = BOARD_REV_V2;
    }
    printf("board: revision V%d (touch %s)\n", s_rev,
           touch_rev == BOARD_REV_V1 ? "FT3168" : touch_rev == BOARD_REV_V2 ? "CST820" : "none");

    amoled_init(s_rev);
    return s_rev;
}

board_rev_t board_rev(void) { return s_rev; }

bool board_pwr_key_down(void) { watchdog_update(); return gpio_get(PIN_PWR_KEY); }
