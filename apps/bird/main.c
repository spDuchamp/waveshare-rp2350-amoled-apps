// Bird: tap to flap a little red bird up through gaps between brick towers.
// pulls it down between taps; touching a column or the ground ends the run.
// One point per gap, and the gaps slowly get tighter and the columns faster.
// The best score is saved in /flit.cfg. BOOT = back, PWR = screen off/on.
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
#include "sdcard.h"
#include "syskeys.h"
#include "touch.h"
#include "ui.h"

#define CFG "0:/bird.cfg"
#define W LCD_WIDTH
#define H LCD_HEIGHT
#define GROUND_Y (H - 44)          // grass strip, also keeps clear of the rounded corners
#define FLY_X 110
#define FLY_R 14
#define COL_W 58
#define COL_GAP_X 196              // distance between columns
#define NCOL 3
#define NSTAR 40

#define GRAVITY 1500.0f            // px/s^2
#define FLAP_V (-470.0f)           // px/s straight after a tap

typedef enum { G_READY, G_PLAY, G_OVER } gstate_t;

typedef struct { float x; int gap_y, gap_h; bool scored; } column_t;

static gstate_t s_state = G_READY;
static float s_y, s_vy, s_speed;
static column_t s_col[NCOL];
static int s_score, s_best;
static bool s_new_best, s_audio;
static float s_star_x[NSTAR];
static uint8_t s_star_y[NSTAR], s_star_b[NSTAR];
static float s_t;                  // seconds, for animation
static float s_scroll;             // distance moved, for the background
static float s_flap_t = 1;         // seconds since the last flap (wing pose)

static int rnd(int n) { return (int)(get_rand_32() % (uint32_t)n); }

// ---- best score ----------------------------------------------------------------------
static void load_best(void) {
    FIL f;
    if (!sdcard_mount() || f_open(&f, CFG, FA_READ) != FR_OK) return;
    char b[16] = {0};
    UINT n;
    f_read(&f, b, sizeof b - 1, &n);
    f_close(&f);
    s_best = atoi(b);
}

