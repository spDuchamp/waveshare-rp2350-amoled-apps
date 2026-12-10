// Snake, steered by tilting the board: the snake heads downhill. Eat the red
// dots to grow; don't hit the walls or yourself. It speeds up as it grows.
// Flat, screen up, is level (using the Level app's calibration if saved).
// The best score is saved in /snake.cfg. BOOT = back, PWR = screen off/on.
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

#define COLS 16
#define ROWS 17
#define CELL 23
#define OX 0
#define OY 56
#define MAXLEN (COLS * ROWS)
#define TILT_MIN 0.15f      // about 9 degrees before it turns
#define CFG "0:/snake.cfg"

typedef enum { G_READY, G_PLAY, G_OVER } gstate_t;

static uint8_t s_x[MAXLEN], s_y[MAXLEN];   // ring buffer, s_head is the newest
static int s_head, s_len;
static int s_dx = 1, s_dy = 0, s_fx, s_fy;
static int s_score, s_best;
static gstate_t s_state = G_READY;
static uint8_t s_occ[ROWS][COLS];
static bool s_imu;

#define C_FIELD RGB565(14, 20, 16)
#define C_BODY  RGB565(70, 200, 100)
#define C_HEAD  RGB565(150, 240, 160)
#define C_FOOD  RGB565(240, 70, 60)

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

static void cell(int cx, int cy, uint16_t c, bool round) {
    int x = OX + cx * CELL, y = OY + cy * CELL;
    gfx_fill_rect(x, y, CELL, CELL, C_FIELD);
    if (round) gfx_fill_circle(x + CELL / 2, y + CELL / 2, CELL / 2 - 2, c);
    else gfx_fill_round_rect(x + 1, y + 1, CELL - 2, CELL - 2, 6, c);
    gfx_flush_rect(x, y, CELL, CELL);
}

static void draw_header(void) {
    char a[24], b[24];
    gfx_fill_rect(0, 0, LCD_WIDTH, OY, UI_BG);
    snprintf(a, sizeof a, "Score %d", s_score);
    snprintf(b, sizeof b, "Best %d", s_best);
    gfx_text(16, 12, a, &font_large, UI_TEXT);
    gfx_text_right(LCD_WIDTH - 16, 18, b, &font_body, UI_DIM);
    gfx_flush_rect(0, 0, LCD_WIDTH, OY);
}

static void place_food(void) {
    int free = COLS * ROWS - s_len;
    if (free <= 0) return;
    int k = (int)(get_rand_32() % (uint32_t)free);
    for (int y = 0; y < ROWS; y++)
        for (int x = 0; x < COLS; x++)
            if (!s_occ[y][x] && k-- == 0) { s_fx = x; s_fy = y; cell(x, y, C_FOOD, true); return; }
}

static void panel(const char *l1, const char *l2, const char *l3) {
    gfx_fill_round_rect(34, 150, 300, 170, 24, RGB565(30, 34, 46));
    gfx_text_centered(LCD_WIDTH / 2, 170, l1, &font_large, UI_TEXT);
    if (l2) gfx_text_centered(LCD_WIDTH / 2, 226, l2, &font_body, UI_DIM);
    if (l3) gfx_text_centered(LCD_WIDTH / 2, 266, l3, &font_body, UI_ACCENT);
    gfx_flush_rect(34, 150, 300, 170);
}

static void draw_field(void) {
    gfx_fill_rect(OX, OY, COLS * CELL, ROWS * CELL, C_FIELD);
    gfx_flush_rect(0, OY, LCD_WIDTH, LCD_HEIGHT - OY);
}

static void new_game(void) {
    memset(s_occ, 0, sizeof s_occ);
    s_len = 3; s_head = 2; s_score = 0;
    s_dx = 1; s_dy = 0;
    for (int i = 0; i < 3; i++) { s_x[i] = (uint8_t)(3 + i); s_y[i] = ROWS / 2; s_occ[ROWS / 2][3 + i] = 1; }
    draw_header();
    draw_field();
    for (int i = 0; i < 3; i++) cell(s_x[i], s_y[i], i == 2 ? C_HEAD : C_BODY, false);
    place_food();
    s_state = G_PLAY;
}

