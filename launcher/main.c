// Startup launcher for the Waveshare RP2350-Touch-AMOLED-1.8.
//
// Lists the .uf2/.bin apps in /apps on the TF card, shows the time (PCF85063A
// RTC) and battery state (AXP2101), copies the chosen app into the flash app
// slot and chain-boots it. Any reset brings you back here.
//
// Side keys (see board/syskeys.h, same in every app):
//   BOOT  short press = Back / Home
//   PWR   short press = screen off/on, hold 2 s = power off, press while off = power on
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "amoled.h"
#include "app_store.h"
#include "axp2101.h"
#include "board.h"
#include "gfx.h"
#include "hardware/clocks.h"
#include "hardware/watchdog.h"
#include "pcf85063.h"
#include "pico/stdlib.h"
#include "hardware/gpio.h"
#include "qmi8658.h"
#include "syskeys.h"
#include "touch.h"

// ---- tunables ---------------------------------------------------------------
#define BRIGHT_ON            200   // 0..255
#define BRIGHT_DIM           30
#define DIM_AFTER_MS         30000
#define SCREEN_OFF_AFTER_MS  60000
#define AUTO_POWEROFF_MIN    15    // minutes with the screen off on battery; 0 = never

// ---- colours ----------------------------------------------------------------
#define C_BG      RGB565(0, 0, 0)
#define C_BAR     RGB565(16, 18, 26)
#define C_ROW     RGB565(30, 34, 46)
#define C_ROW_HI  RGB565(52, 84, 150)
#define C_TEXT    RGB565(238, 240, 246)
#define C_DIM     RGB565(140, 148, 166)
#define C_ACCENT  RGB565(96, 170, 255)
#define C_GOOD    RGB565(70, 210, 110)
#define C_WARN    RGB565(250, 190, 40)
#define C_BAD     RGB565(240, 70, 60)
#define C_BTN     RGB565(42, 48, 64)
#define C_BTN_RED RGB565(120, 34, 34)
#define C_BTN_GRN RGB565(30, 100, 56)

// ---- layout (368 x 448) -----------------------------------------------------
#define MARGIN    12
#define BAR_H     72
#define TITLE_Y   80
#define LIST_Y    (BAR_H + 4)      // the home screen has no title; the date is in the bar
#define ROW_H     112              // 3 rows and a sliver of the 4th, a hint to scroll
#define LIST_H    (LCD_HEIGHT - LIST_Y)   // 76..448
#define BAR_HOLD_MS 700            // hold on the clock / battery to open their screens
#define BTN_Y     372
#define BTN_H     68
#define HALF_W    ((LCD_WIDTH - 3 * MARGIN) / 2)   // 166
#define FULL_W    (LCD_WIDTH - 2 * MARGIN)         // 344

typedef enum { SCR_HOME, SCR_POWER, SCR_CLOCK } screen_t;

static screen_t s_screen = SCR_HOME;
static app_entry_t s_apps[MAX_APPS];
static int s_app_count = 0;
static int s_scroll = 0;          // pixels
static int s_pressed_row = -1;
static int s_drag_idx = -1;       // app being moved (hold a row, then drag)
static int s_drag_y;              // finger y while moving it
#define REORDER_HOLD_MS 500
static int s_pressed_btn = -1;    // id of the button under the finger, for feedback
static char s_toast[128];
static absolute_time_t s_toast_until;

static axp_status_t s_pwr;
static rtc_time_t s_now;
static bool s_time_valid;

static rtc_time_t s_edit;         // clock editor state
static int s_edit_field = 3;      // 0 year 1 month 2 day 3 hour 4 minute

static bool s_dimmed = false;
static absolute_time_t s_last_activity;
static absolute_time_t s_screen_off_at;

