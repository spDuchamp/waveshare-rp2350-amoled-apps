// Gallery: look through the drawings saved by Doodle (/doodles/*.bmp).
//
// Pictures fill the screen with nothing on top. Swipe left for the next
// (older) picture, right for the previous one; it wraps around at the ends. Tap to show or hide the date
// and the Delete button (tap Delete twice).
// BOOT = back to the launcher, PWR = screen off/on, hold PWR = power off.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "amoled.h"
#include "board.h"
#include "gfx.h"
#include "launcher_api.h"
#include "pico/stdlib.h"
#include "sdcard.h"
#include "syskeys.h"
#include "touch.h"
#include "ui.h"

#define DIR_PATH  "0:/doodles"
#define MAX_PICS  200
#define STRIP_H   16

typedef struct { char name[32]; } pic_t;

static pic_t s_pics[MAX_PICS];
static int s_count, s_cur;
static bool s_card_ok, s_info, s_confirm;
static uint16_t s_strip[LCD_WIDTH * STRIP_H];
static uint8_t s_row[LCD_WIDTH * 4 * 2];

static const ui_rect_t k_del = {84, 372, 200, 64};

static int cmp_desc(const void *a, const void *b) { return strcmp(((const pic_t *)b)->name, ((const pic_t *)a)->name); }

static void scan(void) {
    s_count = 0;
    s_card_ok = sdcard_mount();
    if (!s_card_ok) return;
    DIR dir;
    FILINFO fi;
    if (f_opendir(&dir, DIR_PATH) != FR_OK) return;
    while (s_count < MAX_PICS && f_readdir(&dir, &fi) == FR_OK && fi.fname[0]) {
        size_t l = strlen(fi.fname);
        if ((fi.fattrib & AM_DIR) || fi.fname[0] == '.' || l < 5 || l >= sizeof s_pics[0].name) continue;
        if (strcasecmp(fi.fname + l - 4, ".bmp")) continue;
        strcpy(s_pics[s_count++].name, fi.fname);
    }
    f_closedir(&dir);
    qsort(s_pics, (size_t)s_count, sizeof s_pics[0], cmp_desc);
}

static void pretty(const char *file, char *out, size_t n) {
    int y, mo, d, h, mi, s;
    if (sscanf(file, "%4d%2d%2d%2d%2d%2d", &y, &mo, &d, &h, &mi, &s) == 6 ||
        sscanf(file, "%4d-%2d-%2d_%2d-%2d-%2d", &y, &mo, &d, &h, &mi, &s) == 6)
        snprintf(out, n, "%04d-%02d-%02d  %02d:%02d", y, mo, d, h, mi);
    else
        snprintf(out, n, "%.31s", file);
}

static uint32_t get32(const uint8_t *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }

static void message(const char *l1, const char *l2) {
    gfx_fill_rect(0, 0, LCD_WIDTH, LCD_HEIGHT, UI_BG);
    gfx_text_centered(LCD_WIDTH / 2, 180, l1, &font_large, UI_TEXT);
    if (l2) gfx_text_centered(LCD_WIDTH / 2, 236, l2, &font_body, UI_DIM);
}

// Loads a 24-bit BMP into the framebuffer, centred. Returns false if unreadable.
static bool load_bmp(const char *name) {
    char path[64];
    snprintf(path, sizeof path, DIR_PATH "/%s", name);
    FIL f;
    if (f_open(&f, path, FA_READ) != FR_OK) return false;
    uint8_t h[54];
    UINT n;
    bool ok = f_read(&f, h, 54, &n) == FR_OK && n == 54 && h[0] == 'B' && h[1] == 'M';
    int32_t w = ok ? (int32_t)get32(h + 18) : 0, ht = ok ? (int32_t)get32(h + 22) : 0;
    uint32_t off = ok ? get32(h + 10) : 0;
    bool top_down = ht < 0;
    if (top_down) ht = -ht;
    if (!ok || h[28] != 24 || get32(h + 30) != 0 || w <= 0 || ht <= 0 || w > 4096) { f_close(&f); return false; }

    gfx_fill_rect(0, 0, LCD_WIDTH, LCD_HEIGHT, UI_BG);
    int row = (w * 3 + 3) & ~3;
    int dw = w < LCD_WIDTH ? w : LCD_WIDTH, dh = ht < LCD_HEIGHT ? ht : LCD_HEIGHT;
    int ox = (LCD_WIDTH - dw) / 2, oy = (LCD_HEIGHT - dh) / 2;
    int sx = (w - dw) / 2, sy = (ht - dh) / 2;   // crop larger pictures to the middle
    for (int r = 0; r < dh; r++) {
        int file_row = top_down ? sy + r : ht - 1 - (sy + r);
        if (f_lseek(&f, off + (FSIZE_t)file_row * row + sx * 3) != FR_OK) break;
        if (f_read(&f, s_row, (UINT)(dw * 3), &n) != FR_OK || n != (UINT)(dw * 3)) break;
        uint16_t *dst = &gfx_fb[(oy + r) * LCD_WIDTH + ox];
        for (int x = 0; x < dw; x++) {
            uint8_t b = s_row[3 * x], g = s_row[3 * x + 1], rr = s_row[3 * x + 2];
            uint16_t c = RGB565(rr, g, b);
            dst[x] = (uint16_t)((c >> 8) | (c << 8));   // fb is byte-swapped
        }
    }
    f_close(&f);
    return true;
}

