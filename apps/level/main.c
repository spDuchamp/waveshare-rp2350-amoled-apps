// Level and inclinometer.
//
// Lay the board on a surface, screen up. The bubble moves to the high side and
// the screen shows the angle from flat and the slope in percent (15 % = rises
// 15 cm over 100 cm). Standing on its edge against a vertical wall it reads
// 90 degrees. Everything turns green only when the angle reads 0.0.
//
// Calibrate (once): the sensor has a small built-in offset. Put the board down,
// tap Next, turn it 180 degrees in the same spot, tap Next. The surface does
// not have to be level. The result is saved in /level.cfg on the TF card.
// BOOT = back to the launcher, PWR = screen off/on, hold PWR = power off.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "amoled.h"
#include "board.h"
#include "gfx.h"
#include "launcher_api.h"
#include "pico/stdlib.h"
#include "qmi8658.h"
#include "sdcard.h"
#include "syskeys.h"
#include "touch.h"
#include "ui.h"

// Mapping from the sensor's axes to the screen (x right, y down). Flip a sign
// here if the bubble moves the wrong way on your board.
#define SCREEN_X(ax, ay) (ay)
#define SCREEN_Y(ax, ay) (-(ax))

#define CX 184
#define CY 196
#define R_OUT 116
#define FULL_SCALE 10.0f   // degrees at the edge of the dial
#define BUBBLE_R 24
#define CFG_PATH "0:/level.cfg"
#define RAD2DEG 57.29578f

#define C_RING     RGB565(70, 78, 98)

static const ui_rect_t k_cal = {206, 10, 150, 54};
static const ui_rect_t k_dial = {CX - R_OUT - 2, CY - R_OUT - 2, 2 * R_OUT + 4, 2 * R_OUT + 4};
static const ui_rect_t k_read = {0, 318, LCD_WIDTH, LCD_HEIGHT - 318};
// calibration panel (covers the dial and the readout)
static const ui_rect_t k_panel = {0, 76, LCD_WIDTH, LCD_HEIGHT - 76};
static const ui_rect_t k_next = {192, 360, 164, 72};
static const ui_rect_t k_cancel = {12, 360, 164, 72};

static float s_bx, s_by;       // sensor offset in g (x and y axes)
static bool s_calibrated, s_sensor_ok;
static float s_fx, s_fy, s_fz; // filtered acceleration
static bool s_have;

// calibration: 0 off, 1 first position, 2 second position
static int s_cal_step;
static float s_c1x, s_c1y;

// ---- settings file ---------------------------------------------------------------
static void load_cfg(void) {
    if (!sdcard_mount()) return;
    FIL f;
    if (f_open(&f, CFG_PATH, FA_READ) != FR_OK) return;
    char buf[64] = {0};
    UINT n = 0;
    f_read(&f, buf, sizeof buf - 1, &n);
    f_close(&f);
    if (sscanf(buf, "cal %f %f", &s_bx, &s_by) == 2) s_calibrated = true;
}