static const char *const k_wday[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
static const char *const k_mon[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                    "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};

static void toast(const char *msg) {
    snprintf(s_toast, sizeof s_toast, "%s", msg);
    s_toast_until = make_timeout_time_ms(4000);
}

static bool hit(int x, int y, int bx, int by, int bw, int bh) {
    return x >= bx && x < bx + bw && y >= by && y < by + bh;
}

// ============================================================================
// Buttons: every tappable thing is described once, used for drawing and hits.

typedef struct {
    int id, x, y, w, h;
    const char *label;
    const font_t *font;
    uint16_t bg, fg;
} button_t;

enum {
    BTN_HOME_CLOCK = 1, BTN_HOME_POWER,
    BTN_PWR_SCREEN, BTN_PWR_OFF, BTN_PWR_BACK,
    BTN_CLK_YEAR, BTN_CLK_MONTH, BTN_CLK_DAY, BTN_CLK_HOUR, BTN_CLK_MIN,
    BTN_CLK_MINUS, BTN_CLK_PLUS, BTN_CLK_CANCEL, BTN_CLK_SAVE,
};

static char s_lbl[5][8];   // clock field labels, filled in before drawing

static int screen_buttons(button_t *b) {
    int n = 0;
    switch (s_screen) {
        case SCR_HOME:
            break;   // the clock and battery in the status bar are the buttons here
        case SCR_POWER:
            b[n++] = (button_t){BTN_PWR_SCREEN, MARGIN, 212, FULL_W, 68, "Screen off", &font_body, C_BTN, C_TEXT};
            b[n++] = (button_t){BTN_PWR_OFF, MARGIN, 292, FULL_W, 68, "Power off", &font_body, C_BTN_RED, C_TEXT};
            b[n++] = (button_t){BTN_PWR_BACK, MARGIN, BTN_Y, FULL_W, BTN_H, "Back", &font_body, C_BTN, C_ACCENT};
            break;
        case SCR_CLOCK: {
            int sel = s_edit_field;
            uint16_t on = C_ROW_HI, off = C_ROW;
            b[n++] = (button_t){BTN_CLK_YEAR, MARGIN, 122, 136, 64, s_lbl[0], &font_large, sel == 0 ? on : off, C_TEXT};
            b[n++] = (button_t){BTN_CLK_MONTH, 156, 122, 96, 64, s_lbl[1], &font_large, sel == 1 ? on : off, C_TEXT};
            b[n++] = (button_t){BTN_CLK_DAY, 260, 122, 96, 64, s_lbl[2], &font_large, sel == 2 ? on : off, C_TEXT};
            b[n++] = (button_t){BTN_CLK_HOUR, 62, 194, 110, 64, s_lbl[3], &font_large, sel == 3 ? on : off, C_TEXT};
            b[n++] = (button_t){BTN_CLK_MIN, 196, 194, 110, 64, s_lbl[4], &font_large, sel == 4 ? on : off, C_TEXT};
            b[n++] = (button_t){BTN_CLK_MINUS, MARGIN, 268, HALF_W, 92, "-", &font_huge, C_BTN, C_TEXT};
            b[n++] = (button_t){BTN_CLK_PLUS, 2 * MARGIN + HALF_W, 268, HALF_W, 92, "+", &font_huge, C_BTN, C_TEXT};
            b[n++] = (button_t){BTN_CLK_CANCEL, MARGIN, BTN_Y, HALF_W, BTN_H, "Cancel", &font_body, C_BTN, C_TEXT};
            b[n++] = (button_t){BTN_CLK_SAVE, 2 * MARGIN + HALF_W, BTN_Y, HALF_W, BTN_H, "Save", &font_body, C_BTN_GRN, C_TEXT};
            break;
        }
    }
    return n;
}

static uint16_t lighten(uint16_t c) {
    int r = (c >> 11) + 6, g = ((c >> 5) & 63) + 12, b = (c & 31) + 6;
    if (r > 31) r = 31;
    if (g > 63) g = 63;
    if (b > 31) b = 31;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

static void draw_button(const button_t *b) {
    uint16_t bg = (b->id == s_pressed_btn) ? lighten(b->bg) : b->bg;
    gfx_fill_round_rect(b->x, b->y, b->w, b->h, 16, bg);
    gfx_text_centered(b->x + b->w / 2, b->y + (b->h - b->font->line_height) / 2, b->label, b->font, b->fg);
}

static void draw_buttons(void) {
    button_t b[16] = {0};
    int n = screen_buttons(b);
    for (int i = 0; i < n; i++) draw_button(&b[i]);
}

static int button_at(int x, int y) {
    button_t b[16] = {0};
    int n = screen_buttons(b);
    for (int i = 0; i < n; i++)
        if (hit(x, y, b[i].x - 4, b[i].y - 4, b[i].w + 8, b[i].h + 8)) return b[i].id;
    return -1;
}

static void flush_button(int id) {
    button_t b[16] = {0};
    int n = screen_buttons(b);
    for (int i = 0; i < n; i++)
        if (b[i].id == id) {
            draw_button(&b[i]);
            gfx_flush_rect(b[i].x, b[i].y, b[i].w, b[i].h);
        }
}

// ============================================================================
// Status bar: time and battery

static void draw_battery(int x, int y) {
    const int w = 46, h = 24;
    gfx_fill_round_rect(x, y, w, h, 5, C_TEXT);
    gfx_fill_round_rect(x + 2, y + 2, w - 4, h - 4, 4, C_BAR);
    gfx_fill_round_rect(x + w + 1, y + 7, 4, h - 14, 2, C_TEXT);
    if (!s_pwr.ok || !s_pwr.battery_present) {
        gfx_text_centered(x + w / 2, y - 1, "?", &font_small, C_DIM);
        return;
    }
    int pct = s_pwr.percent >= 0 ? s_pwr.percent : 0;
    uint16_t fill = pct <= 15 ? C_BAD : pct <= 30 ? C_WARN : C_GOOD;
    int fw = (w - 8) * pct / 100;
    if (fw < 3 && pct > 0) fw = 3;
    gfx_fill_round_rect(x + 4, y + 4, fw, h - 8, 2, fill);
    if (s_pwr.charging) {
        int cx = x + w / 2, cy = y + h / 2;
        gfx_fill_triangle(cx + 4, cy - 14, cx - 8, cy + 2, cx + 1, cy + 2, C_TEXT);
        gfx_fill_triangle(cx - 4, cy + 14, cx + 8, cy - 2, cx - 1, cy - 2, C_TEXT);
        gfx_fill_triangle(cx + 3, cy - 11, cx - 6, cy + 1, cx + 1, cy + 1, C_WARN);
        gfx_fill_triangle(cx - 3, cy + 11, cx + 6, cy - 1, cx - 1, cy - 1, C_WARN);
    }
}

static void draw_status_bar(void) {
    gfx_fill_rect(0, 0, LCD_WIDTH, BAR_H, C_BAR);
    char buf[32];
    if (s_time_valid) snprintf(buf, sizeof buf, "%02d:%02d:%02d", s_now.hour, s_now.minute, s_now.second);
    else snprintf(buf, sizeof buf, "--:--:--");
    gfx_text(24, 0, buf, &font_large, s_time_valid ? C_TEXT : C_WARN);
    if (s_time_valid) {
        snprintf(buf, sizeof buf, "%s %d %s %d", k_wday[s_now.weekday % 7], s_now.day, k_mon[(s_now.month + 11) % 12],
                 s_now.year);
        gfx_text(25, 43, buf, &font_small, C_DIM);
    }

    int bx = 302, by = (BAR_H - 24) / 2;
    draw_battery(bx, by);
    if (s_pwr.ok && s_pwr.battery_present && s_pwr.percent >= 0) {
        snprintf(buf, sizeof buf, "%d%%", s_pwr.percent);
        gfx_text_right(bx - 10, (BAR_H - font_small.line_height) / 2, buf, &font_small, C_TEXT);
    } else if (s_pwr.vbus_present) {
        gfx_text_right(bx - 10, (BAR_H - font_small.line_height) / 2, "USB", &font_small, C_DIM);
    }
}

static void draw_title(const char *title) {
    gfx_text(20, TITLE_Y, title, &font_body, C_ACCENT);
}

// ============================================================================
// Home screen: app list

static int max_scroll(void) {
    int total = s_app_count * ROW_H;
    return total > LIST_H ? total - LIST_H : 0;
}

static void draw_list_rows(void);

static void draw_list(void) {
    // Draw into the list's part of the framebuffer only, so rows that are
    // partly scrolled out are clipped cleanly (round corners stay round).
    gfx_set_target(&gfx_fb[LIST_Y * LCD_WIDTH], LCD_WIDTH, LIST_H);
    gfx_set_origin(0, LIST_Y);
    draw_list_rows();
    gfx_reset_target();
}

static void draw_list_rows(void) {
    gfx_fill_rect(0, LIST_Y, LCD_WIDTH, LIST_H, C_BG);
    if (s_app_count <= 0) {
        const char *msg = app_store_error();
        if (!msg[0]) msg = "No apps in /apps";
        gfx_text_clip(20, LIST_Y + 24, msg, &font_small, C_WARN, LCD_WIDTH - 40);
        if (s_app_count < 0) {
            gfx_text(20, LIST_Y + 70, "Insert the TF card.", &font_small, C_DIM);
            gfx_text(20, LIST_Y + 96, "Checking again every few seconds.", &font_small, C_DIM);
        } else {
            gfx_text(20, LIST_Y + 70, "Copy .uf2 files into the", &font_small, C_DIM);
            gfx_text(20, LIST_Y + 96, "apps folder of a FAT32", &font_small, C_DIM);
            gfx_text(20, LIST_Y + 122, "TF card, then tap here.", &font_small, C_DIM);
        }
        return;
    }
    for (int i = 0; i < s_app_count; i++) {
        if (i == s_drag_idx) continue;   // drawn last, under the finger
        int top = LIST_Y + i * ROW_H - s_scroll + 5;
        int h = ROW_H - 10;
        if (top + h <= LIST_Y || top >= LIST_Y + LIST_H) continue;
        uint16_t bg = (i == s_pressed_row) ? C_ROW_HI : C_ROW;
        gfx_fill_round_rect(MARGIN, top, FULL_W, h, 18, bg);
        int ty = top + (h - font_large.line_height) / 2;
        {
            gfx_text_clip(32, ty, s_apps[i].name, &font_large, C_TEXT, FULL_W - 70);
            // chevron
            int cx = LCD_WIDTH - 44, cy = top + h / 2;
            gfx_fill_triangle(cx, cy - 12, cx + 12, cy, cx, cy + 12, C_DIM);
            gfx_fill_triangle(cx - 5, cy - 12, cx + 7, cy, cx - 5, cy + 12, C_DIM);
            gfx_fill_triangle(cx - 5, cy - 6, cx + 2, cy, cx - 5, cy + 6, bg);
        }
    }
    if (s_drag_idx >= 0) {
        int h = ROW_H - 10, top = s_drag_y - h / 2;
        gfx_fill_round_rect(MARGIN - 4, top - 4, FULL_W + 8, h + 8, 22, C_ACCENT);
        gfx_fill_round_rect(MARGIN, top, FULL_W, h, 18, C_ROW_HI);
        gfx_text_clip(32, top + (h - font_large.line_height) / 2, s_apps[s_drag_idx].name, &font_large, C_TEXT,
                      FULL_W - 70);
        // grip lines instead of the chevron
        for (int k = -1; k <= 1; k++)
            gfx_fill_round_rect(LCD_WIDTH - 58, top + h / 2 + k * 9 - 2, 26, 4, 2, C_TEXT);
    }
    int ms = max_scroll();
    if (ms > 0) {
        int bar_h = LIST_H * LIST_H / (s_app_count * ROW_H);
        if (bar_h < 24) bar_h = 24;
        int bar_y = LIST_Y + (LIST_H - bar_h) * s_scroll / ms;
        gfx_fill_round_rect(LCD_WIDTH - 7, bar_y, 4, bar_h, 2, C_DIM);
    }
}

static void draw_home(void) {
    draw_list();
}

// ============================================================================
// Power screen

static const char *charge_text(uint16_t *color) {
    *color = C_TEXT;
    if (!s_pwr.ok) return "PMU not found";
    if (!s_pwr.battery_present) return s_pwr.vbus_present ? "No battery, on USB" : "No battery";
    if (s_pwr.charging) {
        *color = C_WARN;
        return (s_pwr.charge_state == CHG_CV) ? "Charging, almost full" : "Charging";
    }
    if (s_pwr.vbus_present) {
        *color = C_GOOD;
        return s_pwr.charge_state == CHG_DONE ? "Fully charged" : "On USB, not charging";
    }
    return "On battery";
}

static void draw_power(void) {
    draw_title("Power");
    char buf[48];
    uint16_t col;
    const char *ct = charge_text(&col);
    gfx_text(20, 120, ct, &font_body, col);
    int y = 158;
    if (s_pwr.battery_present) {
        snprintf(buf, sizeof buf, "Battery %d%%   %d.%02d V", s_pwr.percent < 0 ? 0 : s_pwr.percent,
                 s_pwr.vbat_mv / 1000, (s_pwr.vbat_mv % 1000) / 10);
        gfx_text(20, y, buf, &font_small, C_DIM);
        y += 24;
    }
    if (s_pwr.vbus_present) {
        snprintf(buf, sizeof buf, "USB %d.%02d V", s_pwr.vbus_mv / 1000, (s_pwr.vbus_mv % 1000) / 10);
        gfx_text(20, y, buf, &font_small, C_DIM);
    }
    gfx_text_right(LCD_WIDTH - 20, 158, board_rev() == BOARD_REV_V1 ? "Board V1" : "Board V2", &font_small, C_DIM);
}

// ============================================================================
// Clock screen

static const char *const k_field_name[5] = {"Year", "Month", "Day", "Hour", "Minute"};

static int *field_ptr(int i) {
    switch (i) {
        case 0: return &s_edit.year;
        case 1: return &s_edit.month;
        case 2: return &s_edit.day;
        case 3: return &s_edit.hour;
        default: return &s_edit.minute;
    }
}

static void clamp_edit(void) {
    if (s_edit.year < 2024) s_edit.year = 2099;
    if (s_edit.year > 2099) s_edit.year = 2024;
    if (s_edit.month < 1) s_edit.month = 12;
    if (s_edit.month > 12) s_edit.month = 1;
    int dim = rtc_days_in_month(s_edit.year, s_edit.month);
    if (s_edit.day < 1) s_edit.day = dim;
    if (s_edit.day > dim) s_edit.day = 1;
    if (s_edit.hour < 0) s_edit.hour = 23;
    if (s_edit.hour > 23) s_edit.hour = 0;
    if (s_edit.minute < 0) s_edit.minute = 59;
    if (s_edit.minute > 59) s_edit.minute = 0;
}

static void update_clock_labels(void) {
    snprintf(s_lbl[0], sizeof s_lbl[0], "%04d", s_edit.year);
    snprintf(s_lbl[1], sizeof s_lbl[1], "%02d", s_edit.month);
    snprintf(s_lbl[2], sizeof s_lbl[2], "%02d", s_edit.day);
    snprintf(s_lbl[3], sizeof s_lbl[3], "%02d", s_edit.hour);
    snprintf(s_lbl[4], sizeof s_lbl[4], "%02d", s_edit.minute);
}

static void draw_clock(void) {
    draw_title("Set clock");
    gfx_text_right(LCD_WIDTH - 20, TITLE_Y + 4, k_field_name[s_edit_field], &font_small, C_DIM);
    update_clock_labels();
    gfx_text_centered(LCD_WIDTH / 2, 194 + (64 - font_large.line_height) / 2 - 2, ":", &font_large, C_TEXT);
}

static void open_clock(void) {
    s_edit = s_now;
    if (!s_time_valid) s_edit = (rtc_time_t){2026, 1, 1, 12, 0, 0, 0};
    clamp_edit();
    update_clock_labels();
    s_edit_field = s_time_valid ? 3 : 0;
    s_screen = SCR_CLOCK;
}

// ============================================================================

static void draw_toast(void) {
    if (!s_toast[0]) return;
    if (absolute_time_diff_us(get_absolute_time(), s_toast_until) <= 0) {
        s_toast[0] = 0;
        return;
    }
    gfx_fill_round_rect(MARGIN, 290, FULL_W, 70, 16, RGB565(100, 40, 30));
    gfx_text_clip(28, 290 + (70 - font_small.line_height) / 2, s_toast, &font_small, C_TEXT, FULL_W - 32);
}

static void redraw_all(void) {
    draw_status_bar();
    gfx_fill_rect(0, BAR_H, LCD_WIDTH, LCD_HEIGHT - BAR_H, C_BG);
    if (s_screen == SCR_CLOCK) update_clock_labels();
    switch (s_screen) {
        case SCR_HOME: draw_home(); break;
        case SCR_POWER: draw_power(); break;
        case SCR_CLOCK: draw_clock(); break;
    }
    draw_buttons();
    draw_toast();
    gfx_flush();
}

static void refresh_sensors(void) {
    axp2101_read(&s_pwr);
    s_time_valid = pcf85063_get(&s_now);
}

static void rescan_ex(bool quiet) {
    if (!quiet && sys_screen_is_on() && s_screen == SCR_HOME) {
        // Card access can take a moment when no card is present; say so.
        gfx_fill_rect(0, LIST_Y, LCD_WIDTH, LIST_H, C_BG);
        gfx_text(20, LIST_Y + 24, "Reading TF card...", &font_small, C_DIM);
        gfx_flush_rect(0, LIST_Y, LCD_WIDTH, LIST_H);
    }
    absolute_time_t t0 = get_absolute_time();
    s_app_count = app_scan(s_apps, MAX_APPS);
    printf("scan: %d apps in %lld ms %s\n", s_app_count, absolute_time_diff_us(t0, get_absolute_time()) / 1000,
           app_store_error());
    if (s_scroll > max_scroll()) s_scroll = max_scroll();
}

static void rescan(void) { rescan_ex(false); }

// ============================================================================
// Screen brightness / activity

static void note_activity(void) {
    s_last_activity = get_absolute_time();
    if (s_dimmed && sys_screen_is_on()) {
        s_dimmed = false;
        amoled_set_brightness(BRIGHT_ON);
    }
}

static void after_screen_on(void) {
    s_dimmed = false;
    refresh_sensors();
    if (s_screen == SCR_HOME) rescan();   // card may have been swapped
    redraw_all();
    amoled_set_brightness(BRIGHT_ON);
    note_activity();
}

static void go_screen_off(void) {
    if (s_dimmed) amoled_set_brightness(BRIGHT_ON);   // so wake restores full brightness
    sys_screen_off();
    s_screen_off_at = get_absolute_time();
}

// ============================================================================
// Launch

static int s_launch_idx;

static void progress_cb(int pct, const char *msg) {
    gfx_fill_rect(0, 160, LCD_WIDTH, 150, C_BG);
    gfx_text_clip(24, 170, s_apps[s_launch_idx].name, &font_large, C_TEXT, LCD_WIDTH - 48);
    char buf[32];
    snprintf(buf, sizeof buf, "%s  %d%%", msg, pct);
    gfx_text(24, 222, buf, &font_small, C_DIM);
    gfx_fill_round_rect(24, 262, LCD_WIDTH - 48, 20, 10, C_ROW);
    int w = (LCD_WIDTH - 48) * pct / 100;
    if (w >= 20) gfx_fill_round_rect(24, 262, w, 20, 10, C_ACCENT);
    gfx_flush_rect(0, 160, LCD_WIDTH, 150);
}

static void launch(int idx) {
    s_launch_idx = idx;
    gfx_fill_rect(0, BAR_H, LCD_WIDTH, LCD_HEIGHT - BAR_H, C_BG);
    gfx_flush();
    progress_cb(0, "Loading");
    bool ok = app_install(&s_apps[idx], progress_cb);
    // Starting the app restarts the chip, and a held BOOT key at that moment
    // would put it in USB update mode. So BOOT during loading means "cancel".
    if (strcmp(app_store_error(), "Cancelled") == 0 || key_boot_down()) {
        progress_cb(0, "Cancelled");
        sys_wait_keys_released();
        redraw_all();
        return;
    }
    if (!ok) {
        char msg[120];
        snprintf(msg, sizeof msg, "Load failed: %s", app_store_error());
        printf("%s\n", msg);
        toast(msg);
        rescan_ex(true);   // the card may have been pulled out; the list shows what is there now
        redraw_all();
        return;
    }
    progress_cb(100, "Starting");
    sleep_ms(150);
    if (key_boot_down()) {   // pressed at the last moment
        sys_wait_keys_released();
        redraw_all();
        return;
    }
    amoled_set_brightness(0);
    app_launch();
}

// ============================================================================
// Actions

static void go_back(void) {
    if (s_screen != SCR_HOME) {
        s_screen = SCR_HOME;
        redraw_all();
    }
}

static void adjust_field(int delta) {
    (*field_ptr(s_edit_field)) += delta;
    clamp_edit();
    update_clock_labels();
}

static void on_button(int id) {
    switch (id) {
        case BTN_HOME_CLOCK: open_clock(); break;
        case BTN_HOME_POWER: s_screen = SCR_POWER; break;
        case BTN_PWR_SCREEN: go_screen_off(); return;
        case BTN_PWR_OFF: sys_power_off(); break;
        case BTN_PWR_BACK: s_screen = SCR_HOME; break;
        case BTN_CLK_YEAR: case BTN_CLK_MONTH: case BTN_CLK_DAY: case BTN_CLK_HOUR: case BTN_CLK_MIN:
            s_edit_field = id - BTN_CLK_YEAR;
            break;
        case BTN_CLK_MINUS: adjust_field(-1); break;
        case BTN_CLK_PLUS: adjust_field(+1); break;
        case BTN_CLK_CANCEL: s_screen = SCR_HOME; break;
        case BTN_CLK_SAVE:
            s_edit.second = 0;
            toast(pcf85063_set(&s_edit) ? "Clock set" : "RTC write failed");
            refresh_sensors();
            s_screen = SCR_HOME;
            break;
        default: return;
    }
    redraw_all();
}

// ============================================================================
// Touch handling

typedef struct {
    bool down;
    int x0, y0, x, y, last_y;
    bool dragging;
    int up_count;
    absolute_time_t t0, next_repeat;
    bool repeated;
} touch_track_t;

static touch_track_t s_t;

static void set_pressed_row(int idx) {
    if (s_pressed_row == idx) return;
    s_pressed_row = idx;
    draw_list();
    gfx_flush_rect(0, LIST_Y, LCD_WIDTH, LIST_H);
}

static void set_pressed_btn(int id) {
    if (s_pressed_btn == id) return;
    int old = s_pressed_btn;
    s_pressed_btn = id;
    if (old > 0) flush_button(old);
    if (id > 0) flush_button(id);
}

static bool in_list(int x, int y) { return s_screen == SCR_HOME && hit(x, y, 0, LIST_Y, LCD_WIDTH, LIST_H); }

static void touch_down(int x, int y) {
    s_t = (touch_track_t){.down = true, .x0 = x, .y0 = y, .x = x, .y = y, .last_y = y,
                          .t0 = get_absolute_time(), .next_repeat = make_timeout_time_ms(450)};
    if (in_list(x, y) && s_app_count > 0) {
        int idx = (y - LIST_Y + s_scroll) / ROW_H;
        if (idx < s_app_count) set_pressed_row(idx);
    } else {
        set_pressed_btn(button_at(x, y));
    }
}

static void touch_move(int x, int y) {
    s_t.x = x;
    s_t.y = y;
    if (s_drag_idx >= 0) {
        // Moving an app: follow the finger, scroll near the edges, and swap
        // places when it passes the middle of another row.
        if (y < LIST_Y + 50 && s_scroll > 0) s_scroll -= 10;
        if (y > LIST_Y + LIST_H - 50 && s_scroll < max_scroll()) s_scroll += 10;
        if (s_scroll < 0) s_scroll = 0;
        if (s_scroll > max_scroll()) s_scroll = max_scroll();
        s_drag_y = y < LIST_Y ? LIST_Y : (y > LCD_HEIGHT ? LCD_HEIGHT : y);
        int target = (s_drag_y - LIST_Y + s_scroll) / ROW_H;
        if (target >= s_app_count) target = s_app_count - 1;
        if (target < 0) target = 0;
        if (target != s_drag_idx) {
            app_entry_t tmp = s_apps[s_drag_idx];
            if (target > s_drag_idx)
                memmove(&s_apps[s_drag_idx], &s_apps[s_drag_idx + 1], (size_t)(target - s_drag_idx) * sizeof tmp);
            else
                memmove(&s_apps[target + 1], &s_apps[target], (size_t)(s_drag_idx - target) * sizeof tmp);
            s_apps[target] = tmp;
            s_drag_idx = target;
        }
        draw_list();
        gfx_flush_rect(0, LIST_Y, LCD_WIDTH, LIST_H);
        return;
    }
    if (in_list(s_t.x0, s_t.y0) && s_app_count > 0 && s_pressed_row >= 0 && !s_t.dragging &&
        absolute_time_diff_us(s_t.t0, get_absolute_time()) >= REORDER_HOLD_MS * 1000) {
        // Held still on a row: pick it up.
        s_drag_idx = s_pressed_row;
        s_pressed_row = -1;
        s_drag_y = y;
        draw_list();
        gfx_flush_rect(0, LIST_Y, LCD_WIDTH, LIST_H);
        return;
    }
    if (in_list(s_t.x0, s_t.y0) && s_app_count > 0) {
        if (!s_t.dragging && (y - s_t.y0 > 14 || s_t.y0 - y > 14)) {
            s_t.dragging = true;
            set_pressed_row(-1);
        }
        if (s_t.dragging && y != s_t.last_y) {
            s_scroll -= (y - s_t.last_y);
            if (s_scroll < 0) s_scroll = 0;
            if (s_scroll > max_scroll()) s_scroll = max_scroll();
            s_t.last_y = y;
            draw_list();
            gfx_flush_rect(0, LIST_Y, LCD_WIDTH, LIST_H);
        }
        return;
    }
    // Hold on the clock (left) or battery (right) of the status bar to open
    // the clock or power screen.
    if (s_screen == SCR_HOME && s_t.y0 < BAR_H && !s_t.repeated) {
        int dx = x - s_t.x0, dy = y - s_t.y0;
        if (dx * dx + dy * dy > 30 * 30) s_t.repeated = true;   // moved away: cancel
        else if (absolute_time_diff_us(s_t.t0, get_absolute_time()) >= BAR_HOLD_MS * 1000) {
            s_t.repeated = true;
            if (s_t.x0 < 220) open_clock(); else s_screen = SCR_POWER;
            redraw_all();
            return;
        }
    }
    // Finger slid off the button: cancel its highlight.
    if (s_pressed_btn > 0 && button_at(x, y) != s_pressed_btn) set_pressed_btn(-1);
    // Hold on - / + to repeat.
    if ((s_pressed_btn == BTN_CLK_MINUS || s_pressed_btn == BTN_CLK_PLUS) && time_reached(s_t.next_repeat)) {
        adjust_field(s_pressed_btn == BTN_CLK_PLUS ? 1 : -1);
        s_t.repeated = true;
        s_t.next_repeat = make_timeout_time_ms(110);
        redraw_all();
    }
}

static void touch_up(void) {
    if (s_drag_idx >= 0) {   // drop the app being moved and remember the order
        s_drag_idx = -1;
        draw_list();
        gfx_flush_rect(0, LIST_Y, LCD_WIDTH, LIST_H);
        if (!app_save_order(s_apps, s_app_count)) toast("Could not save the order");
        return;
    }
    if (s_screen == SCR_HOME && s_pressed_row >= 0 && !s_t.dragging) {
        int idx = s_pressed_row;
        set_pressed_row(-1);
        launch(idx);
        return;
    }
    set_pressed_row(-1);
    int id = s_pressed_btn;
    set_pressed_btn(-1);
    if (id > 0 && !s_t.repeated) {
        on_button(id);
        return;
    }
    // A tap on the status bar closes the clock or power screen (clock changes
    // are not saved); a tap on an empty list rescans the card.
    if (!s_t.dragging && !s_t.repeated && s_screen != SCR_HOME && s_t.y0 < BAR_H) {
        s_screen = SCR_HOME;
        redraw_all();
    } else if (!s_t.dragging && s_screen == SCR_HOME && in_list(s_t.x0, s_t.y0) && s_app_count <= 0) {
        rescan();
        redraw_all();
    }
}

static void poll_touch(void) {
    int x, y;
    if (touch_read(&x, &y)) {
        s_t.up_count = 0;
        note_activity();
        if (!s_t.down) touch_down(x, y);
        else touch_move(x, y);
        return;
    }
    // Some controllers drop a frame mid-touch; require two empty polls.
    if (s_t.down && ++s_t.up_count >= 2) {
        s_t.down = false;
        touch_up();
    }
}

// ============================================================================
// USB serial console: "time 2026-12-09 15:30[:00]", "status", "ls"

static void serial_poll(void) {
    static char line[64];
    static int len;
    int c;
    while ((c = getchar_timeout_us(0)) != PICO_ERROR_TIMEOUT) {
        if (c == '\r' || c == '\n') {
            line[len] = 0;
            len = 0;
            rtc_time_t t = {0};
            if (sscanf(line, "time %d-%d-%d %d:%d:%d", &t.year, &t.month, &t.day, &t.hour, &t.minute, &t.second) >= 5) {
                printf(pcf85063_set(&t) ? "ok\n" : "rtc write failed\n");
                refresh_sensors();
                if (sys_screen_is_on()) redraw_all();
            } else if (strcmp(line, "status") == 0) {
                refresh_sensors();
                printf("time %04d-%02d-%02d %02d:%02d:%02d%s\n", s_now.year, s_now.month, s_now.day, s_now.hour,
                       s_now.minute, s_now.second, s_time_valid ? "" : " (not set)");
                printf("battery present=%d %d%% %d mV, vbus=%d %d mV, charging=%d state=%d\n",
                       s_pwr.battery_present, s_pwr.percent, s_pwr.vbat_mv, s_pwr.vbus_present, s_pwr.vbus_mv,
                       s_pwr.charging, s_pwr.charge_state);
                printf("keys: boot=%d pwr=%d\n", key_boot_down(), key_pwr_down());
            } else if (strcmp(line, "ls") == 0) {
                rescan();
                for (int i = 0; i < s_app_count; i++) printf("%s (%lu bytes)\n", s_apps[i].file, (unsigned long)s_apps[i].size);
                if (s_app_count <= 0) printf("%s\n", app_store_error());
            } else if (line[0]) {
                printf("commands: time YYYY-MM-DD HH:MM[:SS] | status | ls\n");
            }
        } else if (len < (int)sizeof line - 1) {
            line[len++] = (char)c;
        }
    }
}

// ============================================================================

// The RTC alarm or the Timer countdown fired: start the Alarm or Timer app,
// which rings and clears the flag.
static bool s_alarm_is_timer;

static void on_alarm(void) {
    const char *want = s_alarm_is_timer ? "timer" : "alarm";
    for (int i = 0; i < s_app_count; i++) {
        if (strcasecmp(s_apps[i].name, want) == 0) {
            if (!sys_screen_is_on()) { sys_screen_on(); after_screen_on(); }
            launch(i);
            return;
        }
    }
    if (s_alarm_is_timer) { pcf85063_timer_disable(); toast("Time's up (the Timer app is not on the card)"); }
    else { pcf85063_alarm_clear(); toast("Alarm (the Alarm app is not on the card)"); }
}

static bool alarm_pending(void) {
    if (gpio_get(PIN_RTC_INT)) return false;
    bool timer = pcf85063_timer_service();   // may just start the countdown's second stage
    if (pcf85063_alarm_fired()) { s_alarm_is_timer = false; return true; }
    if (timer) { s_alarm_is_timer = true; return true; }
    return false;
}

// Sleep (hold BOOT for a second on the launcher): screen off, nothing polled
// but the keys and the RTC alarm line, the CPU idles between checks, and no
// automatic power-off, so an alarm set in the RTC can wake the board.
// Wakes on PWR, BOOT or the RTC alarm. Touch does not wake it.
static void enter_sleep(void) {
    if (s_dimmed) amoled_set_brightness(BRIGHT_ON);
    s_dimmed = false;
    sys_screen_off();
    while (key_boot_down()) sleep_ms(20);
    qmi8658_power_down();
    gpio_init(PIN_RTC_INT);
    gpio_set_dir(PIN_RTC_INT, GPIO_IN);
    gpio_pull_up(PIN_RTC_INT);
    axp2101_take_key_events();
    printf("sleep\n");
    // Save power: touch chip asleep, and the processor slowed from 150 to
    // 48 MHz (timers run from the crystal, so sleep_ms stays right; I2C just
    // runs slower).
    touch_sleep();
    stdio_flush();
    set_sys_clock_khz(48000, false);

    bool alarm = false;
    while (true) {
        sleep_ms(100);   // the core waits for the timer (WFE) in between
        if (key_pwr_down() || key_boot_down()) break;
        if (alarm_pending()) { alarm = true; break; }
        serial_poll();
    }
    set_sys_clock_khz(SYS_CLK_KHZ, true);
    touch_init();
    printf("wake%s\n", alarm ? " (alarm)" : "");
    sys_screen_on();
    sys_wait_keys_released();
    s_t = (touch_track_t){0};
    after_screen_on();
    if (alarm) on_alarm();
}

int main(void) {
    int boot_err = app_boot_if_requested();   // may not return

    stdio_init_all();
    board_init();
    sys_wait_keys_released();
    sys_enable_boot_hold(true);
    sys_set_alarm_watch(false);   // handled here: see on_alarm()
    gpio_init(PIN_RTC_INT);
    gpio_set_dir(PIN_RTC_INT, GPIO_IN);
    gpio_pull_up(PIN_RTC_INT);
    qmi8658_power_down();   // apps may have left the motion sensor running
    refresh_sensors();

    gfx_fill_rect(0, 0, LCD_WIDTH, LCD_HEIGHT, C_BG);
    gfx_text_centered(LCD_WIDTH / 2, 200, "Launcher", &font_large, C_TEXT);
    gfx_flush();
    amoled_set_brightness(BRIGHT_ON);

    rescan();
    if (boot_err) {
        char msg[64];
        snprintf(msg, sizeof msg, "App did not start (error %d)", boot_err);
        toast(msg);
    } else if (board_restarted_after_freeze()) {
        toast("Restarted after a freeze");
    }
    redraw_all();
    note_activity();
    if (alarm_pending()) on_alarm();   // e.g. an app handed over to us for the alarm

    absolute_time_t next_status = make_timeout_time_ms(1000);
    while (true) {
        switch (sys_poll()) {
            case SYS_HOME: go_back(); note_activity(); break;
            case SYS_SCREEN_ON: after_screen_on(); break;
            case SYS_SCREEN_OFF: s_screen_off_at = get_absolute_time(); break;
            case SYS_BOOT_HOLD: s_screen = SCR_HOME; enter_sleep(); break;
            default: break;
        }
        serial_poll();

        if (!sys_screen_is_on()) {
            int x, y;
            if (touch_read(&x, &y)) {
                sys_screen_on();
                after_screen_on();
                while (touch_read(&x, &y)) sleep_ms(20);   // swallow the waking touch
                s_t = (touch_track_t){0};
            }
            if (time_reached(next_status)) {
                axp2101_read(&s_pwr);
                next_status = make_timeout_time_ms(1000);
                if (alarm_pending()) { on_alarm(); continue; }
            }
            if (AUTO_POWEROFF_MIN > 0 && !s_pwr.vbus_present &&
                absolute_time_diff_us(s_screen_off_at, get_absolute_time()) > (int64_t)AUTO_POWEROFF_MIN * 60 * 1000000) {
                sys_power_off();
            }
            sleep_ms(30);
            continue;
        }

        poll_touch();

        if (time_reached(next_status)) {
            next_status = make_timeout_time_ms(250);
            int last_sec = s_now.second;
            bool had_toast = s_toast[0] != 0;
            refresh_sensors();
            if (s_now.second != last_sec && alarm_pending()) { on_alarm(); continue; }
            if (s_now.second == last_sec && !had_toast) {
                // nothing visible changed
            } else if (s_screen == SCR_POWER && !s_t.down && s_now.second % 2 == 0) {
                redraw_all();
            } else {
                draw_status_bar();
                gfx_flush_rect(0, 0, LCD_WIDTH, BAR_H);
                if (had_toast) {
                    draw_toast();
                    if (!s_toast[0] && !s_t.down) redraw_all();
                }
            }
        }

        // No card (or a read error): try again every 3 seconds.
        static absolute_time_t next_retry;
        if (s_app_count < 0 && s_screen == SCR_HOME && !s_t.down && time_reached(next_retry)) {
            next_retry = make_timeout_time_ms(3000);
            rescan_ex(true);
            if (s_app_count >= 0) redraw_all();
        }

        int64_t idle_ms = absolute_time_diff_us(s_last_activity, get_absolute_time()) / 1000;
        if (!s_dimmed && idle_ms > DIM_AFTER_MS) {
            s_dimmed = true;
            amoled_set_brightness(BRIGHT_DIM);
        }
        if (idle_ms > SCREEN_OFF_AFTER_MS) go_screen_off();

        sleep_ms(12);
    }
}
