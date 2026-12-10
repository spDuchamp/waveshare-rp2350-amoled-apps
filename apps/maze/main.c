// Marble maze. Tilt the board to roll the marble to the green hole.
//
// Mazes are made with the "growing tree" algorithm. It picks the next cell to
// carve from either the newest cell (which behaves like the recursive
// backtracker: long winding corridors, few dead ends, a long solution) or a
// random one (like Prim's: lots of short dead ends, shorter routes). Early
// levels lean random and small; later levels lean newest and get bigger. The
// start and the goal are the two ends of the longest path in the maze (found
// with two breadth-first searches), so the route is always as long as the maze
// allows. From level 3 there are holes off the route that send you back to
// the start, one more each level.
//
// Quick play: it starts straight away, the next maze follows a second after
// you finish, and nothing is scored. The ball moves like a small steel ball:
// it picks up speed fast, rolls on freely and only bounces a little off walls.
// Tap to pause (Resume, or back to level 1). Your level is saved in /maze.cfg.
// BOOT = back, PWR = screen off/on.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "amoled.h"
#include "board.h"
#include "gfx.h"
#include "launcher_api.h"
#include "pico/rand.h"
#include "pico/stdlib.h"
#include "sdcard.h"
#include "syskeys.h"
#include "tilt.h"
#include "touch.h"
#include "ui.h"

#define MAXC 12
#define MAXR 14
#define HDR 44
#define FTR 48                    // keeps the maze clear of the rounded bottom corners
#define SIDE 12                   // margin each side, so the outer walls are never cut off
#define AREA_W (LCD_WIDTH - 2 * SIDE)
#define AREA_H (LCD_HEIGHT - HDR - FTR - 4)
#define CFG "0:/maze.cfg"
#define MAX_TRAPS 12

enum { N = 1, E = 2, S = 4, W = 8 };
#define C_FLOOR RGB565(46, 36, 28)
#define C_WALL  RGB565(214, 190, 150)
#define C_HOLE  RGB565(6, 6, 8)
#define C_GOAL  RGB565(60, 220, 110)

typedef enum { M_PAUSE, M_PLAY, M_WON } mstate_t;

static uint8_t s_open[MAXR][MAXC];
static int s_cols, s_rows, s_c, s_t, s_ox, s_oy;
static int s_sx, s_sy, s_gx, s_gy;            // start and goal cells
static int s_trap_n, s_trap_x[MAX_TRAPS], s_trap_y[MAX_TRAPS];
static int s_level = 1;
static mstate_t s_state = M_PAUSE;
static float s_px, s_py, s_vx, s_vy, s_r;
static bool s_imu;

static uint16_t s_save[72 * 72];
static int s_bx = -1, s_by, s_bs;              // saved box

static const ui_rect_t k_resume = {54, 160, 260, 76}, k_first = {54, 252, 260, 64};

static int rnd(int n) { return (int)(get_rand_32() % (uint32_t)n); }

// ---- level storage --------------------------------------------------------------------
static void load_level(void) {
    FIL f;
    if (!sdcard_mount() || f_open(&f, CFG, FA_READ) != FR_OK) return;
    char b[16] = {0};
    UINT n;
    f_read(&f, b, sizeof b - 1, &n);
    f_close(&f);
    int l = atoi(b);   // older files have best times after the first line: ignored
    if (l >= 1 && l < 1000) s_level = l;
}