static void game_over(void) {
    s_state = G_OVER;
    if (s_score > s_best) { s_best = s_score; save_best(); draw_header(); }
    char b[32];
    snprintf(b, sizeof b, "Score %d", s_score);
    panel("Game over", b, "Tap to play again");
}

static void step(void) {
    float gx = 0, gy = 0;
    if (s_imu && tilt_read(&gx, &gy)) {
        // turn toward the steepest downhill direction, never straight back
        if (fabsf(gx) > fabsf(gy) && fabsf(gx) > TILT_MIN) {
            int d = gx > 0 ? 1 : -1;
            if (s_dx != -d) { s_dx = d; s_dy = 0; }
        } else if (fabsf(gy) > TILT_MIN) {
            int d = gy > 0 ? 1 : -1;
            if (s_dy != -d) { s_dy = d; s_dx = 0; }
        }
    }
    int nx = s_x[s_head] + s_dx, ny = s_y[s_head] + s_dy;
    if (nx < 0 || ny < 0 || nx >= COLS || ny >= ROWS) { game_over(); return; }
    bool eat = nx == s_fx && ny == s_fy;
    int tail = (s_head - s_len + 1 + MAXLEN) % MAXLEN;
    if (!eat) {   // the tail moves away first, so following it is allowed
        s_occ[s_y[tail]][s_x[tail]] = 0;
    }
    if (s_occ[ny][nx]) { game_over(); return; }
    if (!eat) cell(s_x[tail], s_y[tail], C_FIELD, false);
    cell(s_x[s_head], s_y[s_head], C_BODY, false);
    s_head = (s_head + 1) % MAXLEN;
    s_x[s_head] = (uint8_t)nx; s_y[s_head] = (uint8_t)ny;
    s_occ[ny][nx] = 1;
    cell(nx, ny, C_HEAD, false);
    if (eat) {
        s_len++;
        s_score++;
        draw_header();
        place_food();
    }
}

int main(void) {
    stdio_init_all();
    board_init();
    sys_wait_keys_released();
    s_imu = qmi8658_init();
    if (sdcard_mount()) tilt_load_calibration();
    load_best();
    gfx_fill_rect(0, 0, LCD_WIDTH, LCD_HEIGHT, UI_BG);
    gfx_flush();
    draw_header();
    draw_field();
    panel("Snake", s_imu ? "Tilt to steer" : "Motion sensor not found", "Tap to start");
    amoled_set_brightness(200);

    bool was_down = false;
    absolute_time_t next = get_absolute_time();
    while (true) {
        switch (sys_poll()) {
            case SYS_HOME: amoled_set_brightness(0); return_to_launcher(); break;
            case SYS_SCREEN_ON:
                if (s_state == G_PLAY) { s_state = G_OVER; panel("Paused", NULL, "Tap to play again"); }
                break;
            case SYS_SCREEN_OFF:
                break;
            default: break;
        }
        if (!sys_screen_is_on()) {
            int x, y;
            if (touch_read(&x, &y)) { sys_screen_on(); while (touch_read(&x, &y)) sleep_ms(20); }
            sleep_ms(30);
            continue;
        }
        int x, y;
        bool down = touch_read(&x, &y);
        if (down && !was_down && s_state != G_PLAY && s_imu) { new_game(); next = make_timeout_time_ms(400); }
        was_down = down;

        if (s_state == G_PLAY && time_reached(next)) {
            int ms = 230 - s_len * 5;
            if (ms < 75) ms = 75;
            next = make_timeout_time_ms((uint32_t)ms);
            step();
        }
        sleep_ms(5);
    }
}
