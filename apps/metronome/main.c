// Metronome: roll the tempo (30 to 250 BPM) with a finger, or tap the Tap
// button in time. Beats cycles 2, 3, 4, 5, 6 or 7 per bar; beat 1 is accented
// with a higher click and a bigger flash. Clicks are made sample by sample, so
// the timing is exact whatever the screen is doing.
// Settings are kept in /metronome.cfg. BOOT = back, PWR = screen off/on (it
// keeps clicking with the screen off).
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "amoled.h"
#include "audio.h"
#include "board.h"
#include "gfx.h"
#include "launcher_api.h"
#include "pico/stdlib.h"
#include "sdcard.h"
#include "syskeys.h"
#include "touch.h"
#include "ui.h"

#define CFG "0:/metronome.cfg"
#define BPM_MIN 30
#define BPM_MAX 250
#define AHEAD (AUDIO_RATE / 10)       // keep 100 ms of audio queued

#define BAND_Y 56
#define BAND_H 196
static ui_roller_t s_roll = {.cx = 150, .n = BPM_MAX - BPM_MIN + 1, .base = BPM_MIN};
static bool s_held;
static const ui_rect_t k_beats = {16, 260, 164, 86}, k_tap = {188, 260, 164, 86};
static const ui_rect_t k_start = {22, 354, 324, 84};

static int s_bpm = 100, s_beats = 4;
static bool s_running, s_audio;
static uint64_t s_gen;          // samples generated since start
static uint64_t s_next_beat;    // sample index of the next click to generate
static int s_gen_beat;          // beat number (0 = accent) of that click
static int s_click_pos = -1, s_click_len, s_click_beat;
static float s_click_f;
static uint64_t s_mark_at[8];   // recent clicks: when (sample) and which beat
static int s_mark_beat[8], s_mark_n;

// ---- settings -------------------------------------------------------------------------
static void load_cfg(void) {
    FIL f;
    if (!sdcard_mount() || f_open(&f, CFG, FA_READ) != FR_OK) return;
    char b[24] = {0};
    UINT n;
    f_read(&f, b, sizeof b - 1, &n);
    f_close(&f);
    int bpm, beats;
    if (sscanf(b, "%d %d", &bpm, &beats) == 2 && bpm >= BPM_MIN && bpm <= BPM_MAX && beats >= 2 && beats <= 7) {
        s_bpm = bpm; s_beats = beats;
    }
}

