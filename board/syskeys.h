// The two side keys, with the same meaning in the launcher and in every app:
//
//   BOOT key  short press      Back / Home. Apps return to the launcher.
//             hold 1 second    In the launcher: sleep (screen off, low power).
//                              (Held while plugging in USB: firmware update mode.)
//   PWR key   short press      Screen off, or back on.
//             hold 2 seconds   Power off (an on-screen bar shows the countdown).
//             press while off  Power on; the launcher starts.
//             hold 6 seconds   Hardware power-off by the PMU, works even if an app hangs.
#pragma once
#include <stdbool.h>

typedef enum {
    SYS_NONE = 0,
    SYS_HOME,         // BOOT key was pressed and released while the screen was on
    SYS_SCREEN_OFF,   // screen was just turned off
    SYS_SCREEN_ON,    // screen was just turned back on (gfx_fb has been re-sent)
    SYS_BOOT_HOLD,    // BOOT held for 1 s (only after sys_enable_boot_hold(true))
    SYS_ALARM,        // the RTC alarm fired. Save work and call return_to_launcher();
                      // if the app does nothing, sys_poll() does it 3 s later.
} sys_event_t;

bool key_boot_down(void);
bool key_pwr_down(void);

// Call every 10-30 ms from the main loop. Handles both keys as described above
// and returns what happened. Power-off never returns.
sys_event_t sys_poll(void);

// Lets sys_poll() report SYS_BOOT_HOLD when BOOT is held for a second (the
// launcher uses it for sleep). Off by default, so in apps any BOOT press is Home.
void sys_enable_boot_hold(bool on);

// On by default: sys_poll() watches the RTC alarm (see SYS_ALARM). The launcher
// and the Alarm app turn it off and handle the alarm themselves.
void sys_set_alarm_watch(bool on);
// The same for the Timer app's countdown (also on by default; the Timer app
// switches it off while it is open).
void sys_set_timer_watch(bool on);

bool sys_screen_is_on(void);
void sys_screen_off(void);
void sys_screen_on(void);
void sys_power_off(void);

// Wait until both keys are released (use at start-up, so the press that turned
// the board on or left an app is not taken as a new press).
void sys_wait_keys_released(void);
