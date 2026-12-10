// Dice: shake the board (or tap the dice) to roll; they keep tumbling while you shake. Long press to roll a
// selector for how many dice, 1 to 6; the total is shown at the top. The dice tumble and
// rattle, slowing down before they settle. The count is kept in /dice.cfg.
// BOOT = back, PWR = screen off/on.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "amoled.h"
#include "audio.h"
#include "board.h"
#include "gfx.h"
#include "launcher_api.h"
#include "pico/rand.h"
#include "pico/stdlib.h"
#include "qmi8658.h"
#include "sdcard.h"
#include "syskeys.h"
#include "touch.h"
#include "ui.h"

#define CFG "0:/dice.cfg"
#define AREA_Y 84
#define AREA_H 340
#define ROLL_MS 900
#define SHAKE_G 0.65f            // how far from 1 g counts as a shake

static int s_n = 2, s_face[6] = {3, 5, 1, 6, 2, 4};
static float s_jx[6], s_jy[6];
static bool s_rolling, s_audio, s_imu;
static uint64_t s_roll_t0;

static int rnd(int n) { return (int)(get_rand_32() % (uint32_t)n); }
#define LONG_MS 600
#define SEL_Y 80
#define SEL_H 240
static ui_roller_t s_sel = {.cx = LCD_WIDTH / 2, .n = 6, .base = 1};
static const ui_rect_t k_done = {44, 340, 280, 84};
static bool s_picking;

static void load_cfg(void) {
    FIL f;
    if (!sdcard_mount() || f_open(&f, CFG, FA_READ) != FR_OK) return;
    char b[8] = {0};
    UINT n;
    f_read(&f, b, sizeof b - 1, &n);
    f_close(&f);
    int v = atoi(b);
    if (v >= 1 && v <= 6) s_n = v;
}

