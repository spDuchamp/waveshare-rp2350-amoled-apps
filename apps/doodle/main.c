// Doodle: finger painting on the whole screen.
//
// Swipe up from the bottom edge for the tools: colours, brush sizes, Undo,
// Clear (asks first) and Save. Tap the drawing above the tools, swipe them
// down or press BOOT to hide them again.
//
// Saved drawings go to /doodles on the TF card as 24-bit BMP files named by
// date and time, e.g. /doodles/20261209154207.bmp. The Gallery app shows them.
//
// Undo replays the strokes you drew, minus the last one. Strokes are kept in a
// list (about 24 000 points). When it fills up, the drawing so far is stored on
// the TF card as the new starting point and undo carries on from there.
// BOOT = hide tools / back to the launcher, PWR = screen off/on, hold PWR = off.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "amoled.h"
#include "board.h"
#include "gfx.h"
#include "launcher_api.h"
#include "pcf85063.h"
#include "pico/stdlib.h"
#include "sdcard.h"
#include "syskeys.h"
#include "touch.h"
#include "ui.h"

#define EDGE_Y     410             // touches starting below this can open the tools
#define SHEET_Y    128
#define SHEET_H    (LCD_HEIGHT - SHEET_Y)
#define STRIP_H    16
#define DOODLE_DIR "0:/doodles"
#define BASE_PATH  "0:/doodles/.undo_base"
#define LOG_N      24576
#define LOG_HDR    0x80000000u

static const uint16_t k_colors[10] = {
    RGB565(255, 255, 255), RGB565(240, 60, 50),  RGB565(255, 150, 30), RGB565(255, 225, 40),
    RGB565(70, 210, 90),   RGB565(40, 210, 230), RGB565(60, 120, 255), RGB565(160, 90, 240),
    RGB565(255, 120, 190), RGB565(0, 0, 0),
};
static const int k_sizes[4] = {3, 6, 11, 20};

static int s_color = 0, s_size = 1;
static bool s_sheet, s_confirm_clear;
static uint16_t s_strip[LCD_WIDTH * STRIP_H];
static char s_toast[80];
static absolute_time_t s_toast_until;
static bool s_hint = true;

// stroke log for undo
static uint32_t s_log[LOG_N];
static int s_log_len;
static bool s_log_full;      // this stroke did not fit; flatten when it ends
static bool s_has_base;      // BASE_PATH holds the picture the log starts from
static bool s_undo_lost;     // history was dropped (no card), undo not possible

// ---- sheet layout ----------------------------------------------------------------
static ui_rect_t color_cell(int i) { return (ui_rect_t){4 + (i % 5) * 72, SHEET_Y + 26 + (i / 5) * 70, 72, 70}; }
static ui_rect_t size_cell(int i) { return (ui_rect_t){4 + i * 90, SHEET_Y + 168, 90, 64}; }
static const ui_rect_t k_undo = {12, SHEET_Y + 242, 108, 72};
static const ui_rect_t k_clear = {130, SHEET_Y + 242, 108, 72};
static const ui_rect_t k_save = {248, SHEET_Y + 242, 108, 72};
static const ui_rect_t k_keep = {12, SHEET_Y + 200, 166, 80};
static const ui_rect_t k_yes = {190, SHEET_Y + 200, 166, 80};

// ---- canvas ------------------------------------------------------------------------
static void draw_hint(void) {
    gfx_text_centered(LCD_WIDTH / 2, 180, "Draw with your finger", &font_body, RGB565(70, 78, 98));
    gfx_text_centered(LCD_WIDTH / 2, 230, "Swipe up from the bottom", &font_small, RGB565(70, 78, 98));
    gfx_text_centered(LCD_WIDTH / 2, 256, "for colours, undo and save", &font_small, RGB565(70, 78, 98));
}

static void paint_segment(int x0, int y0, int x1, int y1, int color, int size) {
    int r = k_sizes[size];
    uint16_t c = k_colors[color];
    int dx = x1 - x0, dy = y1 - y0;
    int len = abs(dx) > abs(dy) ? abs(dx) : abs(dy);
    int step = r / 2 > 0 ? r / 2 : 1;
    int n = len / step + 1;
    for (int i = 0; i <= n; i++) gfx_fill_circle(x0 + dx * i / n, y0 + dy * i / n, r, c);
}

static void flush_canvas_visible(int x, int y, int w, int h) {
    // don't paint over the sheet when it is open
    int bottom = s_sheet ? SHEET_Y : LCD_HEIGHT;
    if (y < 0) { h += y; y = 0; }
    if (y + h > bottom) h = bottom - y;
    if (h > 0) gfx_flush_rect(x, y, w, h);
}

