// Countdown timer. Roll the minutes and seconds with a finger, then Start.
//
// The countdown also runs in the real-time clock, so you can leave the app:
// when time is up the board hands over from whatever is open (or wakes from
// sleep), the launcher opens Timer again and it rings. The state is kept in
// /timer.cfg on the TF card.
// BOOT = back to the launcher, PWR = screen off/on.
#include <stdio.h>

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

#define CFG "0:/timer.cfg"
#define RING_MAX_MS (2 * 60 * 1000)

typedef enum { ST_SETUP, ST_RUN, ST_PAUSE, ST_DONE } state_t;

static state_t s_state = ST_SETUP;
static int s_set_s = 5 * 60;                 // chosen duration, seconds
static uint64_t s_end_us, s_left_us;        // end time while running, time left while paused
static bool s_audio_ok;

#define BAND_Y 62
#define BAND_H 280
static ui_roller_t s_roll[2] = {{.cx = 90, .n = 100}, {.cx = 278, .n = 60}};
static int s_held = -1;
static const ui_rect_t k_start = {24, 352, 320, 80};
static const ui_rect_t k_pause = {24, 340, 154, 84}, k_cancel = {190, 340, 154, 84};
static const ui_rect_t k_stop = {24, 300, 320, 120};

// ---- saved state ------------------------------------------------------------------
static int32_t rtc_now(void) { rtc_time_t t; pcf85063_get(&t); return rtc_to_secs(&t); }

static uint64_t left_us(void) {
    if (s_state == ST_RUN) { uint64_t n = time_us_64(); return n >= s_end_us ? 0 : s_end_us - n; }
    if (s_state == ST_PAUSE) return s_left_us;
    return (uint64_t)s_set_s * 1000000;
}

