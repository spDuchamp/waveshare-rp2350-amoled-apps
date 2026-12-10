// Alarm: a daily alarm kept in the real-time clock. Set the time by rolling the
// hours and minutes with a finger.
//
// The RTC fires the alarm even while the board sleeps (hold BOOT in the
// launcher). The launcher then wakes and starts this app, which rings until
// you tap Stop or Snooze (9 minutes). It also rings while another app is open
// (any app hands over to the launcher when the alarm fires), but not while the
// board is powered off.
// Settings are saved in /alarm.cfg on the TF card.
// BOOT = back to the launcher (also stops ringing), PWR = screen off/on.
#include <stdio.h>
#include <string.h>

#include "amoled.h"
#include "audio.h"
#include "board.h"
#include "gfx.h"
#include "hardware/gpio.h"
#include "launcher_api.h"
#include "pcf85063.h"
#include "pico/stdlib.h"
#include "sdcard.h"
#include "syskeys.h"
#include "touch.h"
#include "ui.h"

#define CFG_PATH "0:/alarm.cfg"
#define SNOOZE_MIN 9
#define RING_MAX_MS (10 * 60 * 1000)

static bool s_on;
static int s_hour = 7, s_min = 0;
static int s_days = 0x7F;            // bit 0 = Sunday
static int s_snooze_h = -1, s_snooze_m = -1;
static bool s_ringing, s_audio_ok;
static rtc_time_t s_now;

#define BAND_Y 62
#define BAND_H 250
static ui_roller_t s_roll[2] = {{.cx = 90, .n = 24}, {.cx = 278, .n = 60}};
static int s_held = -1;
static const ui_rect_t k_toggle = {24, 318, 320, 76};
static const ui_rect_t k_snooze = {24, 300, 320, 80}, k_stop = {24, 164, 320, 120};

// ---- settings -----------------------------------------------------------------------
static void load_cfg(void) {
    if (!sdcard_mount()) return;
    FIL f;
    if (f_open(&f, CFG_PATH, FA_READ) != FR_OK) return;
    char b[64] = {0};
    UINT n;
    f_read(&f, b, sizeof b - 1, &n);
    f_close(&f);
    int on, h, m, d, sh = -1, sm = -1;
    if (sscanf(b, "%d %d %d %d %d %d", &on, &h, &m, &d, &sh, &sm) >= 4 && h >= 0 && h < 24 && m >= 0 && m < 60) {
        s_on = on; s_hour = h; s_min = m; (void)d;   // every day
        s_snooze_h = sh; s_snooze_m = sm;
    }
}

