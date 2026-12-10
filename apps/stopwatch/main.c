// Stopwatch with laps. Start/Stop on the right, Lap/Reset on the left.
// Keeps running with the screen off. Drag the lap list to scroll.
// BOOT = back to the launcher, PWR = screen off/on.
#include <stdio.h>
#include <stdlib.h>

#include "amoled.h"
#include "board.h"
#include "gfx.h"
#include "launcher_api.h"
#include "pico/stdlib.h"
#include "syskeys.h"
#include "touch.h"
#include "ui.h"

#define MAX_LAPS 99
#define LAP_Y    290
#define LAP_ROW  44

static bool s_running;
static uint64_t s_start_us, s_acc_us;          // elapsed = acc + (now - start) while running
static uint64_t s_laps[MAX_LAPS];               // total time at each lap
static int s_lap_count, s_scroll;

static const ui_rect_t k_left = {12, 186, 166, 84}, k_right = {190, 186, 166, 84};

static uint64_t elapsed(void) { return s_acc_us + (s_running ? time_us_64() - s_start_us : 0); }

static void fmt(uint64_t us, char *b, size_t n) {
    uint32_t cs = (uint32_t)(us / 10000), s = cs / 100, m = s / 60;
    if (m >= 60) snprintf(b, n, "%lu:%02lu:%02lu", (unsigned long)(m / 60), (unsigned long)(m % 60), (unsigned long)(s % 60));
    else snprintf(b, n, "%02lu:%02lu.%02lu", (unsigned long)m, (unsigned long)(s % 60), (unsigned long)(cs % 100));
}

static void draw_time(void) {
    char b[24];
    fmt(elapsed(), b, sizeof b);
    gfx_fill_rect(0, 80, LCD_WIDTH, 84, UI_BG);
    gfx_text_centered(LCD_WIDTH / 2, 86, b, &font_huge, s_running ? UI_TEXT : (s_acc_us ? UI_WARN : UI_DIM));
    gfx_flush_rect(0, 80, LCD_WIDTH, 84);
}

static void draw_buttons(int pressed) {
    const char *l = s_running ? "Lap" : "Reset";
    bool l_on = s_running || s_acc_us > 0;
    ui_button(k_left, l, &font_large, pressed == 0 ? UI_BTN_HI : UI_BTN, l_on ? UI_TEXT : RGB565(90, 96, 112));
    ui_button(k_right, s_running ? "Stop" : "Start", &font_large,
              pressed == 1 ? UI_BTN_HI : (s_running ? UI_RED_BTN : RGB565(30, 120, 64)), UI_TEXT);
    gfx_flush_rect(0, 186, LCD_WIDTH, 84);
}

static void draw_laps(void) {
    gfx_fill_rect(0, LAP_Y, LCD_WIDTH, LCD_HEIGHT - LAP_Y, UI_BG);
    gfx_set_target(&gfx_fb[LAP_Y * LCD_WIDTH], LCD_WIDTH, LCD_HEIGHT - LAP_Y);   // clip to the list
    gfx_set_origin(0, LAP_Y);
    // newest first
    for (int k = 0; k < s_lap_count; k++) {
        int i = s_lap_count - 1 - k;
        int y = LAP_Y + 4 + k * LAP_ROW - s_scroll;
        if (y + LAP_ROW < LAP_Y || y > LCD_HEIGHT) continue;
        char a[12], t1[24], t2[24];
        snprintf(a, sizeof a, "Lap %d", i + 1);
        fmt(s_laps[i] - (i ? s_laps[i - 1] : 0), t1, sizeof t1);
        fmt(s_laps[i], t2, sizeof t2);
        gfx_fill_round_rect(12, y, LCD_WIDTH - 24, LAP_ROW - 6, 12, UI_PANEL);
        gfx_text(26, y + 4, a, &font_body, UI_DIM);
        gfx_text_right(250, y + 4, t1, &font_body, UI_TEXT);
        gfx_text_right(LCD_WIDTH - 24, y + 8, t2, &font_small, UI_DIM);
    }
    gfx_reset_target();
    gfx_flush_rect(0, LAP_Y, LCD_WIDTH, LCD_HEIGHT - LAP_Y);
}

static void draw_all(void) {
    gfx_fill_rect(0, 0, LCD_WIDTH, LCD_HEIGHT, UI_BG);
    gfx_text(24, 20, "Stopwatch", &font_large, UI_TEXT);
    gfx_flush();
    draw_time();
    draw_buttons(-1);
    draw_laps();
}

int main(void) {
    stdio_init_all();
    board_init();
    sys_wait_keys_released();
    draw_all();
    amoled_set_brightness(200);

    bool was_down = false;
    int pressed = -1, sy = 0, last_y = 0;
    bool dragging = false;
    absolute_time_t next = get_absolute_time();

    while (true) {
        switch (sys_poll()) {
            case SYS_HOME: amoled_set_brightness(0); return_to_launcher(); break;
            case SYS_SCREEN_ON: draw_all(); break;
            default: break;
        }
        if (!sys_screen_is_on()) {
            int x, y;
            if (touch_read(&x, &y)) { sys_screen_on(); draw_all(); while (touch_read(&x, &y)) sleep_ms(20); }
            sleep_ms(30);
            continue;
        }
        if (s_running && time_reached(next)) { next = make_timeout_time_ms(33); draw_time(); }

        int x = 0, y = 0;
        bool down = touch_read(&x, &y);
        if (down && !was_down) {
            sy = last_y = y; dragging = false; pressed = -1;
            if (ui_hit(k_left, x, y)) pressed = 0;
            else if (ui_hit(k_right, x, y)) pressed = 1;
            if (pressed >= 0) draw_buttons(pressed);
        } else if (down && pressed < 0 && sy >= LAP_Y) {
            if (abs(y - sy) > 10) dragging = true;
            if (dragging && y != last_y) {
                int max = s_lap_count * LAP_ROW - (LCD_HEIGHT - LAP_Y) + 8;
                s_scroll -= y - last_y;
                if (s_scroll > max) s_scroll = max;
                if (s_scroll < 0) s_scroll = 0;
                last_y = y;
                draw_laps();
            }
        } else if (!down && was_down && pressed >= 0) {
            if (pressed == 1) {
                if (s_running) { s_acc_us = elapsed(); s_running = false; }
                else { s_start_us = time_us_64(); s_running = true; }
            } else if (s_running) {
                if (s_lap_count < MAX_LAPS) s_laps[s_lap_count++] = elapsed();
                s_scroll = 0;
                draw_laps();
            } else {
                s_acc_us = 0; s_lap_count = 0; s_scroll = 0;
                draw_laps();
            }
            draw_buttons(-1);
            draw_time();
            pressed = -1;
        }
        was_down = down;
        sleep_ms(8);
    }
}
