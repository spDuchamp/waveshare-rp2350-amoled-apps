#include "syskeys.h"

#include "hardware/gpio.h"
#include "launcher_api.h"
#include "pcf85063.h"

#include "amoled.h"
#include "axp2101.h"
#include "board.h"
#include "gfx.h"
#include "hardware/structs/ioqspi.h"
#include "hardware/structs/sio.h"
#include "hardware/sync.h"
#include "hardware/watchdog.h"
#include "pico/stdlib.h"

#define SHORT_PRESS_MS 700
#define POWER_HOLD_MS  2000
#define BOOT_HOLD_MS   1000

// Overlay drawn on top of the current screen without touching gfx_fb. It is
// rendered in 12-row strips so it needs only a small buffer.
#define OV_W 300
#define OV_H 132
#define OV_X ((LCD_WIDTH - OV_W) / 2)
#define OV_Y 158
#define OV_STRIP 12
static uint16_t s_strip[OV_W * OV_STRIP];

static bool s_screen_on = true;
static uint8_t s_saved_brightness = 200;
static bool s_boot_was_down;

// The BOOT key pulls the flash chip-select low. To read it we briefly float CS,
// so this must run from RAM with interrupts off (same as pico-examples'
// picoboard/button).
bool __no_inline_not_in_flash_func(key_boot_down)(void) {
    const uint CS_PIN_INDEX = 1;
    uint32_t flags = save_and_disable_interrupts();
    hw_write_masked(&ioqspi_hw->io[CS_PIN_INDEX].ctrl,
                    GPIO_OVERRIDE_LOW << IO_QSPI_GPIO_QSPI_SS_CTRL_OEOVER_LSB,
                    IO_QSPI_GPIO_QSPI_SS_CTRL_OEOVER_BITS);
    for (volatile int i = 0; i < 1000; ++i) { }
    bool down = !(sio_hw->gpio_hi_in & SIO_GPIO_HI_IN_QSPI_CSN_BITS);
    hw_write_masked(&ioqspi_hw->io[CS_PIN_INDEX].ctrl,
                    GPIO_OVERRIDE_NORMAL << IO_QSPI_GPIO_QSPI_SS_CTRL_OEOVER_LSB,
                    IO_QSPI_GPIO_QSPI_SS_CTRL_OEOVER_BITS);
    restore_interrupts(flags);
    return down;
}

bool key_pwr_down(void) { return board_pwr_key_down(); }

bool sys_screen_is_on(void) { return s_screen_on; }

void sys_screen_off(void) {
    if (!s_screen_on) return;
    s_saved_brightness = amoled_get_brightness();
    if (s_saved_brightness < 20) s_saved_brightness = 200;
    amoled_set_brightness(0);
    amoled_sleep(true);
    s_screen_on = false;
}

void sys_screen_on(void) {
    if (s_screen_on) return;
    amoled_sleep(false);
    gfx_flush();
    amoled_set_brightness(s_saved_brightness);
    s_screen_on = true;
}

void sys_wait_keys_released(void) {
    for (int i = 0; i < 500 && (key_pwr_down() || key_boot_down()); i++) sleep_ms(10);
    s_boot_was_down = false;
    axp2101_take_key_events();
}

static void paint_overlay(const char *title, const char *hint, int permille, uint16_t bar_color) {
    gfx_fill_rect(0, 0, OV_W, OV_H, RGB565(0, 0, 0));
    gfx_fill_round_rect(0, 0, OV_W, OV_H, 22, RGB565(38, 42, 56));
    gfx_text_centered(OV_W / 2, 16, title, &font_body, RGB565(240, 242, 248));
    gfx_text_centered(OV_W / 2, 52, hint, &font_small, RGB565(150, 158, 175));
    gfx_fill_round_rect(24, 94, OV_W - 48, 16, 8, RGB565(70, 76, 94));
    int w = (OV_W - 48) * permille / 1000;
    if (w >= 16) gfx_fill_round_rect(24, 94, w, 16, 8, bar_color);
}

static void draw_overlay(const char *title, const char *hint, int permille, uint16_t bar_color) {
    for (int y = 0; y < OV_H; y += OV_STRIP) {
        gfx_set_target(s_strip, OV_W, OV_STRIP);
        gfx_set_origin(0, y);
        paint_overlay(title, hint, permille, bar_color);
        gfx_reset_target();
        gfx_flush_buffer(s_strip, OV_X, OV_Y + y, OV_W, OV_STRIP);
    }
}

static void hide_overlay(void) { gfx_flush_rect(OV_X, OV_Y, OV_W, OV_H); }