static void save_cfg(void) {
    FIL f;
    if (!sdcard_mount() || f_open(&f, CFG, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return;
    char b[48];
    int32_t v = 0;
    int st = 0;
    if (s_state == ST_RUN) { st = 1; v = rtc_now() + (int32_t)((left_us() + 500000) / 1000000); }
    else if (s_state == ST_PAUSE) { st = 2; v = (int32_t)(s_left_us / 1000000); }
    int len = snprintf(b, sizeof b, "%d %d %ld\n", st, s_set_s, (long)v);
    UINT n;
    f_write(&f, b, (UINT)len, &n);
    f_close(&f);
}

static void load_cfg(void) {
    FIL f;
    if (!sdcard_mount() || f_open(&f, CFG, FA_READ) != FR_OK) return;
    char b[48] = {0};
    UINT n;
    f_read(&f, b, sizeof b - 1, &n);
    f_close(&f);
    int st = 0, set = 0;
    long v = 0;
    if (sscanf(b, "%d %d %ld", &st, &set, &v) < 2) return;
    if (set > 0 && set < 100 * 60) s_set_s = set;
    if (st == 1) {
        int32_t left = (int32_t)v - rtc_now();
        if (left < 0) left = 0;
        s_end_us = time_us_64() + (uint64_t)left * 1000000;
        s_state = ST_RUN;
    } else if (st == 2 && v > 0) {
        s_left_us = (uint64_t)v * 1000000;
        s_state = ST_PAUSE;
    }
}

// Leaving the app: let the clock chip finish a running countdown.
static void leave(void) {
    if (s_state == ST_DONE) { if (s_audio_ok) audio_stop(); s_state = ST_SETUP; }
    save_cfg();
    if (s_state == ST_RUN) pcf85063_set_timer((int32_t)((left_us() + 500000) / 1000000));
    else pcf85063_timer_disable();
    amoled_set_brightness(0);
    return_to_launcher();
}

// ---- drawing ------------------------------------------------------------------------
static void fmt(uint32_t secs, char *b, size_t n) {
    snprintf(b, n, "%02lu:%02lu", (unsigned long)(secs / 60), (unsigned long)(secs % 60));
}

static void draw_big_time(int y) {
    char b[16];
    fmt((uint32_t)((left_us() + 999999) / 1000000), b, sizeof b);   // round up: shows 00:01 until the very end
    gfx_fill_rect(0, y, LCD_WIDTH, 120, UI_BG);
    gfx_text_centered(LCD_WIDTH / 2, y - 20, b, &font_giant, s_state == ST_PAUSE ? UI_WARN : UI_TEXT);
}

static void draw_setup(void) {
    gfx_fill_rect(0, 0, LCD_WIDTH, LCD_HEIGHT, UI_BG);
    gfx_text(28, 18, "Timer", &font_large, UI_TEXT);
    ui_rollers_draw(BAND_Y, BAND_H, s_roll, 2, UI_TEXT, false);
    ui_button(k_start, "Start", &font_large, s_set_s ? RGB565(30, 120, 64) : UI_BTN, UI_TEXT);
    gfx_flush();
}

static void draw_progress(void) {
    const int x = 32, y = 236, w = LCD_WIDTH - 64;
    uint64_t total = (uint64_t)s_set_s * 1000000, l = left_us();
    if (l > total) total = l;
    int fw = total ? (int)((uint64_t)w * (total - l) / total) : w;
    gfx_fill_rect(0, y - 4, LCD_WIDTH, 30, UI_BG);
    gfx_fill_round_rect(x, y, w, 20, 10, UI_PANEL);
    if (fw > 20) gfx_fill_round_rect(x, y, fw, 20, 10, UI_ACCENT);
}

static void draw_run(void) {
    gfx_fill_rect(0, 0, LCD_WIDTH, LCD_HEIGHT, UI_BG);
    gfx_text(28, 18, "Timer", &font_large, UI_TEXT);
    draw_big_time(100);
    draw_progress();
    char b[24], t[40];
    fmt((uint32_t)s_set_s, b, sizeof b);
    snprintf(t, sizeof t, "of %s", b);
    gfx_text_centered(LCD_WIDTH / 2, 270, t, &font_small, UI_DIM);
    ui_button(k_pause, s_state == ST_PAUSE ? "Resume" : "Pause", &font_large,
              s_state == ST_PAUSE ? RGB565(30, 120, 64) : UI_BTN, UI_TEXT);
    ui_button(k_cancel, "Cancel", &font_large, UI_RED_BTN, UI_TEXT);
    gfx_flush();
}

static void draw_done(bool flash) {
    gfx_fill_rect(0, 0, LCD_WIDTH, LCD_HEIGHT, flash ? RGB565(60, 40, 0) : UI_BG);
    gfx_text_centered(LCD_WIDTH / 2, 50, "00:00", &font_giant, UI_WARN);
    gfx_text_centered(LCD_WIDTH / 2, 200, "Time's up", &font_large, UI_TEXT);
    ui_button(k_stop, "Stop", &font_large, UI_RED_BTN, UI_TEXT);
    gfx_flush();
}

static void redraw(void) {
    if (s_state == ST_SETUP) draw_setup();
    else if (s_state == ST_DONE) draw_done(false);
    else draw_run();
}

static void stop_ring(void) {
    if (s_audio_ok) audio_stop();
    s_state = ST_SETUP;
    save_cfg();
    amoled_set_brightness(200);
    draw_setup();
}

static void sync_rollers(void) {
    ui_roller_set(&s_roll[0], s_set_s / 60);
    ui_roller_set(&s_roll[1], s_set_s % 60);
}

int main(void) {
    stdio_init_all();
    board_init();
    sys_wait_keys_released();
    sys_set_timer_watch(false);   // this app counts down itself
    gpio_init(PIN_RTC_INT);
    gpio_pull_up(PIN_RTC_INT);
    s_audio_ok = audio_init();
    load_cfg();
    pcf85063_timer_disable();     // back in the app: it keeps the time now
    sync_rollers();
    redraw();
    amoled_set_brightness(200);

    bool was_down = false;
    int sx = 0, sy = 0, beat = 0;
    absolute_time_t next_ui = get_absolute_time(), ring_until = nil_time;
    uint32_t shown = 0xFFFFFFFF;
    uint64_t last_us = time_us_64();

    while (true) {
        switch (sys_poll()) {
            case SYS_HOME:
            case SYS_ALARM:   // the Alarm app needs the screen: the clock chip carries on
                leave();
                break;
            case SYS_SCREEN_ON: redraw(); break;
            default: break;
        }

        if (s_state == ST_RUN && left_us() == 0) {
            s_state = ST_DONE;
            save_cfg();
            if (!sys_screen_is_on()) sys_screen_on();
            amoled_set_brightness(255);
            if (s_audio_ok) { audio_set_volume(90); audio_play_start(); }
            ring_until = make_timeout_time_ms(RING_MAX_MS);
            beat = 0;
            draw_done(false);
        }
        if (s_state == ST_DONE) {
            if (s_audio_ok && audio_play_queued() < AUDIO_RATE / 4) {
                audio_play_tone(1046, 150, 16000); audio_play_tone(0, 100, 0);
                audio_play_tone(1046, 150, 16000); audio_play_tone(0, 600, 0);
                beat++;
                if (sys_screen_is_on()) draw_done(beat % 2);
            }
            if (time_reached(ring_until)) stop_ring();
        }

        if (!sys_screen_is_on()) {
            int x, y;
            if (touch_read(&x, &y)) { sys_screen_on(); redraw(); while (touch_read(&x, &y)) sleep_ms(20); }
            sleep_ms(20);
            last_us = time_us_64();
            continue;
        }

        if (s_state == ST_RUN && time_reached(next_ui)) {
            next_ui = make_timeout_time_ms(100);
            uint32_t secs = (uint32_t)((left_us() + 999999) / 1000000);
            if (secs != shown) { shown = secs; draw_big_time(100); gfx_flush_rect(0, 100, LCD_WIDTH, 120); }
            draw_progress();
            gfx_flush_rect(0, 232, LCD_WIDTH, 30);
        }

        uint64_t now = time_us_64();
        float dt = (float)(now - last_us) / 1e6f;
        last_us = now;

        int x = 0, y = 0;
        bool down = touch_read(&x, &y);
        if (down && !was_down) {
            sx = x; sy = y;
            if (s_state == ST_SETUP)
                for (int f = 0; f < 2; f++)
                    if (ui_roller_hit(&s_roll[f], BAND_Y, BAND_H, x, y)) { s_held = f; ui_roller_grab(&s_roll[f], y, now); }
        }
        bool moved = false;
        if (down && s_held >= 0) { ui_roller_drag(&s_roll[s_held], y, now); moved = true; }
        if (!down && was_down) {
            if (s_held >= 0) { ui_roller_release(&s_roll[s_held], now); s_held = -1; }
            else if (s_state == ST_SETUP) {
                if (ui_hit(k_start, sx, sy) && s_set_s > 0) {
                    s_end_us = time_us_64() + (uint64_t)s_set_s * 1000000;
                    s_state = ST_RUN; shown = 0xFFFFFFFF;
                    save_cfg();
                    draw_run();
                }
            } else if (s_state == ST_RUN || s_state == ST_PAUSE) {
                if (ui_hit(k_pause, sx, sy)) {
                    if (s_state == ST_RUN) { s_left_us = left_us(); s_state = ST_PAUSE; }
                    else { s_end_us = time_us_64() + s_left_us; s_state = ST_RUN; }
                    shown = 0xFFFFFFFF;
                    save_cfg();
                    draw_run();
                } else if (ui_hit(k_cancel, sx, sy)) {
                    s_state = ST_SETUP;
                    save_cfg();
                    sync_rollers();
                    draw_setup();
                }
            } else if (s_state == ST_DONE && ui_hit(k_stop, sx, sy)) {
                sync_rollers();
                stop_ring();
            }
        }
        was_down = down;

        if (s_state == ST_SETUP) {
            for (int f = 0; f < 2; f++) moved |= ui_roller_step(&s_roll[f], dt);
            if (moved) {
                ui_rollers_draw(BAND_Y, BAND_H, s_roll, 2, UI_TEXT, true);
                int set = ui_roller_value(&s_roll[0]) * 60 + ui_roller_value(&s_roll[1]);
                if ((set > 0) != (s_set_s > 0)) {   // Start lights up or greys out
                    s_set_s = set;
                    ui_button(k_start, "Start", &font_large, s_set_s ? RGB565(30, 120, 64) : UI_BTN, UI_TEXT);
                    ui_flush(k_start);
                }
                s_set_s = set;
            }
            sleep_ms(4);
        } else {
            sleep_ms(10);
        }
    }
}