static void save_level(void) {
    FIL f;
    if (!sdcard_mount() || f_open(&f, CFG, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return;
    char b[16];
    int len = snprintf(b, sizeof b, "%d\n", s_level);
    UINT n;
    f_write(&f, b, (UINT)len, &n);
    f_close(&f);
}

// ---- generation -------------------------------------------------------------------------
static const int k_dx[4] = {0, 1, 0, -1}, k_dy[4] = {-1, 0, 1, 0};
static const uint8_t k_bit[4] = {N, E, S, W}, k_opp[4] = {S, W, N, E};

static void growing_tree(float p_newest) {
    static uint8_t vis[MAXR][MAXC];
    static uint8_t lx[MAXR * MAXC], ly[MAXR * MAXC];
    memset(s_open, 0, sizeof s_open);
    memset(vis, 0, sizeof vis);
    int n = 0;
    lx[0] = (uint8_t)rnd(s_cols); ly[0] = (uint8_t)rnd(s_rows);
    vis[ly[0]][lx[0]] = 1;
    n = 1;
    while (n > 0) {
        int i = ((float)(get_rand_32() & 0xFFFF) / 65536.0f) < p_newest ? n - 1 : rnd(n);
        int x = lx[i], y = ly[i];
        int dirs[4], nd = 0;
        for (int d = 0; d < 4; d++) {
            int nx = x + k_dx[d], ny = y + k_dy[d];
            if (nx >= 0 && ny >= 0 && nx < s_cols && ny < s_rows && !vis[ny][nx]) dirs[nd++] = d;
        }
        if (!nd) { lx[i] = lx[n - 1]; ly[i] = ly[n - 1]; n--; continue; }
        int d = dirs[rnd(nd)];
        int nx = x + k_dx[d], ny = y + k_dy[d];
        s_open[y][x] |= k_bit[d];
        s_open[ny][nx] |= k_opp[d];
        vis[ny][nx] = 1;
        lx[n] = (uint8_t)nx; ly[n] = (uint8_t)ny; n++;
    }
}

// Breadth-first search from (x, y). Fills dist and parent; returns the farthest cell.
static void bfs(int x0, int y0, int16_t dist[MAXR][MAXC], int8_t par[MAXR][MAXC], int *fx, int *fy) {
    static uint8_t qx[MAXR * MAXC], qy[MAXR * MAXC];
    for (int y = 0; y < s_rows; y++) for (int x = 0; x < s_cols; x++) dist[y][x] = -1;
    int h = 0, t = 0;
    qx[t] = (uint8_t)x0; qy[t++] = (uint8_t)y0;
    dist[y0][x0] = 0; par[y0][x0] = -1;
    *fx = x0; *fy = y0;
    while (h < t) {
        int x = qx[h], y = qy[h++];
        if (dist[y][x] > dist[*fy][*fx]) { *fx = x; *fy = y; }
        for (int d = 0; d < 4; d++) {
            if (!(s_open[y][x] & k_bit[d])) continue;
            int nx = x + k_dx[d], ny = y + k_dy[d];
            if (dist[ny][nx] >= 0) continue;
            dist[ny][nx] = (int16_t)(dist[y][x] + 1);
            par[ny][nx] = (int8_t)d;
            qx[t] = (uint8_t)nx; qy[t++] = (uint8_t)ny;
        }
    }
}

static void make_level(void) {
    int lv = s_level;
    s_cols = 4 + lv;
    if (s_cols > MAXC) s_cols = MAXC;
    s_rows = s_cols * AREA_H / AREA_W;
    if (s_rows > MAXR) s_rows = MAXR;
    // leave room for the outer walls' thickness too
    int cw = (AREA_W - 8) / s_cols, ch = (AREA_H - 8) / s_rows;
    s_c = cw < ch ? cw : ch;
    s_t = s_c / 8 < 4 ? 4 : s_c / 8;
    s_ox = (LCD_WIDTH - s_cols * s_c) / 2;
    s_oy = HDR + 2 + (AREA_H - s_rows * s_c) / 2;
    s_r = s_c * 0.27f;

    float p = 0.25f + 0.12f * (float)(lv - 1);
    if (p > 1.0f) p = 1.0f;
    growing_tree(p);

    static int16_t dist[MAXR][MAXC];
    static int8_t par[MAXR][MAXC];
    int ax, ay, bx, by;
    bfs(0, 0, dist, par, &ax, &ay);
    bfs(ax, ay, dist, par, &bx, &by);   // ax,ay to bx,by is the longest path
    s_sx = ax; s_sy = ay; s_gx = bx; s_gy = by;

    // mark the route
    static uint8_t on_path[MAXR][MAXC];
    memset(on_path, 0, sizeof on_path);
    for (int x = bx, y = by;;) {
        on_path[y][x] = 1;
        int d = par[y][x];
        if (d < 0) break;
        x -= k_dx[d]; y -= k_dy[d];
    }

    // holes: dead ends off the route first, then other cells next to the route
    s_trap_n = 0;
    int want = lv >= 3 ? lv - 2 : 0;
    if (want > MAX_TRAPS) want = MAX_TRAPS;
    for (int pass = 0; pass < 2 && s_trap_n < want; pass++) {
        for (int tries = 0; tries < 400 && s_trap_n < want; tries++) {
            int x = rnd(s_cols), y = rnd(s_rows);
            if (on_path[y][x] || dist[y][x] < 2) continue;
            int opens = 0, near_path = 0;
            for (int d = 0; d < 4; d++)
                if (s_open[y][x] & k_bit[d]) { opens++; if (on_path[y + k_dy[d]][x + k_dx[d]]) near_path = 1; }
            if (pass == 0 ? opens != 1 : !near_path) continue;
            bool dup = false;
            for (int i = 0; i < s_trap_n; i++) if (s_trap_x[i] == x && s_trap_y[i] == y) dup = true;
            if (dup) continue;
            s_trap_x[s_trap_n] = x; s_trap_y[s_trap_n] = y; s_trap_n++;
        }
    }
}

// ---- drawing ------------------------------------------------------------------------------
static void cell_center(int x, int y, float *cx, float *cy) {
    *cx = s_ox + x * s_c + s_c / 2.0f;
    *cy = s_oy + y * s_c + s_c / 2.0f;
}

static void draw_header(void) {
    char a[16];
    gfx_fill_rect(0, 0, LCD_WIDTH, HDR, UI_BG);
    snprintf(a, sizeof a, "Level %d", s_level);
    gfx_text_centered(LCD_WIDTH / 2, 6, a, &font_large, UI_DIM);
    gfx_flush_rect(0, 0, LCD_WIDTH, HDR);
}

static void draw_hole(int x, int y, uint16_t ring) {
    float cx, cy;
    cell_center(x, y, &cx, &cy);
    int r = (int)(s_c * 0.32f);
    gfx_fill_circle((int)cx, (int)cy, r + 2, ring);
    gfx_fill_circle((int)cx, (int)cy, r - 1, C_HOLE);
}

static void draw_maze(void) {
    gfx_fill_rect(0, HDR, LCD_WIDTH, LCD_HEIGHT - HDR - FTR, UI_BG);
    gfx_fill_rect(s_ox, s_oy, s_cols * s_c, s_rows * s_c, C_FLOOR);
    for (int i = 0; i < s_trap_n; i++) draw_hole(s_trap_x[i], s_trap_y[i], RGB565(90, 70, 50));
    draw_hole(s_gx, s_gy, C_GOAL);
    float sx, sy;
    cell_center(s_sx, s_sy, &sx, &sy);
    gfx_round_rect_outline((int)sx - s_c / 3, (int)sy - s_c / 3, 2 * (s_c / 3), 2 * (s_c / 3), 6, 2, RGB565(90, 76, 60));
    int h = s_t / 2;
    for (int y = 0; y < s_rows; y++) {
        for (int x = 0; x < s_cols; x++) {
            int x0 = s_ox + x * s_c, y0 = s_oy + y * s_c;
            uint8_t o = s_open[y][x];
            if (!(o & N)) gfx_fill_rect(x0 - h, y0 - h, s_c + s_t, s_t, C_WALL);
            if (!(o & W)) gfx_fill_rect(x0 - h, y0 - h, s_t, s_c + s_t, C_WALL);
            if (!(o & S)) gfx_fill_rect(x0 - h, y0 + s_c - h, s_c + s_t, s_t, C_WALL);
            if (!(o & E)) gfx_fill_rect(x0 + s_c - h, y0 - h, s_t, s_c + s_t, C_WALL);
        }
    }
    s_bx = -1;   // nothing saved under the marble any more
    gfx_flush_rect(0, HDR, LCD_WIDTH, LCD_HEIGHT - HDR - FTR);
}

static void box_copy(bool save) {
    for (int j = 0; j < s_bs; j++) {
        int y = s_by + j;
        if (y < 0 || y >= LCD_HEIGHT) continue;
        for (int i = 0; i < s_bs; i++) {
            int x = s_bx + i;
            if (x < 0 || x >= LCD_WIDTH) continue;
            if (save) s_save[j * s_bs + i] = gfx_fb[y * LCD_WIDTH + x];
            else gfx_fb[y * LCD_WIDTH + x] = s_save[j * s_bs + i];
        }
    }
}

static void draw_marble(void) {
    int ox = s_bx, oy = s_by, os = s_bs;
    bool had = s_bx >= 0;
    if (had) box_copy(false);   // put the background back
    int r = (int)s_r;
    s_bs = 2 * r + 8;
    s_bx = (int)s_px - r - 3;
    s_by = (int)s_py - r - 3;
    box_copy(true);
    // Drawn pixel by pixel from the saved background, and never over a wall
    // pixel: a soft shadow on the floor, then a shaded steel ball.
    const uint16_t wall = (uint16_t)((C_WALL >> 8) | (C_WALL << 8));
    float rr = s_r - 0.5f;
    for (int j = 0; j < s_bs; j++) {
        int y = s_by + j;
        if (y < 0 || y >= LCD_HEIGHT) continue;
        for (int i = 0; i < s_bs; i++) {
            int x = s_bx + i;
            if (x < 0 || x >= LCD_WIDTH) continue;
            uint16_t bg = s_save[j * s_bs + i];
            if (bg == wall) continue;
            float dx = x + 0.5f - s_px, dy = y + 0.5f - s_py, d2 = dx * dx + dy * dy;
            if (d2 < rr * rr) {
                float nx = dx / rr, ny = dy / rr, nz = sqrtf(fmaxf(0.0f, 1.0f - (nx * nx + ny * ny)));
                float l = fmaxf(0.0f, -0.45f * nx - 0.55f * ny + 0.70f * nz);
                float spec = powf(l, 24.0f), k = 0.28f + 0.8f * l;
                int cr = (int)(165 * k + 255 * spec), cg = (int)(175 * k + 255 * spec), cb = (int)(195 * k + 255 * spec);
                uint16_t c = RGB565(cr > 255 ? 255 : cr, cg > 255 ? 255 : cg, cb > 255 ? 255 : cb);
                gfx_fb[y * LCD_WIDTH + x] = (uint16_t)((c >> 8) | (c << 8));
            } else {
                float sx = dx - 1.5f, sy = dy - 2.5f;                  // shadow, down and right
                if (sx * sx + sy * sy < rr * rr) {
                    uint16_t c = (uint16_t)((bg >> 8) | (bg << 8));
                    c = (uint16_t)(((c >> 1) & 0x7BEF));               // half as bright
                    gfx_fb[y * LCD_WIDTH + x] = (uint16_t)((c >> 8) | (c << 8));
                }
            }
        }
    }
    int x0 = s_bx, y0 = s_by, x1 = s_bx + s_bs, y1 = s_by + s_bs;
    if (had) {
        if (ox < x0) x0 = ox;
        if (oy < y0) y0 = oy;
        if (ox + os > x1) x1 = ox + os;
        if (oy + os > y1) y1 = oy + os;
    }
    gfx_flush_rect(x0, y0, x1 - x0, y1 - y0);
}

// Pause panel: Resume, and from level 2 a way back to level 1.
static void pause_panel(void) {
    int h = s_level > 1 ? 188 : 108;
    gfx_fill_round_rect(34, 144, 300, h, 24, RGB565(30, 34, 46));
    ui_button(k_resume, s_imu ? "Resume" : "No motion sensor", &font_large, s_imu ? RGB565(30, 120, 64) : UI_BTN, UI_TEXT);
    if (s_level > 1) ui_button(k_first, "New Game", &font_body, UI_BTN, UI_TEXT);
    s_bx = -1;
    gfx_flush_rect(34, 144, 300, h);
}

// ---- play ------------------------------------------------------------------------------------
static void to_start(void) {
    cell_center(s_sx, s_sy, &s_px, &s_py);
    s_vx = s_vy = 0;
}

static void new_maze(void) {
    make_level();
    draw_header();
    draw_maze();
    to_start();
    draw_marble();
}

static void pause(void) {
    s_state = M_PAUSE;
    draw_maze();
    draw_marble();
    pause_panel();
}

static void resume(void) {
    draw_maze();
    draw_marble();
    s_state = M_PLAY;
}
static void collide_rect(float rx, float ry, float rw, float rh) {
    float cx = s_px < rx ? rx : (s_px > rx + rw ? rx + rw : s_px);
    float cy = s_py < ry ? ry : (s_py > ry + rh ? ry + rh : s_py);
    float dx = s_px - cx, dy = s_py - cy, d2 = dx * dx + dy * dy;
    if (d2 >= s_r * s_r) return;
    float nx, ny, pen;
    if (d2 > 1e-6f) {
        float d = sqrtf(d2);
        nx = dx / d; ny = dy / d; pen = s_r - d;
    } else {   // centre inside the wall: push out the short way
        float l = s_px - rx, r = rx + rw - s_px, t = s_py - ry, b = ry + rh - s_py;
        float m = fminf(fminf(l, r), fminf(t, b));
        nx = m == l ? -1.f : m == r ? 1.f : 0.f;
        ny = m == t ? -1.f : m == b ? 1.f : 0.f;
        pen = m + s_r;
    }
    s_px += nx * pen; s_py += ny * pen;
    float vn = s_vx * nx + s_vy * ny;
    if (vn < 0) {
        s_vx -= 1.25f * vn * nx; s_vy -= 1.25f * vn * ny;          // bounce back a quarter, no drag along the wall
    }
}

static void collide(void) {
    int ci = (int)((s_px - s_ox) / s_c), cj = (int)((s_py - s_oy) / s_c);
    float h = s_t / 2.0f;
    for (int y = cj - 1; y <= cj + 1; y++) {
        for (int x = ci - 1; x <= ci + 1; x++) {
            if (x < 0 || y < 0 || x >= s_cols || y >= s_rows) continue;
            float x0 = s_ox + x * s_c, y0 = s_oy + y * s_c;
            uint8_t o = s_open[y][x];
            if (!(o & N)) collide_rect(x0 - h, y0 - h, s_c + s_t, s_t);
            if (!(o & W)) collide_rect(x0 - h, y0 - h, s_t, s_c + s_t);
            if (!(o & S)) collide_rect(x0 - h, y0 + s_c - h, s_c + s_t, s_t);
            if (!(o & E)) collide_rect(x0 + s_c - h, y0 - h, s_t, s_c + s_t);
        }
    }
}

static bool over_hole(int x, int y, float frac) {
    float cx, cy;
    cell_center(x, y, &cx, &cy);
    float dx = s_px - cx, dy = s_py - cy;
    return dx * dx + dy * dy < (s_c * frac) * (s_c * frac);
}

// ---- dropping into a hole ------------------------------------------------------------------
// Like a putt: the ball keeps some of its speed, curls in over the lip towards
// the middle, rattles a little, then drops, getting smaller and darker as it
// goes down, with the rim of the hole hiding the part that is below it.
#define SINK_MAX 124
static uint16_t s_sink_save[SINK_MAX * SINK_MAX];

static void shade_ball(float bx, float by, float r, float dark, float hcx, float hcy, float hr, bool clip,
                       int x0, int y0, int w, int h) {
    for (int y = y0; y < y0 + h; y++) {
        if (y < 0 || y >= LCD_HEIGHT) continue;
        for (int x = x0; x < x0 + w; x++) {
            if (x < 0 || x >= LCD_WIDTH) continue;
            float dx = x + 0.5f - bx, dy = y + 0.5f - by, d2 = dx * dx + dy * dy;
            if (d2 >= r * r) continue;
            if (clip) {   // below the rim: only what shows through the hole
                float hx = x + 0.5f - hcx, hy = y + 0.5f - hcy;
                if (hx * hx + hy * hy >= hr * hr) continue;
            }
            float nx = dx / r, ny = dy / r, nz = sqrtf(1.0f - (nx * nx + ny * ny));
            float l = -0.45f * nx - 0.55f * ny + 0.70f * nz;           // light from the top left
            if (l < 0) l = 0;
            float spec = powf(l, 24.0f);
            float k = (0.25f + 0.8f * l) * (1.0f - dark);
            int cr = (int)(170 * k + 255 * spec * (1 - dark)), cg = (int)(180 * k + 255 * spec * (1 - dark)),
                cb = (int)(200 * k + 255 * spec * (1 - dark));
            cr = cr > 255 ? 255 : cr; cg = cg > 255 ? 255 : cg; cb = cb > 255 ? 255 : cb;
            uint16_t c = RGB565(cr, cg, cb);
            gfx_fb[y * LCD_WIDTH + x] = (uint16_t)((c >> 8) | (c << 8));
        }
    }
}

static void sink(int hx, int hy) {
    if (s_bx >= 0) { box_copy(false); s_bx = -1; }   // take the old ball off
    float cx, cy;
    cell_center(hx, hy, &cx, &cy);
    float hr = s_c * 0.32f - 1, r0 = s_r;
    int half = (int)(s_c / 2 + r0 + 4);
    if (2 * half > SINK_MAX) half = SINK_MAX / 2;
    int rx = (int)cx - half, ry = (int)cy - half, rw = 2 * half;
    for (int j = 0; j < rw; j++)
        for (int i = 0; i < rw; i++) {
            int x = rx + i, y = ry + j;
            s_sink_save[j * rw + i] = (x >= 0 && y >= 0 && x < LCD_WIDTH && y < LCD_HEIGHT) ? gfx_fb[y * LCD_WIDTH + x] : 0;
        }
    float px = s_px, py = s_py, vx = s_vx, vy = s_vy;
    const float T = 0.45f;
    uint64_t t0 = time_us_64(), last = t0;
    while (true) {
        uint64_t now = time_us_64();
        float t = (float)(now - t0) / 1e6f, dt = (float)(now - last) / 1e6f;
        last = now;
        if (t > T) break;
        // pulled into the cup: a stiff spring to the middle with damping
        vx += (cx - px) * 900.0f * dt; vy += (cy - py) * 900.0f * dt;
        float damp = 1.0f - 9.0f * dt;
        if (damp < 0) damp = 0;
        vx *= damp; vy *= damp;
        px += vx * dt; py += vy * dt;
        float u = t / T, depth = u * u;
        float r = r0 * (1.0f - 0.5f * depth);
        for (int j = 0; j < rw; j++)
            for (int i = 0; i < rw; i++) {
                int x = rx + i, y = ry + j;
                if (x >= 0 && y >= 0 && x < LCD_WIDTH && y < LCD_HEIGHT) gfx_fb[y * LCD_WIDTH + x] = s_sink_save[j * rw + i];
            }
        shade_ball(px, py, r, 0.85f * depth, cx, cy, hr, u > 0.15f, rx, ry, rw, rw);
        gfx_flush_rect(rx < 0 ? 0 : rx, ry, rw, rw);
        sleep_ms(8);
    }
    for (int j = 0; j < rw; j++)   // gone
        for (int i = 0; i < rw; i++) {
            int x = rx + i, y = ry + j;
            if (x >= 0 && y >= 0 && x < LCD_WIDTH && y < LCD_HEIGHT) gfx_fb[y * LCD_WIDTH + x] = s_sink_save[j * rw + i];
        }
    gfx_flush_rect(rx < 0 ? 0 : rx, ry, rw, rw);
}

static void physics(float dt) {
    float gx = 0, gy = 0;
    if (s_imu) tilt_read(&gx, &gy);
    // A rolling steel ball: strong pull from the slightest tilt, very little
    // rolling resistance, and walls take most of the speed out of a bounce.
    const float A = 4800.0f;   // px/s^2 per g of tilt
    s_vx += gx * A * dt;
    s_vy += gy * A * dt;
    float damp = 1.0f - 0.35f * dt;
    s_vx *= damp; s_vy *= damp;
    float sp = sqrtf(s_vx * s_vx + s_vy * s_vy), max = 1600.0f;
    if (sp > max) { s_vx *= max / sp; s_vy *= max / sp; sp = max; }
    int steps = (int)(sp * dt / (s_r * 0.4f)) + 1;
    for (int i = 0; i < steps; i++) {
        s_px += s_vx * dt / steps;
        s_py += s_vy * dt / steps;
        collide();
    }
}

int main(void) {
    stdio_init_all();
    board_init();
    sys_wait_keys_released();
    s_imu = qmi8658_init();
    if (sdcard_mount()) tilt_load_calibration();
    load_level();
    gfx_fill_rect(0, 0, LCD_WIDTH, LCD_HEIGHT, UI_BG);
    gfx_flush();
    new_maze();
    if (s_imu) s_state = M_PLAY; else pause();
    amoled_set_brightness(200);

    bool was_down = false;
    int sx = 0, sy = 0;
    uint64_t last = time_us_64();
    absolute_time_t won_at = nil_time;

    while (true) {
        switch (sys_poll()) {
            case SYS_HOME: amoled_set_brightness(0); return_to_launcher(); break;
            case SYS_SCREEN_ON: if (s_state == M_PLAY) pause(); break;
            default: break;
        }
        if (!sys_screen_is_on()) {
            int x, y;
            if (touch_read(&x, &y)) { sys_screen_on(); if (s_state == M_PLAY) pause(); while (touch_read(&x, &y)) sleep_ms(20); }
            sleep_ms(30);
            last = time_us_64();
            continue;
        }

        int x = 0, y = 0;
        bool down = touch_read(&x, &y);
        if (down && !was_down) {
            sx = x; sy = y;
            if (s_state == M_PLAY) pause();   // pause as soon as the finger lands
        } else if (!down && was_down && s_state == M_PAUSE) {
            if (s_imu && ui_hit(k_resume, sx, sy)) resume();
            else if (s_level > 1 && ui_hit(k_first, sx, sy)) {
                s_level = 1; save_level(); new_maze();
                if (s_imu) s_state = M_PLAY;
            }
        }
        was_down = down;

        uint64_t now = time_us_64();
        float dt = (float)(now - last) / 1e6f;
        last = now;
        if (dt > 0.03f) dt = 0.03f;

        if (s_state == M_WON && time_reached(won_at)) {   // straight into the next maze
            new_maze();
            s_state = M_PLAY;
            last = time_us_64();
        }
        if (s_state == M_PLAY) {
            physics(dt);
            for (int i = 0; i < s_trap_n; i++) {
                if (over_hole(s_trap_x[i], s_trap_y[i], 0.24f)) {   // fell in: back to the start
                    sink(s_trap_x[i], s_trap_y[i]);
                    draw_hole(s_trap_x[i], s_trap_y[i], UI_BAD);
                    gfx_flush_rect(s_ox + s_trap_x[i] * s_c, s_oy + s_trap_y[i] * s_c, s_c, s_c);
                    sleep_ms(200);
                    draw_maze();
                    to_start();
                    last = time_us_64();
                    break;
                }
            }
            if (s_state == M_PLAY && over_hole(s_gx, s_gy, 0.26f)) {
                s_state = M_WON;
                sink(s_gx, s_gy);
                draw_hole(s_gx, s_gy, RGB565(140, 255, 170));   // the goal lights up
                gfx_flush_rect(s_ox + s_gx * s_c, s_oy + s_gy * s_c, s_c, s_c);
                s_level++;
                save_level();
                won_at = make_timeout_time_ms(600);   // about a second with the drop
            } else if (s_state == M_PLAY) {
                draw_marble();
            }
        }
        sleep_ms(2);
    }
}
