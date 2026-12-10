// Tuner: listens through the microphone and shows the nearest note, its
// octave, the frequency, and how many cents sharp or flat you are on a needle.
// The needle turns green within 5 cents. Pitch is found with the YIN method
// (de Cheveigne and Kawahara, 2002) on the signal halved to 12 kHz, which
// covers about 40 Hz (low E on a bass) to 1 kHz. Tap the A4 value at the
// bottom to cycle the reference: 440, 441, 442, 432, 435, 438 Hz.
// BOOT = back, PWR = screen off/on.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "amoled.h"
#include "audio.h"
#include "board.h"
#include "gfx.h"
#include "launcher_api.h"
#include "pico/stdlib.h"
#include "syskeys.h"
#include "touch.h"
#include "ui.h"

#define FS 12000                 // analysis rate after halving
#define WIN 1024                 // YIN window (85 ms)
#define TAU_MIN 12               // 1000 Hz
#define TAU_MAX 300              // 40 Hz
#define HIST (WIN + TAU_MAX + 2)
#define YIN_THRESH 0.15f
#define GATE 40.0f               // RMS below this counts as silence (the mic is quiet)

static float s_ring[HIST];       // 12 kHz history, written round and round
static int s_wr;
static float s_x[HIST];          // the history in order, newest at the end, for analysis
static float s_d[TAU_MAX + 2];
static int s_fill;
static bool s_audio;

static const int k_refs[] = {440, 441, 442, 432, 435, 438};
static int s_ref_i;
static const ui_rect_t k_ref = {84, 382, 200, 52};

static const char *k_names[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};

// Takes new 24 kHz samples, halves the rate (pair average) into the history.
static void feed(const int16_t *b, int n) {
    static int odd = 0;
    static float keep;
    for (int i = 0; i < n; i++) {
        if (!odd) { keep = b[i]; odd = 1; continue; }
        odd = 0;
        s_ring[s_wr] = 0.5f * (keep + b[i]);
        s_wr = (s_wr + 1) % HIST;
        if (s_fill < HIST) s_fill++;
    }
}

// YIN on the newest WIN samples. Returns Hz, or 0 if no clear pitch.
static float detect(float *rms_out) {
    memcpy(s_x, s_ring + s_wr, (HIST - s_wr) * sizeof(float));
    memcpy(s_x + (HIST - s_wr), s_ring, s_wr * sizeof(float));
    const float *x = s_x + (HIST - WIN - TAU_MAX);
    float mean = 0;
    for (int i = 0; i < WIN + TAU_MAX; i++) mean += x[i];
    mean /= (WIN + TAU_MAX);
    float e = 0;
    for (int i = TAU_MAX; i < WIN + TAU_MAX; i++) { float v = x[i] - mean; e += v * v; }
    float rms = sqrtf(e / WIN);
    *rms_out = rms;
    if (rms < GATE) return 0;

    // difference function, then cumulative mean normalised
    float run = 0;
    s_d[0] = 1;
    int best = -1;
    for (int tau = 1; tau <= TAU_MAX; tau++) {
        float sum = 0;
        const float *a = x, *b = x + tau;
        for (int i = 0; i < WIN; i++) { float dlt = a[i] - b[i]; sum += dlt * dlt; }
        run += sum;
        s_d[tau] = run > 0 ? sum * tau / run : 1;
    }
    for (int tau = TAU_MIN; tau < TAU_MAX; tau++) {
        if (s_d[tau] < YIN_THRESH) {
            while (tau + 1 < TAU_MAX && s_d[tau + 1] < s_d[tau]) tau++;   // to the bottom of this dip
            best = tau;
            break;
        }
    }
    if (best < 0) return 0;
    // parabolic interpolation around the minimum
    float a = s_d[best - 1], b = s_d[best], c = s_d[best + 1];
    float den = a - 2 * b + c, shift = fabsf(den) > 1e-9f ? 0.5f * (a - c) / den : 0;
    return (float)FS / ((float)best + shift);
}

// ---- drawing -------------------------------------------------------------------------
#define GAUGE_CX 184
#define GAUGE_CY 352
#define GAUGE_R 140

static void draw_ref(void) {
    char b[24];
    snprintf(b, sizeof b, "A4 = %d Hz", k_refs[s_ref_i]);
    gfx_fill_rect(0, k_ref.y, LCD_WIDTH, k_ref.h, UI_BG);
    ui_button(k_ref, b, &font_body, UI_PANEL, UI_DIM);
}