static void segment(int x0, int y0, int x1, int y1) {
    paint_segment(x0, y0, x1, y1, s_color, s_size);
    int r = k_sizes[s_size];
    int lx = (x0 < x1 ? x0 : x1) - r - 2, ly = (y0 < y1 ? y0 : y1) - r - 2;
    int hx = (x0 > x1 ? x0 : x1) + r + 2, hy = (y0 > y1 ? y0 : y1) + r + 2;
    flush_canvas_visible(lx, ly, hx - lx, hy - ly);
}

static void log_put(uint32_t v) {
    if (s_log_len < LOG_N) s_log[s_log_len++] = v;
    else s_log_full = true;
}
static void log_point(int x, int y) { log_put((uint32_t)x | ((uint32_t)y << 16)); }

static void toast(const char *msg) {
    snprintf(s_toast, sizeof s_toast, "%s", msg);
    s_toast_until = make_timeout_time_ms(2200);
}

// Writes the current picture as the starting point of the history and empties the log.
static void flatten(void) {
    s_log_len = 0;
    s_log_full = false;
    bool ok = false;
    if (sdcard_mount() && sdcard_mkdir(DOODLE_DIR)) {
        FIL f;
        if (f_open(&f, BASE_PATH, FA_WRITE | FA_CREATE_ALWAYS) == FR_OK) {
            UINT n;
            ok = f_write(&f, gfx_fb, sizeof gfx_fb, &n) == FR_OK && n == sizeof gfx_fb;
            ok = f_close(&f) == FR_OK && ok;
        }
    }
    s_has_base = ok;
    s_undo_lost = !ok;
}

static void replay(void) {
    bool base = false;
    if (s_has_base && sdcard_mount()) {
        FIL f;
        if (f_open(&f, BASE_PATH, FA_READ) == FR_OK) {
            UINT n;
            base = f_read(&f, gfx_fb, sizeof gfx_fb, &n) == FR_OK && n == sizeof gfx_fb;
            f_close(&f);
        }
    }
    if (!base) gfx_fill_rect(0, 0, LCD_WIDTH, LCD_HEIGHT, UI_BG);
    int color = 0, size = 0, px = -1, py = -1;
    for (int i = 0; i < s_log_len; i++) {
        uint32_t v = s_log[i];
        if (v & LOG_HDR) { color = v & 0xFF; size = (v >> 8) & 0xFF; px = -1; continue; }
        int x = (int)(v & 0xFFFF), y = (int)(v >> 16);
        paint_segment(px < 0 ? x : px, px < 0 ? y : py, x, y, color, size);
        px = x; py = y;
    }
    flush_canvas_visible(0, 0, LCD_WIDTH, LCD_HEIGHT);
}

static bool undo(void) {
    if (s_undo_lost || s_log_len == 0) return false;
    int i = s_log_len - 1;
    while (i > 0 && !(s_log[i] & LOG_HDR)) i--;
    s_log_len = i;
    replay();
    return true;
}

static void clear_all(void) {
    s_log_len = 0;
    s_log_full = false;
    s_has_base = false;
    s_undo_lost = false;
    gfx_fill_rect(0, 0, LCD_WIDTH, LCD_HEIGHT, UI_BG);
    draw_hint();
    s_hint = true;
}

// ---- tools sheet (drawn in strips straight to the panel, so the picture in
// gfx_fb underneath is untouched) --------------------------------------------------------
static void paint_sheet(void) {
    gfx_fill_round_rect(0, SHEET_Y, LCD_WIDTH, SHEET_H + 30, 26, RGB565(24, 28, 38));
    gfx_fill_round_rect(LCD_WIDTH / 2 - 30, SHEET_Y + 9, 60, 6, 3, RGB565(90, 98, 120));
    if (s_confirm_clear) {
        gfx_text_centered(LCD_WIDTH / 2, SHEET_Y + 80, "Clear the drawing?", &font_large, UI_TEXT);
        gfx_text_centered(LCD_WIDTH / 2, SHEET_Y + 130, "This can't be undone.", &font_body, UI_DIM);
        ui_button(k_keep, "Keep", &font_large, UI_BTN, UI_TEXT);
        ui_button(k_yes, "Clear", &font_large, UI_RED_BTN, UI_TEXT);
        return;
    }
    for (int i = 0; i < 10; i++) {
        ui_rect_t c = color_cell(i);
        int cx = c.x + c.w / 2, cy = c.y + c.h / 2;
        gfx_fill_circle(cx, cy, 31, i == s_color ? UI_ACCENT : RGB565(70, 78, 98));
        gfx_fill_circle(cx, cy, i == s_color ? 26 : 28, k_colors[i]);
    }
    for (int i = 0; i < 4; i++) {
        ui_rect_t c = size_cell(i);
        gfx_fill_round_rect(c.x + 5, c.y, c.w - 10, c.h, 16, i == s_size ? UI_BTN_HI : UI_BTN);
        gfx_fill_circle(c.x + c.w / 2, c.y + c.h / 2, k_sizes[i], s_color == 9 ? UI_TEXT : k_colors[s_color]);
    }
    bool can_undo = !s_undo_lost && s_log_len > 0;
    ui_button(k_undo, "Undo", &font_body, UI_BTN, can_undo ? UI_TEXT : RGB565(90, 96, 112));
    ui_button(k_clear, "Clear", &font_body, UI_BTN, UI_TEXT);
    ui_button(k_save, "Save", &font_body, UI_BTN_HI, UI_TEXT);
}