static void save_best(void) {
    FIL f;
    if (!sdcard_mount() || f_open(&f, CFG, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return;
    char b[16];
    int len = snprintf(b, sizeof b, "%d\n", s_best);
    UINT n;
    f_write(&f, b, (UINT)len, &n);
    f_close(&f);
}

// ---- sound ---------------------------------------------------------------------------------
static void beep(int f, int ms, int amp) { if (s_audio) audio_play_tone(f, ms, amp); }

// ---- game ----------------------------------------------------------------------------------
static int gap_h(void) { int g = 150 - s_score * 2; return g < 112 ? 112 : g; }

static void place_column(column_t *c, float x) {
    int gh = gap_h();
    int lo = 70, hi = GROUND_Y - 50 - gh;
    c->x = x;
    c->gap_h = gh;
    c->gap_y = lo + rnd(hi - lo);
    c->scored = false;
}

static void reset(void) {
    s_state = G_READY;
    s_y = H * 0.42f;
    s_vy = 0;
    s_score = 0;
    s_new_best = false;
    s_speed = 150.0f;
    for (int i = 0; i < NCOL; i++) place_column(&s_col[i], W + 60 + i * COL_GAP_X);
}

static void flap(void) {
    s_vy = FLAP_V;
    s_flap_t = 0;
    beep(740, 30, 5000);
}

static bool hits(const column_t *c) {
    float cx = FLY_X, cy = s_y, r = FLY_R - 2;   // a little forgiving
    for (int part = 0; part < 2; part++) {
        float ry0 = part ? c->gap_y + c->gap_h : -100, ry1 = part ? GROUND_Y : c->gap_y;
        float nx = cx < c->x ? c->x : (cx > c->x + COL_W ? c->x + COL_W : cx);
        float ny = cy < ry0 ? ry0 : (cy > ry1 ? ry1 : cy);
        float dx = cx - nx, dy = cy - ny;
        if (dx * dx + dy * dy < r * r) return true;
    }
    return false;
}

static void game_over(void) {
    s_state = G_OVER;
    beep(180, 120, 9000);
    beep(120, 200, 9000);
    if (s_score > s_best) { s_best = s_score; s_new_best = true; save_best(); }
}

static void step(float dt) {
    s_t += dt;
    s_flap_t += dt;
    float scroll = s_state == G_OVER ? 0 : s_state == G_READY ? 60.0f : s_speed;
    s_scroll += scroll * dt;
    if (s_state == G_READY) { s_y = H * 0.42f + sinf(s_t * 4) * 8; return; }

    s_vy += GRAVITY * dt;
    if (s_vy > 700) s_vy = 700;
    s_y += s_vy * dt;
    if (s_y < FLY_R) { s_y = FLY_R; s_vy = 0; }
    if (s_state == G_OVER) {   // falls to the ground
        if (s_y > GROUND_Y - FLY_R) { s_y = GROUND_Y - FLY_R; s_vy = 0; }
        return;
    }
    for (int i = 0; i < NCOL; i++) {
        column_t *c = &s_col[i];
        c->x -= s_speed * dt;
        if (!c->scored && c->x + COL_W < FLY_X) {
            c->scored = true;
            s_score++;
            s_speed = 150.0f + s_score * 2.5f;
            if (s_speed > 230) s_speed = 230;
            beep(1320, 40, 6000);
        }
        if (c->x + COL_W < 0) {   // recycle behind the last one
            float far = 0;
            for (int j = 0; j < NCOL; j++) if (s_col[j].x > far) far = s_col[j].x;
            place_column(c, far + COL_GAP_X);
        }
        if (hits(c)) { game_over(); return; }
    }
    if (s_y > GROUND_Y - FLY_R) { s_y = GROUND_Y - FLY_R; game_over(); }
}

// ---- drawing -------------------------------------------------------------------------------
// Bright daytime look: sky that lightens towards the horizon, drifting clouds,
// rolling hills, brick towers and sandy ground with a grass edge.
#define C_BRICK    RGB565(196, 120, 84)
#define C_BRICK_HI RGB565(232, 162, 120)
#define C_BRICK_LO RGB565(140, 76, 54)
#define C_MORTAR   RGB565(110, 60, 44)
#define C_SLAB     RGB565(150, 150, 160)
#define C_SLAB_HI  RGB565(205, 205, 215)
#define NCLOUD 5


static void draw_sky(void) {
    for (int y = 0; y < GROUND_Y; y += 8) {
        float t = (float)y / GROUND_Y;
        gfx_fill_rect(0, y, W, 8, RGB565((int)(70 + 110 * t), (int)(160 + 70 * t), (int)(235 + 15 * t)));
    }
    // clouds (puffs of circles), slow parallax
    for (int i = 0; i < NCLOUD; i++) {
        int sz = 14 + s_star_b[i] % 14;
        float span = W + 6.0f * sz;
        int x = (int)(fmodf(s_star_x[i] - s_scroll * 0.15f, span) + span) % (int)span - 3 * sz;
        int y = 30 + s_star_y[i] % 150;
        uint16_t c = RGB565(250, 252, 255);
        gfx_fill_circle(x, y, sz, c);
        gfx_fill_circle(x + sz, y - sz / 2, (int)(sz * 1.3f), c);
        gfx_fill_circle(x + 2 * sz + 4, y, sz, c);
        gfx_fill_rect(x, y, 2 * sz + 4, sz, c);
    }
    // two layers of hills
    for (int x = 0; x < W; x += 2) {
        float u = (x + s_scroll * 0.25f) / 46.0f;
        int h = (int)(46 + 18 * sinf(u) + 10 * sinf(u * 2.3f + 1));
        gfx_fill_rect(x, GROUND_Y - h, 2, h, RGB565(120, 196, 150));
        float v = (x + s_scroll * 0.5f) / 30.0f;
        int h2 = (int)(22 + 9 * sinf(v + 2) + 6 * sinf(v * 1.7f));
        gfx_fill_rect(x, GROUND_Y - h2, 2, h2, RGB565(84, 170, 96));
    }
}

static void draw_tower(int x, int y0, int y1, bool top_cap) {
    // brick shaft with a stone slab where it meets the gap
    int sx = x + 5, sw = COL_W - 10;
    gfx_fill_rect(sx, y0, sw, y1 - y0, C_BRICK);
    gfx_fill_rect(sx, y0, 5, y1 - y0, C_BRICK_HI);
    gfx_fill_rect(sx + sw - 6, y0, 6, y1 - y0, C_BRICK_LO);
    int base = top_cap ? y1 : y0;   // rows line up from the slab
    for (int k = 0;; k++) {
        int ry = top_cap ? base - 14 * (k + 1) : base + 14 * k;
        if (ry + 14 < y0 || ry > y1) break;
        if (ry >= y0 && ry < y1) gfx_fill_rect(sx, ry, sw, 2, C_MORTAR);
        int jx = sx + ((k & 1) ? 12 : 26);
        int ya = ry < y0 ? y0 : ry, yb = ry + 14 > y1 ? y1 : ry + 14;
        if (yb > ya) gfx_fill_rect(jx, ya, 2, yb - ya, C_MORTAR);
    }
    gfx_fill_rect(sx, y0, 2, y1 - y0, C_MORTAR);
    gfx_fill_rect(sx + sw - 2, y0, 2, y1 - y0, C_MORTAR);
    int cy = top_cap ? y1 - 18 : y0;
    gfx_fill_round_rect(x - 2, cy, COL_W + 4, 18, 4, RGB565(90, 90, 100));
    gfx_fill_round_rect(x, cy + 2, COL_W, 14, 3, C_SLAB);
    gfx_fill_rect(x + 3, cy + 4, COL_W - 6, 3, C_SLAB_HI);
}

static void draw_column(const column_t *c) {
    int x = (int)c->x;
    draw_tower(x, -10, c->gap_y, true);
    draw_tower(x, c->gap_y + c->gap_h, GROUND_Y, false);
}

// A chubby red bird of our own: crest, white cheek, big eye, short orange beak.
// It tips up when climbing and nose-dives when falling.
static void rot(float a, float dx, float dy, int *x, int *y) {
    float c = cosf(a), s = sinf(a);
    *x = FLY_X + (int)lroundf(dx * c - dy * s);
    *y = (int)s_y + (int)lroundf(dx * s + dy * c);
}

static void draw_bird(void) {
    float a = s_state == G_READY ? 0 : s_vy / 650.0f;
    if (a < -0.45f) a = -0.45f;
    if (a > 1.3f) a = 1.3f;
    int x0, y0, x1, y1, x2, y2;
    const uint16_t red = RGB565(226, 52, 46), dark = RGB565(150, 28, 30), ink = RGB565(40, 20, 20);
    // crest and tail
    rot(a, -4, -14, &x0, &y0); rot(a, 2, -24, &x1, &y1); rot(a, 6, -12, &x2, &y2);
    gfx_fill_triangle(x0, y0, x1, y1, x2, y2, red);
    rot(a, -14, -4, &x0, &y0); rot(a, -26, -10, &x1, &y1); rot(a, -24, 6, &x2, &y2);
    gfx_fill_triangle(x0, y0, x1, y1, x2, y2, dark);
    // body with a dark outline
    gfx_fill_circle(FLY_X, (int)s_y, FLY_R + 4, ink);
    gfx_fill_circle(FLY_X, (int)s_y, FLY_R + 2, red);
    rot(a, -2, 7, &x0, &y0);
    gfx_fill_circle(x0, y0, 9, RGB565(255, 214, 190));          // belly
    // wing: up just after a flap, else a quick flutter
    bool up = s_flap_t < 0.12f || (s_state == G_READY && fmodf(s_t, 0.3f) < 0.15f);
    rot(a, -10, 0, &x0, &y0); rot(a, 4, 2, &x1, &y1);
    if (up) rot(a, -10, -16, &x2, &y2); else rot(a, -8, 14, &x2, &y2);
    gfx_fill_triangle(x0, y0, x1, y1, x2, y2, dark);
    // face: white cheek, eye, beak
    rot(a, 7, -4, &x0, &y0);
    gfx_fill_circle(x0, y0, 7, RGB565(255, 255, 255));
    rot(a, 9, -4, &x0, &y0);
    gfx_fill_circle(x0, y0, 3, ink);
    rot(a, 13, 0, &x0, &y0); rot(a, 25, 4, &x1, &y1); rot(a, 13, 8, &x2, &y2);
    gfx_fill_triangle(x0, y0, x1, y1, x2, y2, RGB565(255, 150, 30));
}

// Text with a dark outline so it reads over the sky.
static void text_outlined(int cx, int y, const char *s, const font_t *f, uint16_t c) {
    uint16_t o = RGB565(30, 30, 40);
    for (int dy = -3; dy <= 3; dy += 3)
        for (int dx = -3; dx <= 3; dx += 3)
            if (dx || dy) gfx_text_centered(cx + dx, y + dy, s, f, o);
    gfx_text_centered(cx, y, s, f, c);
}

static void draw_frame(void) {
    draw_sky();
    for (int i = 0; i < NCOL; i++) if (s_col[i].x < W && s_col[i].x + COL_W > 0) draw_column(&s_col[i]);
    // ground: grass edge with scrolling stripes, then sand
    gfx_fill_rect(0, GROUND_Y, W, H - GROUND_Y, RGB565(222, 200, 140));
    gfx_fill_rect(0, GROUND_Y, W, 3, RGB565(60, 110, 40));
    int off = (int)fmodf(s_scroll, 20.0f);
    for (int x = -off - 20; x < W; x += 20) {
        gfx_fill_triangle(x, GROUND_Y + 3, x + 10, GROUND_Y + 3, x + 4, GROUND_Y + 13, RGB565(110, 190, 60));
        gfx_fill_triangle(x + 10, GROUND_Y + 3, x + 20, GROUND_Y + 3, x + 14, GROUND_Y + 13, RGB565(90, 170, 50));
    }
    gfx_fill_rect(0, GROUND_Y + 13, W, 3, RGB565(190, 160, 100));
    draw_bird();

    char b[24];
    if (s_state == G_PLAY) {
        snprintf(b, sizeof b, "%d", s_score);
        text_outlined(W / 2, 20, b, &font_huge, RGB565(255, 255, 255));
    } else if (s_state == G_READY) {
        if (s_best) {
            snprintf(b, sizeof b, "Best %d", s_best);
            text_outlined(W / 2, 28, b, &font_body, RGB565(255, 255, 255));
        }
        text_outlined(W / 2, 290, "Tap", &font_large, RGB565(255, 230, 90));
    } else {
        gfx_fill_round_rect(54, 112, 260, 196, 22, RGB565(110, 70, 40));
        gfx_fill_round_rect(60, 118, 248, 184, 18, RGB565(240, 224, 170));
        snprintf(b, sizeof b, "%d", s_score);
        gfx_text_centered(W / 2, 130, b, &font_huge, RGB565(70, 44, 26));
        if (s_new_best && s_score) gfx_text_centered(W / 2, 208, "New best!", &font_large, RGB565(220, 80, 30));
        else {
            snprintf(b, sizeof b, "Best %d", s_best);
            gfx_text_centered(W / 2, 208, b, &font_large, RGB565(130, 100, 70));
        }
        gfx_text_centered(W / 2, 256, "Tap", &font_body, RGB565(60, 130, 200));
    }
}

int main(void) {
    stdio_init_all();
    board_init();
    sys_wait_keys_released();
    s_audio = audio_init();
    if (s_audio) { audio_set_volume(70); audio_play_start(); }
    load_best();
    for (int i = 0; i < NSTAR; i++) {
        s_star_x[i] = (float)rnd(W);
        s_star_y[i] = (uint8_t)rnd(GROUND_Y - 20);
        s_star_b[i] = (uint8_t)rnd(120);
    }
    reset();
    draw_frame();
    gfx_flush();
    amoled_set_brightness(200);

    bool was_down = false;
    uint64_t last = time_us_64();
    absolute_time_t over_at = nil_time;

    while (true) {
        switch (sys_poll()) {
            case SYS_HOME: amoled_set_brightness(0); return_to_launcher(); break;
            case SYS_SCREEN_ON: if (s_state == G_PLAY) reset(); break;
            default: break;
        }
        if (!sys_screen_is_on()) {
            int x, y;
            if (touch_read(&x, &y)) { sys_screen_on(); while (touch_read(&x, &y)) sleep_ms(20); }
            sleep_ms(30);
            last = time_us_64();
            continue;
        }

        int x, y;
        bool down = touch_read(&x, &y);
        if (down && !was_down) {   // act the moment the finger lands
            if (s_state == G_READY) { s_state = G_PLAY; flap(); }
            else if (s_state == G_PLAY) flap();
            else if (time_reached(over_at)) reset();
        }
        was_down = down;

        uint64_t now = time_us_64();
        float dt = (float)(now - last) / 1e6f;
        last = now;
        if (dt > 0.04f) dt = 0.04f;
        gstate_t before = s_state;
        step(dt);
        if (before == G_PLAY && s_state == G_OVER) over_at = make_timeout_time_ms(600);   // no accidental restart

        draw_frame();
        gfx_flush_rect(0, 0, W, GROUND_Y + 8);
    }
}