static void save_cfg(void) {
    FIL f;
    if (!sdcard_mount() || f_open(&f, CFG, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return;
    char b[24];
    int len = snprintf(b, sizeof b, "%d %d\n", s_bpm, s_beats);
    UINT n;
    f_write(&f, b, (UINT)len, &n);
    f_close(&f);
}

// ---- sound ---------------------------------------------------------------------------------
static uint32_t beat_len(void) { return (uint32_t)(60.0f * AUDIO_RATE / (float)s_bpm); }

static void start(void) {
    s_running = true;
    s_gen = 0;
    s_next_beat = AUDIO_RATE / 20;   // first click after 50 ms
    s_gen_beat = 0;
    s_click_pos = -1;
    s_mark_n = 0;
    if (s_audio) { audio_set_volume(85); audio_play_start(); }
}

static void stop(void) {
    s_running = false;
    if (s_audio) audio_stop();
}

// Keeps ~100 ms of clicks and silence queued.
static void pump(void) {
    if (!s_audio || !s_running) return;
    int16_t out[256];
    while (audio_play_queued() < AHEAD) {
        for (int i = 0; i < 256; i++, s_gen++) {
            if (s_gen == s_next_beat) {   // a click starts here
                s_click_pos = 0;
                s_click_beat = s_gen_beat;
                s_click_f = s_gen_beat == 0 ? 2000.0f : 1300.0f;
                s_click_len = AUDIO_RATE * 30 / 1000;
                s_mark_at[s_mark_n % 8] = s_gen; s_mark_beat[s_mark_n % 8] = s_gen_beat; s_mark_n++;
                s_gen_beat = (s_gen_beat + 1) % s_beats;
                s_next_beat += beat_len();
            }
            float v = 0;
            if (s_click_pos >= 0) {
                float t = (float)s_click_pos / AUDIO_RATE;
                float env = expf(-t * 160.0f);
                v = sinf(6.2831853f * s_click_f * t) * env * (s_click_beat == 0 ? 26000.0f : 17000.0f);
                if (++s_click_pos >= s_click_len) s_click_pos = -1;
            }
            out[i] = (int16_t)v;
        }
        audio_play_write(out, 256);
    }
}

// Which beat is sounding now (what you hear, not what is queued), and how far into it.
static int heard_beat(float *frac) {
    uint64_t heard = s_gen - (uint64_t)audio_play_queued();
    for (int k = s_mark_n - 1; k >= 0 && k >= s_mark_n - 8; k--) {
        if (s_mark_at[k % 8] <= heard) {
            *frac = (float)(heard - s_mark_at[k % 8]) / (float)beat_len();
            return s_mark_beat[k % 8];
        }
    }
    *frac = 1;
    return -1;
}

// ---- drawing -------------------------------------------------------------------------------
static void draw_dots(int beat, float frac) {
    gfx_fill_rect(0, 14, LCD_WIDTH, 40, UI_BG);
    int gap = 40, x0 = LCD_WIDTH / 2 - (s_beats - 1) * gap / 2;
    for (int i = 0; i < s_beats; i++) {
        bool on = i == beat && frac < 0.35f;
        int r = i == 0 ? 13 : 10;
        uint16_t c = on ? (i == 0 ? UI_WARN : UI_ACCENT) : RGB565(48, 54, 72);
        gfx_fill_circle(x0 + i * gap, 34, on ? r + 3 : r, c);
    }
    gfx_flush_rect(0, 14, LCD_WIDTH, 40);
}

static void draw_buttons(void) {
    char b[16];
    snprintf(b, sizeof b, "%d/bar", s_beats);
    ui_button(k_beats, b, &font_large, UI_BTN, UI_TEXT);
    ui_button(k_tap, "Tap", &font_large, UI_BTN, UI_TEXT);
    ui_button(k_start, s_running ? "Stop" : "Start", &font_large, s_running ? UI_RED_BTN : RGB565(30, 120, 64), UI_TEXT);
}

static void draw_band(bool flush) {
    ui_rollers_draw(BAND_Y, BAND_H, &s_roll, 1, UI_TEXT, false);
    gfx_text(282, BAND_Y + BAND_H / 2 - 10, "BPM", &font_body, UI_DIM);
    if (flush) gfx_flush_rect(0, BAND_Y, LCD_WIDTH, BAND_H);
}

static void draw_all(void) {
    gfx_fill_rect(0, 0, LCD_WIDTH, LCD_HEIGHT, UI_BG);
    draw_band(false);
    draw_buttons();
    gfx_flush();
    draw_dots(-1, 1);
}

static void set_bpm(int bpm) {
    if (bpm < BPM_MIN) bpm = BPM_MIN;
    if (bpm > BPM_MAX) bpm = BPM_MAX;
    s_bpm = bpm;
    ui_roller_set(&s_roll, bpm - BPM_MIN);
}

int main(void) {
    stdio_init_all();
    board_init();
    sys_wait_keys_released();
    s_audio = audio_init();
    load_cfg();
    set_bpm(s_bpm);
    draw_all();
    amoled_set_brightness(200);

    bool was_down = false, dirty = false;
    int sx = 0, sy = 0, last_beat = -2;
    uint64_t last_us = time_us_64(), taps[4] = {0};
    int ntap = 0;
    absolute_time_t next_ui = get_absolute_time();

    while (true) {
        switch (sys_poll()) {
            case SYS_HOME: stop(); if (dirty) save_cfg(); amoled_set_brightness(0); return_to_launcher(); break;
            case SYS_SCREEN_ON: draw_all(); break;
            default: break;
        }
        pump();
        if (!sys_screen_is_on()) {
            int x, y;
            if (touch_read(&x, &y)) { sys_screen_on(); draw_all(); while (touch_read(&x, &y)) { pump(); sleep_ms(10); } }
            sleep_ms(10);
            last_us = time_us_64();
            continue;
        }

        uint64_t now = time_us_64();
        float dt = (float)(now - last_us) / 1e6f;
        last_us = now;

        int x = 0, y = 0;
        bool down = touch_read(&x, &y);
        if (down && !was_down) {
            sx = x; sy = y;
            if (ui_roller_hit(&s_roll, BAND_Y, BAND_H, x, y) || (y >= BAND_Y && y < BAND_Y + BAND_H)) {
                s_held = true; ui_roller_grab(&s_roll, y, now);
            } else if (ui_hit(k_tap, x, y)) {   // tap tempo acts on touch-down for accuracy
                if (ntap && now - taps[(ntap - 1) % 4] > 2000000) ntap = 0;   // start over after a pause
                taps[ntap % 4] = now;
                ntap++;
                if (ntap >= 2) {
                    int k = ntap < 4 ? ntap : 4;
                    uint64_t newest = taps[(ntap - 1) % 4], oldest = taps[(ntap - k) % 4];
                    float per = (float)(newest - oldest) / (float)(k - 1) / 1e6f;
                    set_bpm((int)lroundf(60.0f / per));
                    dirty = true;
                    draw_band(true);
                }
                ui_button(k_tap, "Tap", &font_large, UI_BTN_HI, UI_TEXT);
                ui_flush(k_tap);
            }
        }
        bool moved = false;
        if (down && s_held) { ui_roller_drag(&s_roll, y, now); moved = true; }
        if (!down && was_down) {
            if (s_held) { ui_roller_release(&s_roll, now); s_held = false; }
            else if (ui_hit(k_tap, sx, sy)) { ui_button(k_tap, "Tap", &font_large, UI_BTN, UI_TEXT); ui_flush(k_tap); }
            else if (ui_hit(k_beats, sx, sy)) {
                s_beats = s_beats >= 7 ? 2 : s_beats + 1;
                dirty = true;
                if (s_running) { stop(); start(); }
                draw_buttons(); ui_flush(k_beats); draw_dots(-1, 1);
            } else if (ui_hit(k_start, sx, sy)) {
                if (s_running) stop(); else start();
                if (dirty) { save_cfg(); dirty = false; }
                draw_buttons(); ui_flush(k_start); draw_dots(-1, 1);
            }
        }
        was_down = down;

        moved |= ui_roller_step(&s_roll, dt);
        if (moved) {
            draw_band(true);
            int bpm = ui_roller_value(&s_roll) + BPM_MIN;
            if (bpm != s_bpm) { s_bpm = bpm; dirty = true; }   // takes effect from the next click
        }

        if (s_running && time_reached(next_ui)) {
            next_ui = make_timeout_time_ms(15);
            float frac;
            int b = heard_beat(&frac);
            int key = b * 2 + (frac < 0.35f);
            if (key != last_beat) { last_beat = key; draw_dots(b, frac); }
        }
        sleep_ms(3);
    }
}