// One frame: arc scale, needle at `cents` (-50..50), note name, octave, Hz.
static void draw(bool have, int note, int octave, float cents, float hz) {
    gfx_fill_rect(0, 0, LCD_WIDTH, k_ref.y - 4, UI_BG);
    bool in = have && fabsf(cents) <= 5.0f;
    uint16_t accent = !have ? RGB565(60, 66, 84) : in ? UI_GOOD : fabsf(cents) <= 20 ? UI_WARN : UI_BAD;

    // scale: ticks every 10 cents on an arc from -50 (left) to +50 (right)
    for (int c = -50; c <= 50; c += 5) {
        float a = (float)c / 50.0f * 1.05f;           // radians either side of straight up
        float sn = sinf(a), cs = cosf(a);
        int len = c % 10 == 0 ? 22 : 12, th = c == 0 ? 5 : 3;
        uint16_t col = c == 0 ? UI_GOOD : RGB565(80, 88, 110);
        for (int k = 0; k < len; k++) {
            int px = GAUGE_CX + (int)lroundf(sn * (GAUGE_R - k)), py = GAUGE_CY - (int)lroundf(cs * (GAUGE_R - k));
            gfx_fill_rect(px - th / 2, py - th / 2, th, th, col);
        }
    }
    gfx_text(30, GAUGE_CY - 100, "-", &font_large, UI_DIM);    // flat side
    gfx_text_right(LCD_WIDTH - 30, GAUGE_CY - 104, "+", &font_large, UI_DIM);

    // note name in the middle, octave small beside it
    if (have) {
        const char *nm = k_names[note];
        int w = gfx_text_width(nm, &font_note);
        int x = GAUGE_CX - w / 2;
        gfx_text(x, -24, nm, &font_note, in ? UI_GOOD : UI_TEXT);
        char o[8];
        snprintf(o, sizeof o, "%d", octave);
        gfx_text(x + w + 4, 84, o, &font_large, UI_DIM);
    } else {
        gfx_text_centered(GAUGE_CX, 70, "Play a note", &font_body, UI_DIM);
    }

    // needle
    float a = (have ? cents : 0) / 50.0f * 1.05f;
    float sn = sinf(a), cs = cosf(a);
    for (int k = 18; k < GAUGE_R - 4; k += 2) {
        int px = GAUGE_CX + (int)lroundf(sn * k), py = GAUGE_CY - (int)lroundf(cs * k);
        int th = k < GAUGE_R - 30 ? 4 : 6;
        gfx_fill_rect(px - th / 2, py - th / 2, th, th, accent);
    }
    gfx_fill_circle(GAUGE_CX, GAUGE_CY, 10, accent);

    char b[32];
    if (have) snprintf(b, sizeof b, "%.1f Hz   %+d cents", (double)hz, (int)lroundf(cents));
    else b[0] = 0;
    gfx_text_centered(GAUGE_CX, 146, b, &font_body, UI_DIM);
    gfx_flush_rect(0, 0, LCD_WIDTH, k_ref.y - 4);
}

int main(void) {
    stdio_init_all();
    board_init();
    sys_wait_keys_released();
    gfx_fill_rect(0, 0, LCD_WIDTH, LCD_HEIGHT, UI_BG);
    s_audio = audio_init();
    if (s_audio) audio_rec_start();
    draw(false, 0, 0, 0, 0);
    draw_ref();
    gfx_flush();
    amoled_set_brightness(200);

    static int16_t buf[1024];
    float shown_cents = 0;
    int hold_note = -1, hold_oct = 0, miss = 0;
    float hold_hz = 0;
    bool was_down = false;
    int sx = 0, sy = 0;
    absolute_time_t next = get_absolute_time();

    while (true) {
        switch (sys_poll()) {
            case SYS_HOME: audio_stop(); amoled_set_brightness(0); return_to_launcher(); break;
            case SYS_SCREEN_ON: draw_ref(); break;
            default: break;
        }
        if (!sys_screen_is_on()) {
            int x, y;
            if (s_audio) while (audio_rec_read(buf, 1024) > 0) {}
            if (touch_read(&x, &y)) { sys_screen_on(); while (touch_read(&x, &y)) sleep_ms(20); }
            sleep_ms(30);
            continue;
        }

        if (s_audio) {
            int n;
            while ((n = audio_rec_read(buf, 1024)) > 0) feed(buf, n);
        }

        if (s_fill >= HIST && time_reached(next)) {
            next = make_timeout_time_ms(60);
            float rms, hz = detect(&rms);
            if (hz > 0) {
                float ref = (float)k_refs[s_ref_i];
                float midi = 69.0f + 12.0f * log2f(hz / ref);
                int m = (int)lroundf(midi);
                float cents = (midi - (float)m) * 100.0f;
                if (m == hold_note) shown_cents += (cents - shown_cents) * 0.35f;   // steady the needle
                else shown_cents = cents;
                hold_note = m; hold_hz = hz; miss = 0;
                hold_oct = m / 12 - 1;
            } else if (++miss > 12) {
                hold_note = -1;   // about 0.7 s of nothing: clear
            }
            if (hold_note >= 0) draw(true, ((hold_note % 12) + 12) % 12, hold_oct, shown_cents, hold_hz);
            else draw(false, 0, 0, 0, 0);
        }

        int x = 0, y = 0;
        bool down = touch_read(&x, &y);
        if (down && !was_down) { sx = x; sy = y; }
        if (!down && was_down && ui_hit(k_ref, sx, sy)) {
            s_ref_i = (s_ref_i + 1) % (int)(sizeof k_refs / sizeof k_refs[0]);
            draw_ref();
            ui_flush(k_ref);
        }
        was_down = down;
        sleep_ms(5);
    }
}