// ---- info overlay, drawn in strips over the picture --------------------------------------
static void paint_info(void) {
    char name[40], idx[16];
    pretty(s_pics[s_cur].name, name, sizeof name);
    snprintf(idx, sizeof idx, "%d / %d", s_cur + 1, s_count);
    gfx_fill_round_rect(12, 10, LCD_WIDTH - 24, 70, 22, RGB565(30, 34, 46));
    gfx_text_centered(LCD_WIDTH / 2, 14, name, &font_body, UI_TEXT);
    gfx_text_centered(LCD_WIDTH / 2, 46, idx, &font_small, UI_DIM);
    ui_button(k_del, s_confirm ? "Tap to delete" : "Delete", &font_body, s_confirm ? UI_BAD : UI_RED_BTN, UI_TEXT);
}

static void overlay_band(int y0, int y1) {
    for (int y = y0; y < y1; y += STRIP_H) {
        int h = y1 - y < STRIP_H ? y1 - y : STRIP_H;
        memcpy(s_strip, &gfx_fb[y * LCD_WIDTH], (size_t)h * LCD_WIDTH * 2);
        gfx_set_target(s_strip, LCD_WIDTH, h);
        gfx_set_origin(0, y);
        paint_info();
        gfx_flush_buffer(s_strip, 0, y, LCD_WIDTH, h);
    }
    gfx_reset_target();
}

static void show_info(void) {
    s_info = true;
    overlay_band(0, 80);
    overlay_band(k_del.y, k_del.y + k_del.h);
}

static void hide_info(void) {
    s_info = false;
    s_confirm = false;
    gfx_flush();
}

static void show_current(bool with_info) {
    if (!s_card_ok) message("No TF card", NULL);
    else if (s_count == 0) message("No drawings yet", "Save one in Doodle");
    else if (!load_bmp(s_pics[s_cur].name)) message("Can't open", s_pics[s_cur].name);
    gfx_flush();
    s_confirm = false;
    if (with_info && s_count) show_info();
    else s_info = false;
}

int main(void) {
    stdio_init_all();
    board_init();
    sys_wait_keys_released();
    message("Loading...", NULL);
    gfx_flush();
    amoled_set_brightness(200);
    scan();
    show_current(false);

    bool was_down = false;
    int sx = 0, sy = 0, cx = 0, cy = 0;

    while (true) {
        switch (sys_poll()) {
            case SYS_HOME: amoled_set_brightness(0); return_to_launcher(); break;
            case SYS_SCREEN_ON: if (s_info) show_info(); break;
            default: break;
        }
        if (!sys_screen_is_on()) {
            int x, y;
            if (touch_read(&x, &y)) { sys_screen_on(); while (touch_read(&x, &y)) sleep_ms(20); }
            sleep_ms(30);
            continue;
        }

        int x = 0, y = 0;
        bool down = touch_read(&x, &y);
        if (down) { cx = x; cy = y; }
        if (down && !was_down) { sx = x; sy = y; }
        if (!down && was_down) {
            int dx = cx - sx, dy = cy - sy;
            if (abs(dx) > 50 && abs(dx) > abs(dy)) {
                if (s_count > 1) {   // wraps around at both ends
                    s_cur = (s_cur + (dx < 0 ? 1 : -1) + s_count) % s_count;
                    show_current(false);
                }
            } else if (abs(dx) < 25 && abs(dy) < 25 && s_count) {
                if (s_info && ui_hit(k_del, sx, sy)) {
                    if (!s_confirm) { s_confirm = true; show_info(); }
                    else {
                        char path[64];
                        snprintf(path, sizeof path, DIR_PATH "/%s", s_pics[s_cur].name);
                        f_unlink(path);
                        scan();
                        if (s_cur >= s_count) s_cur = s_count - 1;
                        if (s_cur < 0) s_cur = 0;
                        show_current(false);
                    }
                } else if (s_info) hide_info();
                else show_info();
            }
        }
        was_down = down;

        sleep_ms(10);
    }
}