static void save_cfg(void) {
    if (!sdcard_mount()) return;
    FIL f;
    if (f_open(&f, CFG_PATH, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return;
    char b[64];
    int len = snprintf(b, sizeof b, "%d %d %d %d %d %d\n", s_on, s_hour, s_min, s_days, s_snooze_h, s_snooze_m);
    UINT n;
    f_write(&f, b, (UINT)len, &n);
    f_close(&f);
}

// Program the RTC with the snooze time if snoozing, else the daily time.
static void arm(void) {
    if (s_snooze_h >= 0) pcf85063_set_alarm(s_snooze_h, s_snooze_m);
    else if (s_on && s_days) pcf85063_set_alarm(s_hour, s_min);
    else pcf85063_alarm_disable();
}

static int minutes_until_next(void) {
    int now = s_now.hour * 60 + s_now.minute;
    for (int d = 0; d < 8; d++) {
        int wd = (s_now.weekday + d) % 7;
        if (!(s_days & (1 << wd))) continue;
        int t = d * 1440 + s_hour * 60 + s_min - now;
        if (t > 0) return t;
    }
    return -1;
}

// ---- drawing ----------------------------------------------------------------------------
static void draw_status(void) {
    char b[48];
    if (s_snooze_h >= 0) snprintf(b, sizeof b, "Snoozing until %02d:%02d", s_snooze_h, s_snooze_m);
    else if (!s_on) snprintf(b, sizeof b, "Off");
    else {
        int m = minutes_until_next();
        snprintf(b, sizeof b, "Rings in %d h %d min", m / 60, m % 60);
    }
    gfx_fill_rect(0, 400, LCD_WIDTH, 34, UI_BG);
    gfx_text_centered(LCD_WIDTH / 2, 402, b, &font_body, s_on ? UI_ACCENT : UI_DIM);
}

static void draw_setup(void) {
    gfx_fill_rect(0, 0, LCD_WIDTH, LCD_HEIGHT, UI_BG);
    gfx_text(28, 18, "Alarm", &font_large, UI_TEXT);
    ui_rollers_draw(BAND_Y, BAND_H, s_roll, 2, s_on ? UI_TEXT : UI_DIM, false);
    ui_button(k_toggle, s_on ? "Alarm on" : "Alarm off", &font_large, s_on ? RGB565(30, 120, 64) : UI_BTN, UI_TEXT);
    draw_status();
    gfx_flush();
}

static void draw_ring(bool flash) {
    char b[16];
    uint16_t bg = flash ? RGB565(60, 40, 0) : UI_BG;
    gfx_fill_rect(0, 0, LCD_WIDTH, LCD_HEIGHT, bg);
    snprintf(b, sizeof b, "%02d:%02d", s_now.hour, s_now.minute);
    gfx_text_centered(LCD_WIDTH / 2, 30, b, &font_huge, UI_WARN);
    gfx_text_centered(LCD_WIDTH / 2, 108, "Alarm", &font_large, UI_TEXT);
    ui_button(k_stop, "Stop", &font_large, UI_RED_BTN, UI_TEXT);
    ui_button(k_snooze, "Snooze 9 min", &font_large, UI_BTN, UI_TEXT);
    gfx_flush();
}

// ---- ringing ----------------------------------------------------------------------------
static void ring_stop(bool snooze) {
    s_ringing = false;
    sys_set_timer_watch(true);
    if (s_audio_ok) audio_stop();
    pcf85063_alarm_clear();
    if (snooze) {
        pcf85063_get(&s_now);
        int t = s_now.hour * 60 + s_now.minute + SNOOZE_MIN;
        s_snooze_h = t / 60 % 24;
        s_snooze_m = t % 60;
    } else {
        s_snooze_h = s_snooze_m = -1;
    }
    arm();
    save_cfg();
}

static void ring_start(void) {
    s_ringing = true;
    sys_set_timer_watch(false);   // a finished Timer waits until this is dealt with
    if (s_audio_ok) { audio_set_volume(90); audio_play_start(); }
    if (!sys_screen_is_on()) sys_screen_on();
    amoled_set_brightness(255);
}

int main(void) {
    stdio_init_all();
    board_init();
    sys_wait_keys_released();
    sys_set_alarm_watch(false);   // this app rings itself
    load_cfg();
    pcf85063_get(&s_now);
    gpio_init(PIN_RTC_INT);
    gpio_pull_up(PIN_RTC_INT);

    bool fired = pcf85063_alarm_fired();
    if (fired) {
        // A snooze or a day that is switched on rings; otherwise just re-arm.
        bool today = s_days & (1 << s_now.weekday);
        int now_m = s_now.hour * 60 + s_now.minute;
        bool is_daily = now_m == s_hour * 60 + s_min || now_m == s_hour * 60 + s_min + 1;
        if (s_on && (today || !is_daily || s_snooze_h >= 0)) {
            s_audio_ok = audio_init();
            ring_start();
        } else {
            pcf85063_alarm_clear();
            arm();
        }
    } else {
        arm();   // make sure the RTC matches the saved settings
    }

    ui_roller_set(&s_roll[0], s_hour);
    ui_roller_set(&s_roll[1], s_min);
    if (s_ringing) draw_ring(false); else draw_setup();
    amoled_set_brightness(s_ringing ? 255 : 200);

    bool was_down = false, dial_changed = false;
    int sx = 0, sy = 0;
    uint64_t last_us = time_us_64();
    absolute_time_t ring_until = make_timeout_time_ms(RING_MAX_MS);
    absolute_time_t next_tick = get_absolute_time();
    int beat = 0, last_min = -1;

    while (true) {
        switch (sys_poll()) {
            case SYS_HOME:
                if (s_ringing) ring_stop(false);
                amoled_set_brightness(0);
                return_to_launcher();
                break;
            case SYS_SCREEN_ON: if (s_ringing) draw_ring(false); else draw_setup(); break;
            default: break;
        }

        if (s_ringing) {
            // beep beep beep beep ... pause, getting louder over the first minute
            if (s_audio_ok && audio_play_queued() < AUDIO_RATE / 4) {
                int amp = 6000 + beat * 400;
                if (amp > 26000) amp = 26000;
                for (int i = 0; i < 4; i++) { audio_play_tone(880, 120, amp); audio_play_tone(0, 90, 0); }
                audio_play_tone(0, 500, 0);
                beat++;
            }
            if (time_reached(next_tick)) {
                next_tick = make_timeout_time_ms(500);
                pcf85063_get(&s_now);
                if (sys_screen_is_on()) draw_ring(beat % 2);
            }
            if (time_reached(ring_until)) { ring_stop(false); draw_setup(); }
        } else if (time_reached(next_tick)) {
            next_tick = make_timeout_time_ms(1000);
            pcf85063_get(&s_now);
            if (s_now.minute != last_min && s_held < 0 && !dial_changed) {
                last_min = s_now.minute;
                if (sys_screen_is_on()) { draw_status(); gfx_flush_rect(0, 400, LCD_WIDTH, 34); }
            }
            // the alarm can also fire while this app is open
            if (!gpio_get(PIN_RTC_INT) && pcf85063_alarm_fired()) {
                if (!s_audio_ok) s_audio_ok = audio_init();
                ring_start();
                ring_until = make_timeout_time_ms(RING_MAX_MS);
                draw_ring(false);
            }
        }

        if (!sys_screen_is_on()) {
            int x, y;
            if (touch_read(&x, &y)) { sys_screen_on(); if (s_ringing) draw_ring(false); else draw_setup(); while (touch_read(&x, &y)) sleep_ms(20); }
            sleep_ms(20);
            continue;
        }

        uint64_t now = time_us_64();
        float dt = (float)(now - last_us) / 1e6f;
        last_us = now;

        int x = 0, y = 0;
        bool down = touch_read(&x, &y);
        if (down && !was_down) {
            sx = x; sy = y;
            if (!s_ringing)
                for (int f = 0; f < 2; f++)
                    if (ui_roller_hit(&s_roll[f], BAND_Y, BAND_H, x, y)) { s_held = f; ui_roller_grab(&s_roll[f], y, now); }
        }
        bool moved = false;
        if (down && s_held >= 0) { ui_roller_drag(&s_roll[s_held], y, now); moved = true; }
        if (!down && was_down) {
            if (s_ringing) {
                if (ui_hit(k_stop, sx, sy)) { ring_stop(false); draw_setup(); }
                else if (ui_hit(k_snooze, sx, sy)) { ring_stop(true); draw_setup(); }
            } else if (s_held >= 0) {
                ui_roller_release(&s_roll[s_held], now);
                s_held = -1;
            } else if (ui_hit(k_toggle, sx, sy)) {
                s_on = !s_on;
                s_snooze_h = s_snooze_m = -1;   // editing cancels a snooze
                pcf85063_get(&s_now);
                arm();
                draw_setup();
                save_cfg();
            }
        }
        if (!s_ringing) {
            for (int f = 0; f < 2; f++) moved |= ui_roller_step(&s_roll[f], dt);
            if (moved) {
                ui_rollers_draw(BAND_Y, BAND_H, s_roll, 2, s_on ? UI_TEXT : UI_DIM, true);
                dial_changed = true;
            }
            // once both drums have settled, keep the new time
            if (dial_changed && !ui_roller_busy(&s_roll[0]) && !ui_roller_busy(&s_roll[1])) {
                dial_changed = false;
                int h = ui_roller_value(&s_roll[0]), m = ui_roller_value(&s_roll[1]);
                if (h != s_hour || m != s_min) {
                    s_hour = h; s_min = m;
                    s_snooze_h = s_snooze_m = -1;
                    pcf85063_get(&s_now);
                    arm();
                    draw_status();
                    gfx_flush_rect(0, 400, LCD_WIDTH, 34);
                    save_cfg();
                }
            }
        }
        was_down = down;
        sleep_ms(s_ringing ? 10 : 4);
    }
}