static bool save_cfg(void) {
    if (!sdcard_mount()) return false;
    FIL f;
    if (f_open(&f, CFG_PATH, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return false;
    char buf[64];
    int len = snprintf(buf, sizeof buf, "cal %.5f %.5f\n", (double)s_bx, (double)s_by);
    UINT n;
    f_write(&f, buf, (UINT)len, &n);
    return f_close(&f) == FR_OK;
}

// ---- sensor ---------------------------------------------------------------------------
// Average of several raw readings over about `ms` milliseconds.
static bool sample(float *x, float *y, float *z, int ms) {
    float sx = 0, sy = 0, sz = 0;
    int n = 0;
    for (int t = 0; t < ms; t += 8) {
        float ax, ay, az;
        if (qmi8658_read_accel(&ax, &ay, &az)) { sx += ax; sy += ay; sz += az; n++; }
        sleep_ms(8);
    }
    if (!n) return false;
    *x = sx / n; *y = sy / n; *z = sz / n;
    return true;
}

typedef struct { float tx, ty, angle, slope; } reading_t;

static reading_t compute(void) {
    reading_t r;
    float ax = s_fx - s_bx, ay = s_fy - s_by, az = fabsf(s_fz);
    float sx = SCREEN_X(ax, ay), sy = SCREEN_Y(ax, ay);
    r.tx = atan2f(sx, az) * RAD2DEG;
    r.ty = atan2f(sy, az) * RAD2DEG;
    r.angle = atan2f(sqrtf(ax * ax + ay * ay), az) * RAD2DEG;
    r.slope = r.angle < 89.95f ? tanf(r.angle / RAD2DEG) * 100.0f : 1e9f;
    return r;
}

static bool is_level(const reading_t *r) { return r->angle < 0.05f; }   // reads 0.0

// ---- drawing ---------------------------------------------------------------------------
static void draw_header(bool pressed) {
    gfx_fill_rect(0, 0, LCD_WIDTH, 74, UI_BG);
    gfx_text(24, 20, "Level", &font_large, UI_TEXT);
    if (s_cal_step == 0) ui_button(k_cal, "Calibrate", &font_body, pressed ? UI_BTN_HI : UI_BTN, UI_TEXT);
    gfx_flush_rect(0, 0, LCD_WIDTH, 74);
}

static int deg_to_px(float d) { return (int)lroundf(d / FULL_SCALE * (R_OUT - BUBBLE_R)); }

// Drawn pixel by pixel like a real bullseye level: a glass vial of yellow-green
// spirit, darker at the rim, with an air bubble that lets the light through,
// a thin dark meniscus round its edge and a highlight on top. The target rings
// are printed on the glass, so they sit over the bubble.
static inline float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

static void draw_dial(const reading_t *r) {
    bool level = is_level(r);
    float bx = (float)deg_to_px(r->tx), by = (float)deg_to_px(r->ty);
    float lim = (float)(R_OUT - BUBBLE_R - 6), d = sqrtf(bx * bx + by * by);
    if (d > lim) { bx *= lim / d; by *= lim / d; }
    float pcx = CX + bx, pcy = CY + by;
    const float br = (float)BUBBLE_R;
    const float r5 = (float)(deg_to_px(5.0f) + BUBBLE_R), r1 = (float)(BUBBLE_R + 5);

    for (int y = k_dial.y; y < k_dial.y + k_dial.h; y++) {
        uint16_t *row = &gfx_fb[y * LCD_WIDTH];
        for (int x = k_dial.x; x < k_dial.x + k_dial.w; x++) {
            float dx = x + 0.5f - CX, dy = y + 0.5f - CY, dc = sqrtf(dx * dx + dy * dy);
            float cr, cg, cb;
            // spirit: bright in the middle, deeper towards the rim, lit from the top left
            float t = dc / R_OUT, lit = clamp01(0.5f - (dx + dy) / (4.0f * R_OUT));
            cr = 196 - 90 * t * t + 30 * lit;
            cg = 222 - 70 * t * t + 22 * lit;
            cb = 52 - 30 * t * t + 20 * lit;
            // the air bubble
            float ex = x + 0.5f - pcx, ey = y + 0.5f - pcy, db = sqrtf(ex * ex + ey * ey);
            float in = clamp01(br - db + 0.5f);
            if (in > 0) {
                float u = db / br;
                float br_r = 236, br_g = 246, br_b = 170;           // light through the bubble
                float k = 0.55f + 0.35f * (1 - u * u);
                float ar = cr + (br_r - cr) * k, ag = cg + (br_g - cg) * k, ab = cb + (br_b - cb) * k;
                float men = clamp01((u - 0.78f) / 0.22f);             // dark meniscus at the edge
                men = men * men * 0.75f;
                ar *= 1 - men; ag *= 1 - men; ab *= 1 - men * 0.6f;
                float hx = ex + 0.38f * br, hy = ey + 0.42f * br;      // highlight, top left
                float hl = clamp01(1.0f - sqrtf(hx * hx * 1.0f + hy * hy * 2.2f) / (0.34f * br));
                ar += (255 - ar) * hl; ag += (255 - ag) * hl; ab += (255 - ab) * hl;
                float gx = ex - 0.45f * br, gy = ey - 0.40f * br;      // faint glint, bottom right
                float gl = 0.45f * clamp01(1.0f - sqrtf(gx * gx * 2.0f + gy * gy) / (0.22f * br));
                ar += (255 - ar) * gl; ag += (255 - ag) * gl; ab += (255 - ab) * gl;
                cr += (ar - cr) * in; cg += (ag - cg) * in; cb += (ab - cb) * in;
            }
            // markings printed on the glass
            float ink = 0;
            ink = fmaxf(ink, 0.8f * clamp01(1.2f - fabsf(dc - r5)));
            float w1 = level ? 2.4f : 1.3f;
            float ring1 = clamp01(w1 - fabsf(dc - r1));
            if (dc < R_OUT - 10) {
                ink = fmaxf(ink, 0.35f * clamp01(1.0f - fabsf(dx)));
                ink = fmaxf(ink, 0.35f * clamp01(1.0f - fabsf(dy)));
            }
            cr *= 1 - ink; cg *= 1 - ink; cb *= 1 - ink;
            if (level) { cr += (255 - cr) * ring1; cg += (255 - cg) * ring1; cb += (255 - cb) * ring1; }
            else { cr *= 1 - 0.85f * ring1; cg *= 1 - 0.85f * ring1; cb *= 1 - 0.85f * ring1; }
            // metal bezel and the edge of the glass
            float bez = clamp01((dc - (R_OUT - 7)) + 0.5f);
            if (bez > 0) {
                float m = 120 + 60 * clamp01(0.5f - (dx + dy) / (2.0f * R_OUT));
                cr += (m - cr) * bez; cg += (m - cg) * bez; cb += (m + 8 - cb) * bez;
            }
            float out = clamp01(dc - R_OUT + 0.5f);
            cr *= 1 - out; cg *= 1 - out; cb *= 1 - out;
            uint16_t c = RGB565((int)(clamp01(cr / 255) * 255), (int)(clamp01(cg / 255) * 255),
                                (int)(clamp01(cb / 255) * 255));
            row[x] = (uint16_t)((c >> 8) | (c << 8));   // the framebuffer holds wire order
        }
    }
    ui_flush(k_dial);
}

static void draw_readout(const reading_t *r) {
    char a[16], s[16];
    gfx_fill_rect(k_read.x, k_read.y, k_read.w, k_read.h, UI_BG);
    if (!s_sensor_ok) {
        gfx_text_centered(LCD_WIDTH / 2, k_read.y + 40, "Motion sensor not found", &font_body, UI_BAD);
        ui_flush(k_read);
        return;
    }
    uint16_t col = is_level(r) ? UI_GOOD : UI_TEXT;
    gfx_text_centered(92, k_read.y + 4, "Angle", &font_small, UI_DIM);
    gfx_text_centered(276, k_read.y + 4, "Slope", &font_small, UI_DIM);
    snprintf(a, sizeof a, "%.1f", (double)r->angle);
    int w = gfx_text_width(a, &font_huge);
    int e = gfx_text(92 - w / 2 - 6, k_read.y + 34, a, &font_huge, col);
    ui_degree(e + 2, k_read.y + 46, 7, col, UI_BG);
    if (r->slope < 1000.0f) snprintf(s, sizeof s, "%.*f%%", r->slope < 10.0f ? 1 : 0, (double)r->slope);
    else snprintf(s, sizeof s, "--");
    gfx_text_centered(276, k_read.y + 34, s, &font_huge, col);
    gfx_fill_rect(LCD_WIDTH / 2 - 1, k_read.y + 10, 2, 90, UI_PANEL);
    if (!s_calibrated)
        gfx_text_centered(LCD_WIDTH / 2, k_read.y + 104, "Not calibrated yet", &font_small, UI_WARN);
    ui_flush(k_read);
}

static void draw_cal_panel(const char *status) {
    gfx_fill_rect(k_panel.x, k_panel.y, k_panel.w, k_panel.h, UI_BG);
    const char *title = s_cal_step == 1 ? "Step 1 of 2" : "Step 2 of 2";
    gfx_text_centered(LCD_WIDTH / 2, 96, title, &font_large, UI_ACCENT);
    const char *l1, *l2, *l3;
    if (s_cal_step == 1) { l1 = "Put the board down on a"; l2 = "steady surface. It doesn't"; l3 = "need to be level."; }
    else { l1 = "Turn the board around"; l2 = "180 degrees, in the same"; l3 = "spot, then tap Next."; }
    gfx_text_centered(LCD_WIDTH / 2, 160, l1, &font_body, UI_TEXT);
    gfx_text_centered(LCD_WIDTH / 2, 196, l2, &font_body, UI_TEXT);
    gfx_text_centered(LCD_WIDTH / 2, 232, l3, &font_body, UI_TEXT);
    if (status) gfx_text_centered(LCD_WIDTH / 2, 296, status, &font_body, UI_WARN);
    ui_button(k_cancel, "Cancel", &font_body, UI_BTN, UI_TEXT);
    ui_button(k_next, "Next", &font_body, UI_BTN_HI, UI_TEXT);
    ui_flush(k_panel);
}

static void draw_all(void) {
    gfx_fill_rect(0, 0, LCD_WIDTH, LCD_HEIGHT, UI_BG);
    gfx_flush();
    draw_header(false);
    if (s_cal_step) draw_cal_panel(NULL);
    else { reading_t r = compute(); draw_dial(&r); draw_readout(&r); }
}

// ---- main ------------------------------------------------------------------------------
static void cal_next(void) {
    draw_cal_panel("Hold still...");
    float x, y, z;
    if (!sample(&x, &y, &z, 1500)) { s_cal_step = 0; draw_all(); return; }
    if (s_cal_step == 1) {
        s_c1x = x; s_c1y = y;
        s_cal_step = 2;
        draw_cal_panel(NULL);
    } else {
        // Turning 180 degrees flips the sign of the real tilt but not the
        // sensor's own offset, so the average is the offset.
        s_bx = (s_c1x + x) / 2;
        s_by = (s_c1y + y) / 2;
        s_calibrated = true;
        s_cal_step = 0;
        bool saved = save_cfg();
        draw_all();
        if (!saved) {
            gfx_text_centered(LCD_WIDTH / 2, 420, "Calibrated (no TF card, not saved)", &font_small, UI_WARN);
            gfx_flush_rect(0, 418, LCD_WIDTH, 30);
        }
    }
}

int main(void) {
    stdio_init_all();
    board_init();
    sys_wait_keys_released();
    s_sensor_ok = qmi8658_init();
    load_cfg();
    if (s_sensor_ok) { float x, y, z; if (sample(&x, &y, &z, 80)) { s_fx = x; s_fy = y; s_fz = z; s_have = true; } }
    draw_all();
    amoled_set_brightness(200);

    bool was_down = false;
    int pressed = -1;   // 0 calibrate, 1 cancel, 2 next
    absolute_time_t next_frame = get_absolute_time();
    float accx = 0, accy = 0, accz = 0;
    int accn = 0, frame = 0;

    while (true) {
        switch (sys_poll()) {
            case SYS_HOME:
                if (s_cal_step) { s_cal_step = 0; draw_all(); break; }
                amoled_set_brightness(0);
                return_to_launcher();
                break;
            case SYS_SCREEN_ON: draw_all(); break;
            default: break;
        }
        if (!sys_screen_is_on()) {
            int x, y;
            if (touch_read(&x, &y)) { sys_screen_on(); draw_all(); while (touch_read(&x, &y)) sleep_ms(20); }
            sleep_ms(30);
            continue;
        }

        int x = 0, y = 0;
        bool down = touch_read(&x, &y);
        if (down && !was_down) {
            pressed = -1;
            if (!s_cal_step && ui_hit(k_cal, x, y)) { pressed = 0; draw_header(true); }
            else if (s_cal_step && ui_hit(k_cancel, x, y)) pressed = 1;
            else if (s_cal_step && ui_hit(k_next, x, y)) pressed = 2;
        }
        if (!down && was_down) {
            if (pressed == 0) { s_cal_step = 1; draw_all(); }
            else if (pressed == 1) { s_cal_step = 0; draw_all(); }
            else if (pressed == 2) cal_next();
            pressed = -1;
        }
        was_down = down;

        // read the sensor about every 8 ms and average
        float ax, ay, az;
        if (s_sensor_ok && qmi8658_read_accel(&ax, &ay, &az)) { accx += ax; accy += ay; accz += az; accn++; }

        if (time_reached(next_frame)) {
            next_frame = make_timeout_time_ms(50);
            if (accn) {
                ax = accx / accn; ay = accy / accn; az = accz / accn;
                accx = accy = accz = 0; accn = 0;
                if (!s_have) { s_fx = ax; s_fy = ay; s_fz = az; s_have = true; }
                s_fx += (ax - s_fx) * 0.2f;
                s_fy += (ay - s_fy) * 0.2f;
                s_fz += (az - s_fz) * 0.2f;
            }
            if (!s_cal_step) {
                reading_t r = compute();
                draw_dial(&r);
                if (++frame % 3 == 0) draw_readout(&r);
            }
        }
        sleep_ms(8);
    }
}