static void save_cfg(void) {
    FIL f;
    if (!sdcard_mount() || f_open(&f, CFG, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return;
    char b[8];
    int len = snprintf(b, sizeof b, "%d\n", s_n);
    UINT n;
    f_write(&f, b, (UINT)len, &n);
    f_close(&f);
}

// ---- drawing -------------------------------------------------------------------------
static int die_size(void) { static const int k[7] = {0, 160, 136, 118, 118, 100, 100}; return k[s_n]; }

static void die_pos(int i, int *cx, int *cy) {
    int s = die_size(), g = s + 18, mx = LCD_WIDTH / 2, my = AREA_Y + AREA_H / 2;
    switch (s_n) {
        case 1: *cx = mx; *cy = my; break;
        case 2: *cx = mx + (i ? g / 2 : -g / 2); *cy = my; break;
        case 3: *cx = i == 2 ? mx : mx + (i ? g / 2 : -g / 2); *cy = i == 2 ? my + g / 2 : my - g / 2; break;
        case 4: *cx = mx + (i % 2 ? g / 2 : -g / 2); *cy = my + (i / 2 ? g / 2 : -g / 2); break;
        case 5:
            if (i < 2) { *cx = mx + (i ? g : -g); *cy = my - g / 2 - 6; }
            else if (i == 2) { *cx = mx; *cy = my; }
            else { *cx = mx + (i == 4 ? g : -g); *cy = my + g / 2 + 6; }
            break;
        default: *cx = mx + (i % 3 - 1) * g; *cy = my + (i / 3 ? g / 2 : -g / 2); break;
    }
}

static void draw_die(int cx, int cy, int s, int face) {
    int x = cx - s / 2, y = cy - s / 2, r = s / 6;
    gfx_fill_round_rect(x + 4, y + 6, s, s, r, RGB565(20, 20, 24));            // shadow
    gfx_fill_round_rect(x, y, s, s, r, RGB565(214, 208, 196));                 // edge
    gfx_fill_round_rect(x + 2, y + 2, s - 6, s - 6, r - 2, RGB565(246, 243, 236));
    int pr = s / 11, q = s / 4;
    uint16_t pip = face == 1 ? RGB565(200, 30, 40) : RGB565(30, 30, 36);
    if (face == 1) pr = s / 8;
    static const signed char k[7][6][2] = {
        {{0}}, {{0, 0}}, {{-1, -1}, {1, 1}}, {{-1, -1}, {0, 0}, {1, 1}},
        {{-1, -1}, {1, -1}, {-1, 1}, {1, 1}}, {{-1, -1}, {1, -1}, {0, 0}, {-1, 1}, {1, 1}},
        {{-1, -1}, {1, -1}, {-1, 0}, {1, 0}, {-1, 1}, {1, 1}}};
    for (int p = 0; p < face; p++) gfx_fill_circle(cx - 1 + k[face][p][0] * q, cy - 1 + k[face][p][1] * q, pr, pip);
}

static void draw_total(void) {
    char b[8];
    int t = 0;
    for (int i = 0; i < s_n; i++) t += s_face[i];
    gfx_fill_rect(0, 0, LCD_WIDTH, AREA_Y - 4, UI_BG);
    if (!s_rolling && s_n > 1) {
        snprintf(b, sizeof b, "%d", t);
        gfx_text_centered(LCD_WIDTH / 2, 10, b, &font_huge, UI_TEXT);
    }
    gfx_flush_rect(0, 0, LCD_WIDTH, AREA_Y - 4);
}

static void draw_dice(void) {
    gfx_fill_rect(0, AREA_Y - 4, LCD_WIDTH, AREA_H + 8, UI_BG);
    int s = die_size();
    for (int i = 0; i < s_n; i++) {
        int cx, cy;
        die_pos(i, &cx, &cy);
        draw_die(cx + (int)s_jx[i], cy + (int)s_jy[i], s, s_face[i]);
    }
    gfx_flush_rect(0, AREA_Y - 4, LCD_WIDTH, AREA_H + 8);
}

// Selector: a rolling number for how many dice, and Done.
static void draw_picker(bool full) {
    if (full) {
        gfx_fill_rect(0, 0, LCD_WIDTH, LCD_HEIGHT, UI_BG);
        gfx_text_centered(LCD_WIDTH / 2, 30, "Dice", &font_large, UI_DIM);
        ui_button(k_done, "Let's Roll!", &font_large, RGB565(30, 120, 64), UI_TEXT);
    }
    ui_rollers_draw(SEL_Y, SEL_H, &s_sel, 1, UI_TEXT, !full);
    if (full) gfx_flush();
}

static void draw_all(void) {
    gfx_fill_rect(0, 0, LCD_WIDTH, LCD_HEIGHT, UI_BG);
    gfx_flush();
    draw_total();
    draw_dice();
}

// ---- rolling -------------------------------------------------------------------------
static void rattle(void) {   // a short burst of clicky noise
    if (!s_audio || audio_play_space() < 600) return;
    int16_t b[240];
    for (int i = 0; i < 240; i++) {
        float env = expf(-(float)i / 40.0f);
        b[i] = (int16_t)(((int)(get_rand_32() & 0xFFFF) - 32768) * 0.5f * env);
    }
    audio_play_write(b, 240);
}

static void roll(void) {
    s_rolling = true;
    s_roll_t0 = time_us_64();
    draw_total();
}

static void roll_step(void) {
    static uint64_t next_change;
    uint64_t now = time_us_64();
    float t = (float)(now - s_roll_t0) / 1000.0f;
    if (t >= ROLL_MS) {
        s_rolling = false;
        for (int i = 0; i < s_n; i++) { s_jx[i] = s_jy[i] = 0; s_face[i] = 1 + rnd(6); }
        rattle();
        draw_dice();
        draw_total();
        return;
    }
    if (now < next_change) return;
    float u = t / ROLL_MS;
    next_change = now + (uint64_t)(40000 + 160000 * u * u);   // changes slow down
    float amp = 14.0f * (1.0f - u);
    for (int i = 0; i < s_n; i++) {
        s_face[i] = 1 + rnd(6);
        s_jx[i] = ((float)rnd(1000) / 500.0f - 1.0f) * amp;
        s_jy[i] = ((float)rnd(1000) / 500.0f - 1.0f) * amp;
    }
    rattle();
    draw_dice();
}

int main(void) {
    stdio_init_all();
    board_init();
    sys_wait_keys_released();
    s_audio = audio_init();
    if (s_audio) { audio_set_volume(70); audio_play_start(); }
    s_imu = qmi8658_init();
    load_cfg();
    gfx_fill_rect(0, 0, LCD_WIDTH, LCD_HEIGHT, UI_BG);
    for (int i = 0; i < 6; i++) s_face[i] = 1 + rnd(6);
    draw_all();
    amoled_set_brightness(200);

    bool was_down = false, long_done = false;
    int sx = 0, sy = 0, shake = 0;
    uint64_t down_at = 0, last_us = time_us_64();
    absolute_time_t quiet_until = get_absolute_time();

    while (true) {
        switch (sys_poll()) {
            case SYS_HOME: if (s_audio) audio_stop(); amoled_set_brightness(0); return_to_launcher(); break;
            case SYS_SCREEN_ON: gfx_flush(); break;
            default: break;
        }
        if (!sys_screen_is_on()) {
            int x, y;
            if (touch_read(&x, &y)) { sys_screen_on(); while (touch_read(&x, &y)) sleep_ms(20); }
            sleep_ms(30);
            continue;
        }

        uint64_t now = time_us_64();
        float dt = (float)(now - last_us) / 1e6f;
        last_us = now;

        if (s_picking) {   // choosing how many dice
            int x = 0, y = 0;
            bool down = touch_read(&x, &y);
            if (down && !was_down) {
                sx = x; sy = y;
                if (y >= SEL_Y && y < SEL_Y + SEL_H) ui_roller_grab(&s_sel, y, now);
            }
            if (down && s_sel.held) ui_roller_drag(&s_sel, y, now);
            if (!down && was_down) {
                if (s_sel.held) ui_roller_release(&s_sel, now);
                else if (ui_hit(k_done, sx, sy)) s_sel.pos = roundf(s_sel.pos), s_picking = false;
            }
            was_down = down;
            if (ui_roller_step(&s_sel, dt) || s_sel.held) draw_picker(false);
            if (!s_picking) {
                int n = ui_roller_value(&s_sel) + 1;
                if (n != s_n) { s_n = n; save_cfg(); for (int i = 0; i < 6; i++) s_face[i] = 1 + rnd(6); }
                draw_all();
                long_done = false;
                roll();   // "Let's Roll!" rolls straight away
            }
            sleep_ms(4);
            continue;
        }

        if (s_imu && (s_rolling || time_reached(quiet_until))) {
            float ax, ay, az;
            if (qmi8658_read_accel(&ax, &ay, &az)) {
                float g = sqrtf(ax * ax + ay * ay + az * az);
                if (!s_rolling) {
                    shake = fabsf(g - 1.0f) > SHAKE_G ? shake + 1 : 0;
                    if (shake >= 2) { shake = 0; roll(); }
                } else if (fabsf(g - 1.0f) > 0.35f) {
                    // still shaking: keep the dice tumbling at full speed; they
                    // only start to settle once the board is held still
                    uint64_t keep = 120000;
                    if (now - s_roll_t0 > keep) s_roll_t0 = now - keep;
                }
            }
        }
        if (s_rolling) {
            roll_step();
            if (!s_rolling) quiet_until = make_timeout_time_ms(500);   // let the shake settle
        }

        int x = 0, y = 0;
        bool down = touch_read(&x, &y);
        if (down && !was_down) { sx = x; sy = y; down_at = now; long_done = false; }
        if (down && !long_done && !s_rolling && now - down_at > LONG_MS * 1000ull && abs(x - sx) < 20 && abs(y - sy) < 20) {
            long_done = true;   // long press: open the selector
            s_picking = true;
            ui_roller_set(&s_sel, s_n - 1);
            draw_picker(true);
            while (touch_read(&x, &y)) sleep_ms(10);   // wait for the finger to lift
            down = false;
        } else if (!down && was_down && !s_rolling && !long_done) {
            roll();
        }
        was_down = down;
        sleep_ms(8);
    }
}