static void show_sheet(void) {
    s_sheet = true;
    for (int y = SHEET_Y; y < LCD_HEIGHT; y += STRIP_H) {
        int h = LCD_HEIGHT - y < STRIP_H ? LCD_HEIGHT - y : STRIP_H;
        memcpy(s_strip, &gfx_fb[y * LCD_WIDTH], (size_t)h * LCD_WIDTH * 2);   // rounded corners show the picture
        gfx_set_target(s_strip, LCD_WIDTH, h);
        gfx_set_origin(0, y);
        paint_sheet();
        gfx_flush_buffer(s_strip, 0, y, LCD_WIDTH, h);
    }
    gfx_reset_target();
}

static void hide_sheet(void) {
    s_sheet = false;
    s_confirm_clear = false;
    gfx_flush_rect(0, SHEET_Y, LCD_WIDTH, SHEET_H);
}

// ---- saving ------------------------------------------------------------------------------
static void put32(uint8_t *p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }

static bool save_bmp(char *name_out, size_t name_len) {
    if (!sdcard_mount()) { toast("No TF card"); return false; }
    sdcard_mkdir(DOODLE_DIR);
    rtc_time_t t;
    if (!pcf85063_get(&t)) t = (rtc_time_t){2026, 1, 1, 0, 0, 0, 0};
    char name[24], path[48];
    snprintf(name, sizeof name, "%04d%02d%02d%02d%02d%02d.bmp", t.year, t.month, t.day, t.hour, t.minute, t.second);
    snprintf(path, sizeof path, DOODLE_DIR "/%s", name);
    FIL f;
    if (f_open(&f, path, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) { toast("Could not create file"); return false; }

    const int w = LCD_WIDTH, h = LCD_HEIGHT, row = w * 3;   // 1104, a multiple of 4
    uint8_t hdr[54] = {'B', 'M'};
    put32(hdr + 2, 54 + row * h);
    put32(hdr + 10, 54);
    put32(hdr + 14, 40);
    put32(hdr + 18, w);
    put32(hdr + 22, h);
    hdr[26] = 1; hdr[28] = 24;
    put32(hdr + 34, row * h);
    put32(hdr + 38, 2835); put32(hdr + 42, 2835);
    UINT n;
    bool ok = f_write(&f, hdr, sizeof hdr, &n) == FR_OK && n == sizeof hdr;

    uint8_t *buf = (uint8_t *)s_strip;    // room for 10 rows
    const int per = (int)(sizeof s_strip / row);
    for (int y = h - 1; ok && y >= 0; y -= per) {
        int rows = y + 1 < per ? y + 1 : per;
        for (int k = 0; k < rows; k++) {
            const uint16_t *src = &gfx_fb[(y - k) * LCD_WIDTH];
            uint8_t *d = buf + k * row;
            for (int x = 0; x < w; x++) {
                uint16_t c = (uint16_t)((src[x] >> 8) | (src[x] << 8));   // fb is byte-swapped
                d[3 * x + 0] = (uint8_t)((c & 0x1F) << 3);
                d[3 * x + 1] = (uint8_t)(((c >> 5) & 0x3F) << 2);
                d[3 * x + 2] = (uint8_t)((c >> 11) << 3);
            }
        }
        ok = f_write(&f, buf, (UINT)(rows * row), &n) == FR_OK && n == (UINT)(rows * row);
    }
    ok = (f_close(&f) == FR_OK) && ok;
    if (!ok) { toast("Saving failed"); return false; }
    snprintf(name_out, name_len, "%s", name);
    return true;
}

static void draw_toast_now(void) {
    const int y0 = 16, hgt = 48;
    for (int y = y0; y < y0 + hgt; y += STRIP_H) {
        memcpy(s_strip, &gfx_fb[y * LCD_WIDTH], sizeof s_strip);
        gfx_set_target(s_strip, LCD_WIDTH, STRIP_H);
        gfx_set_origin(0, y);
        int tw = gfx_text_width(s_toast, &font_body) + 44;
        gfx_fill_round_rect((LCD_WIDTH - tw) / 2, y0, tw, hgt, 22, RGB565(40, 46, 62));
        gfx_text_centered(LCD_WIDTH / 2, y0 + (hgt - font_body.line_height) / 2, s_toast, &font_body, UI_TEXT);
        gfx_flush_buffer(s_strip, 0, y, LCD_WIDTH, STRIP_H);
    }
    gfx_reset_target();
}

// ---- main ----------------------------------------------------------------------------------
static void redraw_all(void) {
    gfx_flush();
    if (s_sheet) show_sheet();
}

static void sheet_tap(int x, int y) {
    if (s_confirm_clear) {
        if (ui_hit(k_yes, x, y)) { clear_all(); s_sheet = false; s_confirm_clear = false; gfx_flush(); }
        else if (ui_hit(k_keep, x, y)) { s_confirm_clear = false; show_sheet(); }
        return;
    }
    for (int i = 0; i < 10; i++)
        if (ui_hit(color_cell(i), x, y)) { s_color = i; show_sheet(); return; }
    for (int i = 0; i < 4; i++)
        if (ui_hit(size_cell(i), x, y)) { s_size = i; show_sheet(); return; }
    if (ui_hit(k_undo, x, y)) {
        if (!undo()) toast(s_undo_lost ? "Undo history was full" : "Nothing to undo");
        show_sheet();
    } else if (ui_hit(k_clear, x, y)) {
        s_confirm_clear = true;
        show_sheet();
    } else if (ui_hit(k_save, x, y)) {
        hide_sheet();
        char name[24], m[64];
        if (save_bmp(name, sizeof name)) { snprintf(m, sizeof m, "Saved %s", name); toast(m); }
    }
}

int main(void) {
    stdio_init_all();
    board_init();
    sys_wait_keys_released();

    clear_all();
    gfx_flush();
    amoled_set_brightness(200);

    enum { T_NONE, T_DRAW, T_EDGE, T_SHEET } mode = T_NONE;
    bool was_down = false, toast_shown = false;
    int lx = 0, ly = 0, sx = 0, sy = 0, cx = 0, cy = 0;   // last, start, current
    int up_count = 0;

    while (true) {
        switch (sys_poll()) {
            case SYS_HOME:
                if (s_sheet) { hide_sheet(); break; }
                amoled_set_brightness(0);
                return_to_launcher();
                break;
            case SYS_SCREEN_ON: redraw_all(); break;
            default: break;
        }
        if (!sys_screen_is_on()) {
            int x, y;
            if (touch_read(&x, &y)) { sys_screen_on(); redraw_all(); while (touch_read(&x, &y)) sleep_ms(20); }
            sleep_ms(30);
            continue;
        }

        int x = 0, y = 0;
        bool down = touch_read(&x, &y);
        if (down) { cx = x; cy = y; up_count = 0; }
        else if (was_down && ++up_count < 3) { down = true; x = cx; y = cy; }   // ignore brief dropouts

        if (down && !was_down) {
            sx = x; sy = y;
            if (s_sheet) mode = T_SHEET;
            else if (y >= EDGE_Y) mode = T_EDGE;
            else {
                mode = T_DRAW;
                if (s_hint) {   // first stroke removes the hint
                    s_hint = false;
                    gfx_fill_rect(0, 170, LCD_WIDTH, 120, UI_BG);
                    gfx_flush_rect(0, 170, LCD_WIDTH, 120);
                }
                log_put(LOG_HDR | (uint32_t)s_color | ((uint32_t)s_size << 8));
                log_point(x, y);
                segment(x, y, x, y);
                lx = x; ly = y;
            }
        } else if (down) {
            if (mode == T_DRAW && abs(x - lx) + abs(y - ly) >= 2) {
                segment(lx, ly, x, y);
                log_point(x, y);
                lx = x; ly = y;
            } else if (mode == T_EDGE && sy - y > 40) {
                mode = T_NONE;
                show_sheet();
            } else if (mode == T_SHEET && y - sy > 40 && abs(y - sy) > abs(x - sx)) {
                mode = T_NONE;
                hide_sheet();
            }
        } else if (was_down) {
            if (mode == T_DRAW && s_log_full) flatten();
            if (mode == T_SHEET && cy - sy > 30 && cy - sy > abs(cx - sx)) {
                hide_sheet();   // a downward swipe that ended before the threshold above
            } else if (mode == T_SHEET && abs(cx - sx) + abs(cy - sy) < 30) {
                if (sy < SHEET_Y) hide_sheet();
                else sheet_tap(sx, sy);
            }
            mode = T_NONE;
        }
        was_down = down;

        if (s_toast[0] && !toast_shown) { draw_toast_now(); toast_shown = true; }
        if (toast_shown && time_reached(s_toast_until)) {
            s_toast[0] = 0;
            toast_shown = false;
            flush_canvas_visible(0, 16, LCD_WIDTH, 48);
        }
        sleep_ms(down ? 2 : 10);
    }
}
