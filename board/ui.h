// Small UI helpers shared by the apps: colours that match the launcher, big
// rounded buttons and hit testing.
#pragma once
#include <stdbool.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>

#include "gfx.h"

#define UI_BG      RGB565(0, 0, 0)
#define UI_PANEL   RGB565(30, 34, 46)
#define UI_BTN     RGB565(42, 48, 64)
#define UI_BTN_HI  RGB565(52, 84, 150)
#define UI_TEXT    RGB565(238, 240, 246)
#define UI_DIM     RGB565(140, 148, 166)
#define UI_ACCENT  RGB565(96, 170, 255)
#define UI_GOOD    RGB565(70, 210, 110)
#define UI_WARN    RGB565(250, 190, 40)
#define UI_BAD     RGB565(240, 70, 60)
#define UI_RED_BTN RGB565(120, 34, 34)

typedef struct { int x, y, w, h; } ui_rect_t;

static inline bool ui_hit(ui_rect_t r, int x, int y) {
    return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

static inline void ui_button(ui_rect_t r, const char *label, const font_t *f, uint16_t bg, uint16_t fg) {
    gfx_fill_round_rect(r.x, r.y, r.w, r.h, 16, bg);
    gfx_text_centered(r.x + r.w / 2, r.y + (r.h - f->line_height) / 2, label, f, fg);
}

static inline void ui_flush(ui_rect_t r) { gfx_flush_rect(r.x, r.y, r.w, r.h); }

// A small ring drawn as a degree sign after text ending at x.
static inline void ui_degree(int x, int y, int size, uint16_t fg, uint16_t bg) {
    gfx_fill_circle(x + size, y + size, size, fg);
    gfx_fill_circle(x + size, y + size, size - (size > 4 ? 2 : 1), bg);
}

// ---- rolling number drums --------------------------------------------------------
// A column of numbers you roll with a finger, like a combination lock: drag up
// for bigger numbers, flick to spin, and it settles on the nearest one. The
// chosen number sits big in the middle with its neighbours fading above and below.
#define UI_ROLL_PITCH 118     // px between numbers on the drum
#define UI_ROLL_DRAG  46.0f   // finger px per number
#define UI_ROLL_HALF_W 92     // touch area either side of the column centre

typedef struct {
    int cx, n;            // column centre x, numbers 0..n-1 (wraps around)
    int base;             // shown as base + number (e.g. 30 for 30..250)
    float pos;            // shown number, fractional while moving
    float vel;            // numbers per second while spinning after a flick
    bool held;
    int grab_y, last_y;
    float grab_pos;
    uint64_t last_us;
} ui_roller_t;

static inline int ui_roller_value(const ui_roller_t *r) {
    int v = (int)lroundf(r->pos);
    return ((v % r->n) + r->n) % r->n;
}
static inline void ui_roller_set(ui_roller_t *r, int v) { r->pos = (float)v; r->vel = 0; }
static inline bool ui_roller_busy(const ui_roller_t *r) {
    return r->held || r->vel != 0 || r->pos != floorf(r->pos);
}
static inline bool ui_roller_hit(const ui_roller_t *r, int band_y, int band_h, int x, int y) {
    return x >= r->cx - UI_ROLL_HALF_W && x < r->cx + UI_ROLL_HALF_W && y >= band_y && y < band_y + band_h;
}
static inline void ui_roller_grab(ui_roller_t *r, int y, uint64_t now_us) {
    r->held = true; r->vel = 0;
    r->grab_y = r->last_y = y; r->grab_pos = r->pos; r->last_us = now_us;
}
static inline void ui_roller_drag(ui_roller_t *r, int y, uint64_t now_us) {
    float np = r->grab_pos + (float)(r->grab_y - y) / UI_ROLL_DRAG;
    float dt = (float)(now_us - r->last_us) / 1e6f;
    if (dt > 0.005f) {   // smoothed finger speed, for the flick
        float v = (float)(r->last_y - y) / UI_ROLL_DRAG / dt;
        r->vel = r->vel * 0.5f + v * 0.5f;
        r->last_y = y; r->last_us = now_us;
    }
    r->pos = np;
}
static inline void ui_roller_release(ui_roller_t *r, uint64_t now_us) {
    r->held = false;
    if (now_us - r->last_us > 80000) r->vel = 0;          // finger had stopped
    if (fabsf(r->vel) < 4.0f) r->vel = 0;                 // a slow drag just settles
    if (r->vel > 40.0f) r->vel = 40.0f;
    if (r->vel < -40.0f) r->vel = -40.0f;
}
// Moves a released drum on by dt seconds. Returns true if it moved.
static inline bool ui_roller_step(ui_roller_t *r, float dt) {
    if (r->held) return false;
    float before = r->pos;
    if (r->vel != 0) {
        r->pos += r->vel * dt;
        r->vel *= expf(-3.5f * dt);
        if (fabsf(r->vel) < 3.0f) r->vel = 0;
    } else {
        float t = roundf(r->pos), d = t - r->pos;
        if (fabsf(d) < 0.01f) r->pos = t;
        else r->pos += d * fminf(1.0f, dt * 16.0f);
    }
    if (r->pos > 1e4f || r->pos < -1e4f) r->pos = fmodf(r->pos, (float)r->n);
    return r->pos != before;
}

static inline uint16_t ui_mix(uint16_t a, uint16_t b, float t) {   // a..b, t = 0..1
    int ar = a >> 11, ag = (a >> 5) & 63, ab = a & 31, br = b >> 11, bg = (b >> 5) & 63, bb = b & 31;
    return (uint16_t)(((int)(ar + (br - ar) * t) << 11) | ((int)(ag + (bg - ag) * t) << 5) | (int)(ab + (bb - ab) * t));
}

// Draws the drums into the band y .. y+h (nothing outside it is touched) and
// sends the band to the screen. A colon goes between two drums.
static inline void ui_rollers_draw(int band_y, int band_h, const ui_roller_t *r, int count, uint16_t fg, bool flush) {
    extern const font_t font_giant, font_huge;
    gfx_set_target(&gfx_fb[band_y * LCD_WIDTH], LCD_WIDTH, band_h);
    gfx_set_origin(0, band_y);
    gfx_fill_rect(0, band_y, LCD_WIDTH, band_h, UI_BG);
    int mid = band_y + band_h / 2;
    gfx_fill_round_rect(10, mid - UI_ROLL_PITCH / 2 + 4, LCD_WIDTH - 20, UI_ROLL_PITCH - 8, 28, RGB565(22, 25, 34));
    // digits are 27..114 px down a 141 px line: centre them on the row
    const int text_mid = (27 + 114) / 2;
    for (int i = 0; i < count; i++) {
        float base = floorf(r[i].pos);
        for (int k = -2; k <= 2; k++) {
            float v = base + (float)k, d = v - r[i].pos;
            int cy = mid + (int)lroundf(d * UI_ROLL_PITCH);
            if (cy + 60 < band_y || cy - 60 > band_y + band_h) continue;
            float t = fminf(fabsf(d), 1.2f) / 1.2f;
            uint16_t c = ui_mix(fg, RGB565(30, 33, 44), 0.25f + 0.75f * t);
            if (fabsf(d) < 0.5f) c = ui_mix(fg, RGB565(30, 33, 44), t);
            char s[12];
            int n = (((int)v % r[i].n) + r[i].n) % r[i].n;
            snprintf(s, sizeof s, r[i].base ? "%d" : "%02d", n + r[i].base);
            gfx_text_centered(r[i].cx, cy - text_mid, s, &font_giant, c);
        }
    }
    if (count == 2) gfx_text_centered((r[0].cx + r[1].cx) / 2, mid - 40, ":", &font_huge, fg);
    gfx_reset_target();
    if (flush) gfx_flush_rect(0, band_y, LCD_WIDTH, band_h);
}