void sys_power_off(void) {
    if (!s_screen_on) sys_screen_on();
    if (amoled_get_brightness() < 100) amoled_set_brightness(150);
    gfx_fill_rect(0, 0, LCD_WIDTH, LCD_HEIGHT, RGB565(0, 0, 0));
    gfx_text_centered(LCD_WIDTH / 2, 170, "Powering off", &font_large, RGB565(240, 242, 248));
    gfx_text_centered(LCD_WIDTH / 2, 226, "Press PWR to turn on", &font_small, RGB565(150, 158, 175));
    gfx_flush();
    // The PMU would see a still-held key as a power-on request.
    while (key_pwr_down()) sleep_ms(20);
    sleep_ms(900);
    amoled_set_brightness(0);
    amoled_sleep(true);
    axp2101_power_off();
    // If the PMU did not cut power, restart so the board is in a known state.
    watchdog_reboot(0, 0, 10);
    for (;;) tight_loop_contents();
}

static sys_event_t handle_pwr(void) {
    bool was_on = s_screen_on;
    if (!was_on) sys_screen_on();   // show what is happening right away

    absolute_time_t t0 = get_absolute_time();
    bool overlay = false;
    int held_ms = 0;
    while (key_pwr_down()) {
        held_ms = (int)(absolute_time_diff_us(t0, get_absolute_time()) / 1000);
        if (held_ms >= SHORT_PRESS_MS) {
            int pm = (held_ms - SHORT_PRESS_MS) * 1000 / (POWER_HOLD_MS - SHORT_PRESS_MS);
            if (pm >= 1000) {
                draw_overlay("Release to power off", "", 1000, RGB565(240, 80, 60));
                sys_power_off();
            }
            draw_overlay("Power off?", "Keep holding PWR", pm, RGB565(240, 80, 60));
            overlay = true;
        }
        sleep_ms(20);
    }
    axp2101_take_key_events();
    if (overlay) {
        hide_overlay();   // released early: cancelled
        return was_on ? SYS_NONE : SYS_SCREEN_ON;
    }
    if (!was_on) return SYS_SCREEN_ON;
    sys_screen_off();
    return SYS_SCREEN_OFF;
}

static bool s_boot_hold_enabled;
static bool s_boot_hold_fired;
static absolute_time_t s_boot_down_at;

void sys_enable_boot_hold(bool on) { s_boot_hold_enabled = on; }

// ---- RTC alarm: any app hands over to the launcher, which starts Alarm -----------
static bool s_alarm_watch = true, s_timer_watch = true, s_alarm_pin_ready, s_alarm_reported;
static absolute_time_t s_alarm_next_check, s_alarm_force_at;

void sys_set_alarm_watch(bool on) { s_alarm_watch = on; }
void sys_set_timer_watch(bool on) { s_timer_watch = on; }

static sys_event_t check_alarm(void) {
    if ((!s_alarm_watch && !s_timer_watch) || !time_reached(s_alarm_next_check)) return SYS_NONE;
    s_alarm_next_check = make_timeout_time_ms(1000);
    if (!s_alarm_pin_ready) {
        gpio_init(PIN_RTC_INT);
        gpio_set_dir(PIN_RTC_INT, GPIO_IN);
        gpio_pull_up(PIN_RTC_INT);
        s_alarm_pin_ready = true;
        return SYS_NONE;
    }
    if (gpio_get(PIN_RTC_INT)) return SYS_NONE;
    // The Timer's countdown may only be between stages: service it either way.
    bool timer = pcf85063_timer_service();
    if (!(s_alarm_watch && pcf85063_alarm_fired()) && !(s_timer_watch && timer)) return SYS_NONE;
    if (!s_alarm_reported) {
        s_alarm_reported = true;
        s_alarm_force_at = make_timeout_time_ms(3000);
        return SYS_ALARM;   // the app may save its work and leave itself
    }
    if (time_reached(s_alarm_force_at)) {
        amoled_set_brightness(0);
        return_to_launcher();
    }
    return SYS_NONE;
}

sys_event_t sys_poll(void) {
    board_feed_watchdog();
    if (key_pwr_down()) return handle_pwr();
    sys_event_t al = check_alarm();
    if (al != SYS_NONE) return al;

    bool boot = key_boot_down();
    sys_event_t ev = SYS_NONE;
    if (boot && !s_boot_was_down) { s_boot_down_at = get_absolute_time(); s_boot_hold_fired = false; }
    if (boot && s_boot_was_down && s_boot_hold_enabled && !s_boot_hold_fired && s_screen_on &&
        absolute_time_diff_us(s_boot_down_at, get_absolute_time()) >= BOOT_HOLD_MS * 1000) {
        s_boot_hold_fired = true;   // the release that follows does nothing
        return SYS_BOOT_HOLD;
    }
    if (!boot && s_boot_was_down && s_boot_hold_fired) {
        s_boot_was_down = false;
        return SYS_NONE;
    }
    if (boot && !s_boot_was_down && !s_screen_on) {
        sys_screen_on();
        ev = SYS_SCREEN_ON;
        s_boot_was_down = true;
        // swallow this press entirely
        while (key_boot_down()) sleep_ms(10);
        s_boot_was_down = false;
        return ev;
    }
    if (!boot && s_boot_was_down) ev = SYS_HOME;   // act on release
    s_boot_was_down = boot;
    return ev;
}
