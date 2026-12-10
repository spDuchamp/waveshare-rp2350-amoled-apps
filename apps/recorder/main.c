// Recorder: records the built-in microphone to WAV files (24 kHz, 16-bit mono)
// in /recordings on the TF card, named by date and time, e.g.
// /recordings/20261209154207.wav. The list shows all recordings; tap one
// to play it on the speaker or delete it.
//
// While looping (hold the play button), tilt the board: left side down = faster (up to 8x), right side
// down = slower (down to 1/8x), top edge up =
// higher pitch, top edge down = lower pitch (speed and pitch change
// independently). Hold the play button to play in a loop.
// BOOT = back (stops and saves a recording first), PWR = screen off/on
// (recording carries on), hold PWR = power off.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "amoled.h"
#include "audio.h"
#include "board.h"
#include "gfx.h"
#include "launcher_api.h"
#include "pcf85063.h"
#include "pico/stdlib.h"
#include "qmi8658.h"
#include "sdcard.h"
#include "syskeys.h"
#include "touch.h"
#include "ui.h"

#define REC_DIR   "0:/recordings"
#define MAX_RECS  100
#define HDR_H     76
#define ROW_H     92
#define LIST_Y    (HDR_H + 4)
#define LIST_H    (LCD_HEIGHT - LIST_Y)
#define CHUNK     4096           // samples per TF card write/read

typedef struct { char name[28]; uint32_t size; } rec_t;
typedef enum { SCR_MAIN, SCR_LIST, SCR_PLAY } screen_t;

static screen_t s_screen = SCR_MAIN;
static rec_t s_recs[MAX_RECS];
static int s_rec_count;
static int s_scroll, s_sel = -1;
static int16_t s_buf[CHUNK];
static bool s_audio_ok, s_card_ok;
static char s_msg[64];

// recording state
static bool s_recording;
static FIL s_file;
static uint32_t s_rec_samples;
static char s_rec_name[28];
// playback state
static bool s_playing, s_play_eof, s_confirm_delete, s_loop;
static uint32_t s_play_total, s_play_read;
static bool s_imu_ok;

static void agc_reset(void);

// ---- playback effects: speed by resampling, pitch by a two-tap delay-line
// pitch shifter (corrects the pitch change the resampling causes) -------------
#define PS_N 4096          // delay line length (power of two)
#define PS_W 1024.0f       // window, about 43 ms
#define QUEUE_MAX 3000     // keep only ~125 ms queued so tilting responds quickly
static float s_dl[PS_N];
static int s_dw;
static float s_phase;
static float s_speed = 1.0f, s_semis = 0.0f;   // targets from the motion sensor
static double s_fpos;                           // read position in the file, in samples
static int s_src_base, s_src_len;               // s_buf holds file samples [base, base+len)

// Mapping from the sensor's axes to the screen, same as the Level app.
#define SCREEN_X(ax, ay) (-(ay))
#define SCREEN_Y(ax, ay) (-(ax))

static const ui_rect_t k_hdr_btn = {240, 12, 116, 54};       // "List" / "Back"
static const ui_rect_t k_big = {184 - 80, 116, 160, 160};     // record / play button
static const ui_rect_t k_delete = {24, 368, 320, 66};
static const ui_rect_t k_seek = {16, 284, 336, 44};          // progress bar, tap or drag to jump
// WAV files on a FAT32 card stop at 4 GB: 24 hours at 24 kHz, 16-bit mono.
#define MAX_REC_SAMPLES (24u * 3600u * AUDIO_RATE)
static bool s_hit_limit;

// ---- helpers ------------------------------------------------------------------------
static void pretty_name(const char *file, char *out, size_t n) {
    int y, mo, d, h, mi, s;
    // "20261209154207.wav" -> "2026-12-09  15:42:07"
    if (sscanf(file, "%4d%2d%2d%2d%2d%2d", &y, &mo, &d, &h, &mi, &s) == 6)
        snprintf(out, n, "%04d-%02d-%02d  %02d:%02d:%02d", y, mo, d, h, mi, s);
    else
        snprintf(out, n, "%.27s", file);
}

static void fmt_time(uint32_t secs, char *out, size_t n) {
    if (secs >= 3600) snprintf(out, n, "%lu:%02lu:%02lu", (unsigned long)(secs / 3600), (unsigned long)(secs / 60 % 60), (unsigned long)(secs % 60));
    else snprintf(out, n, "%02lu:%02lu", (unsigned long)(secs / 60), (unsigned long)(secs % 60));
}

static uint32_t rec_secs(uint32_t size) { return size > 44 ? (size - 44) / 2 / AUDIO_RATE : 0; }

static int cmp_desc(const void *a, const void *b) { return strcmp(((const rec_t *)b)->name, ((const rec_t *)a)->name); }

static void scan(void) {
    s_rec_count = 0;
    s_card_ok = sdcard_mount();
    if (!s_card_ok) return;
    sdcard_mkdir(REC_DIR);
    DIR dir;
    FILINFO fi;
    if (f_opendir(&dir, REC_DIR) != FR_OK) return;
    while (s_rec_count < MAX_RECS && f_readdir(&dir, &fi) == FR_OK && fi.fname[0]) {
        size_t l = strlen(fi.fname);
        if ((fi.fattrib & AM_DIR) || l < 5 || l >= sizeof s_recs[0].name || strcasecmp(fi.fname + l - 4, ".wav")) continue;
        strcpy(s_recs[s_rec_count].name, fi.fname);
        s_recs[s_rec_count].size = (uint32_t)fi.fsize;
        s_rec_count++;
    }
    f_closedir(&dir);
    qsort(s_recs, (size_t)s_rec_count, sizeof s_recs[0], cmp_desc);
}

static void put32(uint8_t *p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }

static void wav_header(uint8_t *h, uint32_t samples) {
    uint32_t data = samples * 2;
    memcpy(h, "RIFF", 4); put32(h + 4, 36 + data); memcpy(h + 8, "WAVEfmt ", 8);
    put32(h + 16, 16); h[20] = 1; h[21] = 0; h[22] = 1; h[23] = 0;   // PCM, mono
    put32(h + 24, AUDIO_RATE); put32(h + 28, AUDIO_RATE * 2);
    h[32] = 2; h[33] = 0; h[34] = 16; h[35] = 0;
    memcpy(h + 36, "data", 4); put32(h + 40, data);
}

// ---- drawing --------------------------------------------------------------------------
static void draw_header(const char *title, const char *btn, bool pressed) {
    gfx_fill_rect(0, 0, LCD_WIDTH, HDR_H, UI_BG);
    gfx_text(24, 20, title, &font_large, UI_TEXT);
    if (btn) ui_button(k_hdr_btn, btn, &font_body, pressed ? UI_BTN_HI : UI_BTN, UI_TEXT);
}

static void draw_big_button(bool pressed) {
    int cx = k_big.x + k_big.w / 2, cy = k_big.y + k_big.h / 2;
    gfx_fill_rect(k_big.x, k_big.y, k_big.w, k_big.h, UI_BG);
    gfx_fill_circle(cx, cy, 78, pressed ? UI_TEXT : RGB565(70, 78, 98));
    gfx_fill_circle(cx, cy, 72, RGB565(16, 18, 26));
    if (s_screen == SCR_MAIN) {
        if (s_recording) gfx_fill_round_rect(cx - 30, cy - 30, 60, 60, 10, UI_BAD);
        else gfx_fill_circle(cx, cy, 52, UI_BAD);
    } else {
        if (s_playing) gfx_fill_round_rect(cx - 28, cy - 28, 56, 56, 8, UI_TEXT);
        else gfx_fill_triangle(cx - 22, cy - 36, cx - 22, cy + 36, cx + 40, cy, UI_GOOD);
    }
    ui_flush(k_big);
}

static void draw_meter(int peak) {
    const int x = 40, y = 384, w = LCD_WIDTH - 80, h = 26;
    float db = peak > 0 ? 20.0f * log10f((float)peak / 32767.0f) : -60.0f;
    float f = (db + 60.0f) / 60.0f;
    if (f < 0) f = 0;
    if (f > 1) f = 1;
    int fw = (int)(f * w);
    gfx_fill_rect(x - 4, y - 4, w + 8, h + 8, UI_BG);
    gfx_fill_round_rect(x, y, w, h, 12, UI_PANEL);
    if (fw > 12) gfx_fill_round_rect(x, y, fw, h, 12, db > -3 ? UI_BAD : (db > -12 ? UI_WARN : UI_GOOD));
    gfx_flush_rect(x - 4, y - 4, w + 8, h + 8);
}

static void draw_main_status(void) {
    char t[24];
    gfx_fill_rect(0, 290, LCD_WIDTH, 84, UI_BG);
    if (s_recording) {
        fmt_time(s_rec_samples / AUDIO_RATE, t, sizeof t);
        gfx_text_centered(LCD_WIDTH / 2, 292, t, &font_huge, UI_TEXT);
    } else {
        const char *m = s_msg[0] ? s_msg
                        : !s_audio_ok ? "Audio chip not found"
                        : !s_card_ok  ? "No TF card"
                                      : "Tap to record";
        gfx_text_centered(LCD_WIDTH / 2, 306, m, &font_body, (s_msg[0] || (s_audio_ok && s_card_ok)) ? UI_DIM : UI_BAD);
    }
    gfx_flush_rect(0, 290, LCD_WIDTH, 84);
}

static void draw_main(void) {
    char b[24];
    snprintf(b, sizeof b, "List (%d)", s_rec_count);
    gfx_fill_rect(0, 0, LCD_WIDTH, LCD_HEIGHT, UI_BG);
    draw_header("Recorder", s_recording ? NULL : b, false);
    gfx_flush();
    draw_big_button(false);
    draw_main_status();
    if (!s_recording) gfx_fill_rect(0, 376, LCD_WIDTH, 44, UI_BG), gfx_flush_rect(0, 376, LCD_WIDTH, 44);
}

static void draw_list(void) {
    gfx_fill_rect(0, 0, LCD_WIDTH, LCD_HEIGHT, UI_BG);
    draw_header("Recordings", "Back", false);
    if (s_rec_count == 0) {
        gfx_text_centered(LCD_WIDTH / 2, 200, "No recordings yet", &font_body, UI_DIM);
    }
    for (int i = 0; i < s_rec_count; i++) {
        int y = LIST_Y + i * ROW_H - s_scroll;
        if (y + ROW_H <= LIST_Y || y >= LCD_HEIGHT) continue;
        char name[32], info[40], dur[16];
        pretty_name(s_recs[i].name, name, sizeof name);
        fmt_time(rec_secs(s_recs[i].size), dur, sizeof dur);
        snprintf(info, sizeof info, "%s   %lu KB", dur, (unsigned long)(s_recs[i].size / 1024));
        gfx_fill_round_rect(12, y + 4, LCD_WIDTH - 24, ROW_H - 8, 18, i == s_sel ? UI_BTN_HI : UI_PANEL);
        gfx_text(32, y + 14, name, &font_body, UI_TEXT);
        gfx_text(32, y + 50, info, &font_small, UI_DIM);
    }
    gfx_fill_rect(0, 0, LCD_WIDTH, LIST_Y, UI_BG);   // rows scrolled under the header
    draw_header("Recordings", "Back", false);
    gfx_flush();
}

static void draw_play_progress(void) {
    uint32_t played = s_playing ? (uint32_t)s_fpos : 0;
    if (played > s_play_total) played = s_play_total;
    char a[16], b[16];
    fmt_time(played / AUDIO_RATE, a, sizeof a);
    fmt_time(s_play_total / AUDIO_RATE, b, sizeof b);
    const int x = 32, y = 300, w = LCD_WIDTH - 64;
    gfx_fill_rect(0, y - 6, LCD_WIDTH, 64, UI_BG);
    gfx_fill_round_rect(x, y, w, 14, 7, UI_PANEL);
    int fw = s_play_total ? (int)((uint64_t)w * played / s_play_total) : 0;
    if (fw > 14) gfx_fill_round_rect(x, y, fw, 14, 7, UI_ACCENT);
    gfx_text(x, y + 24, a, &font_small, UI_DIM);
    gfx_text_right(x + w, y + 24, b, &font_small, UI_DIM);
    char fx[40];
    if (!s_playing) snprintf(fx, sizeof fx, "Long press to loop");
    else {
        int semis = (int)lroundf(s_semis);
        if (s_loop) snprintf(fx, sizeof fx, "Loop  %.2fx  %s%d", (double)s_speed, semis > 0 ? "+" : "", semis);
        else snprintf(fx, sizeof fx, "Long press to loop");
    }
    gfx_text_centered(LCD_WIDTH / 2, y + 24, fx, &font_small, s_playing && s_loop ? UI_ACCENT : UI_DIM);
    gfx_flush_rect(0, y - 6, LCD_WIDTH, 64);
}

static void draw_delete(bool pressed) {
    gfx_fill_rect(k_delete.x, k_delete.y, k_delete.w, k_delete.h, UI_BG);
    ui_button(k_delete, s_confirm_delete ? "Tap again to delete" : "Delete", &font_body,
              pressed || s_confirm_delete ? UI_BAD : UI_RED_BTN, UI_TEXT);
    ui_flush(k_delete);
}

static void draw_play(void) {
    char name[32];
    pretty_name(s_recs[s_sel].name, name, sizeof name);
    gfx_fill_rect(0, 0, LCD_WIDTH, LCD_HEIGHT, UI_BG);
    draw_header("Play", "Back", false);
    gfx_text_centered(LCD_WIDTH / 2, 76, name, &font_body, UI_DIM);
    gfx_flush();
    draw_big_button(false);
    draw_play_progress();
    draw_delete(false);
}

static void redraw(void) {
    if (s_screen == SCR_MAIN) draw_main();
    else if (s_screen == SCR_LIST) draw_list();
    else draw_play();
}

// ---- recording --------------------------------------------------------------------------
static void rec_write_header(void) {
    uint8_t h[44];
    wav_header(h, s_rec_samples);
    FSIZE_t pos = f_tell(&s_file);
    UINT n;
    f_lseek(&s_file, 0);
    f_write(&s_file, h, 44, &n);
    f_lseek(&s_file, pos);
}

static void rec_start(void) {
    s_msg[0] = 0;
    if (!s_audio_ok) return;
    if (!sdcard_mount()) { s_card_ok = false; draw_main_status(); return; }
    s_card_ok = true;
    sdcard_mkdir(REC_DIR);
    rtc_time_t t;
    if (!pcf85063_get(&t)) t = (rtc_time_t){2026, 1, 1, 0, 0, 0, 0};
    snprintf(s_rec_name, sizeof s_rec_name, "%04d%02d%02d%02d%02d%02d.wav", t.year, t.month, t.day, t.hour,
             t.minute, t.second);
    char path[64];
    snprintf(path, sizeof path, REC_DIR "/%s", s_rec_name);
    if (f_open(&s_file, path, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) {
        snprintf(s_msg, sizeof s_msg, "Could not create file");
        draw_main_status();
        return;
    }
    uint8_t h[44];
    wav_header(h, 0);
    UINT n;
    f_write(&s_file, h, 44, &n);
    s_rec_samples = 0;
    s_recording = true;
    s_hit_limit = false;
    agc_reset();
    audio_rec_start();
    draw_main();
}

// Automatic gain with a compressor and limiter, applied while recording. The
// mic comes in quiet, so speech is brought up to a strong level (up to 24x,
// +28 dB) while loud sounds are turned down quickly and peaks are rounded off
// instead of clipping. In near silence the gain is held low so the hiss of
// the room is not pumped up between words.
#define AGC_TARGET   20000.0f   // level the envelope is brought to
#define AGC_MAX      24.0f
#define AGC_QUIET    140.0f     // below this the input counts as silence
#define AGC_QUIET_MAX 3.0f
#define LIMIT_KNEE   24000.0f
static float s_agc_gain = 6.0f, s_agc_env;
static int s_out_peak;

static void agc_reset(void) { s_agc_gain = 6.0f; s_agc_env = 0; s_out_peak = 0; }

static void agc(int16_t *b, int n) {
    float g = s_agc_gain, env = s_agc_env;
    for (int i = 0; i < n; i++) {
        float x = (float)b[i], a = fabsf(x);
        env += (a - env) * (a > env ? 0.02f : 0.00025f);      // ~2 ms attack, ~170 ms release
        float want = AGC_TARGET / (env > 1.0f ? env : 1.0f);
        if (want > AGC_MAX) want = AGC_MAX;
        if (env < AGC_QUIET && want > AGC_QUIET_MAX) want = AGC_QUIET_MAX;
        if (want < 1.0f) want = 1.0f;
        g += (want - g) * (want < g ? 0.01f : 0.00006f);       // turn down fast, up over ~0.7 s
        float y = x * g, ay = fabsf(y);
        if (ay > LIMIT_KNEE) {                                  // soft limiter above the knee
            float over = ay - LIMIT_KNEE;
            ay = LIMIT_KNEE + over / (1.0f + over / (32767.0f - LIMIT_KNEE));
            if (ay > 32767.0f) ay = 32767.0f;
            y = y < 0 ? -ay : ay;
        }
        int v = (int)y;
        b[i] = (int16_t)v;
        if (v < 0) v = -v;
        if (v > s_out_peak) s_out_peak = v;
    }
    s_agc_gain = g;
    s_agc_env = env;
}

// Moves recorded audio to the card. Returns false if writing failed.
static bool rec_pump(bool all) {
    while (true) {
        int n = audio_rec_read(s_buf, CHUNK);
        if (n == 0) return true;
        if (s_rec_samples + (uint32_t)n > MAX_REC_SAMPLES) { s_hit_limit = true; return false; }
        agc(s_buf, n);
        UINT w;
        if (f_write(&s_file, s_buf, (UINT)n * 2, &w) != FR_OK || w != (UINT)n * 2) return false;
        s_rec_samples += (uint32_t)n;
        if (!all && n < CHUNK) return true;
    }
}

static void rec_stop(bool write_ok) {
    audio_stop();
    if (write_ok) write_ok = rec_pump(true);
    rec_write_header();
    f_close(&s_file);
    s_recording = false;
    char nice[32], d[16];
    pretty_name(s_rec_name, nice, sizeof nice);
    fmt_time(s_rec_samples / AUDIO_RATE, d, sizeof d);
    if (s_hit_limit) snprintf(s_msg, sizeof s_msg, "24 h limit: saved %s", d);
    else if (write_ok) snprintf(s_msg, sizeof s_msg, "Saved %s", d);
    else snprintf(s_msg, sizeof s_msg, "Card full or write error");
    scan();
}

// ---- playback ---------------------------------------------------------------------------
static void play_stop(void) {
    audio_stop();
    if (s_playing) f_close(&s_file);
    s_playing = false;
}

static void src_load(int start) {
    UINT n = 0;
    f_lseek(&s_file, 44 + (FSIZE_t)start * 2);
    f_read(&s_file, s_buf, CHUNK * 2, &n);
    s_src_base = start;
    s_src_len = (int)(n / 2);
}

static bool src_advance(void) {   // next chunk, keeping the last sample for interpolation
    if (s_src_len < 1) return false;
    s_buf[0] = s_buf[s_src_len - 1];
    s_src_base += s_src_len - 1;
    UINT n = 0;
    f_read(&s_file, s_buf + 1, (CHUNK - 1) * 2, &n);
    s_src_len = 1 + (int)(n / 2);
    return n > 0;
}

// Next input sample at the current speed. False at the end (unless looping).
static bool src_get(float *out) {
    if (s_fpos >= (double)s_play_total) {
        if (!s_loop || s_play_total == 0) return false;
        s_fpos -= s_play_total;
    }
    int i = (int)s_fpos;
    if (i < s_src_base || i >= s_src_base + s_src_len + CHUNK) src_load(i);
    while (i + 1 >= s_src_base + s_src_len)
        if (!src_advance()) break;
    if (i >= s_src_base + s_src_len) { s_fpos = s_play_total; return src_get(out); }
    float a = s_buf[i - s_src_base];
    float b = i + 1 < s_src_base + s_src_len ? s_buf[i + 1 - s_src_base] : a;
    *out = a + (b - a) * (float)(s_fpos - i);
    s_fpos += s_speed;
    return true;
}

static float dl_tap(float delay) {
    float p = (float)s_dw - delay;
    while (p < 0) p += PS_N;
    int i = (int)p;
    float f = p - (float)i;
    float a = s_dl[i & (PS_N - 1)], b = s_dl[(i + 1) & (PS_N - 1)];
    return a + (b - a) * f;
}

static float pitch_shift(float x, float ratio) {
    s_dl[s_dw] = x;
    s_phase += (1.0f - ratio) / PS_W;
    s_phase -= floorf(s_phase);
    float p2 = s_phase + 0.5f;
    if (p2 >= 1.0f) p2 -= 1.0f;
    float y = dl_tap(s_phase * PS_W + 1.0f) * (1.0f - fabsf(2.0f * s_phase - 1.0f)) +
              dl_tap(p2 * PS_W + 1.0f) * (1.0f - fabsf(2.0f * p2 - 1.0f));
    s_dw = (s_dw + 1) & (PS_N - 1);
    return y;
}

static void play_start(bool loop);

// Jump to a point in the recording from a touch on the progress bar.
static void seek_to_x(int x) {
    const int bx = 32, bw = LCD_WIDTH - 64;
    float f = (float)(x - bx) / (float)bw;
    if (f < 0) f = 0;
    if (f > 0.999f) f = 0.999f;
    if (!s_playing) play_start(false);
    if (!s_playing) return;
    s_fpos = (double)(uint32_t)(f * (float)s_play_total);
    s_play_eof = false;
    src_load((int)s_fpos);
}

static void play_start(bool loop) {
    char path[64];
    snprintf(path, sizeof path, REC_DIR "/%s", s_recs[s_sel].name);
    if (!s_audio_ok || f_open(&s_file, path, FA_READ) != FR_OK) return;
    uint8_t h[44];
    UINT n;
    f_read(&s_file, h, 44, &n);
    if (n != 44 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4)) { f_close(&s_file); return; }
    s_play_total = (uint32_t)(f_size(&s_file) - 44) / 2;
    s_play_read = 0;
    s_play_eof = false;
    s_loop = loop;
    s_fpos = 0;
    src_load(0);
    memset(s_dl, 0, sizeof s_dl);
    s_dw = 0; s_phase = 0;
    s_playing = true;
    audio_play_start();
}

// Reads the board's tilt and sets the speed and pitch targets.
static void update_tilt(void) {
    float ax, ay, az;
    if (!s_loop) {   // tilt control only while looping; normal play is plain
        s_speed = 1.0f;
        s_semis = 0.0f;
        return;
    }
    if (!s_imu_ok || !qmi8658_read_accel(&ax, &ay, &az)) return;
    float azp = fabsf(az) < 0.1f ? 0.1f : fabsf(az);
    float tx = atan2f(SCREEN_X(ax, ay), azp) * 57.29578f;   // + = right side up (bubble side)
    float ty = atan2f(SCREEN_Y(ax, ay), azp) * 57.29578f;   // + = bottom edge up (top down)
    // 8 degree dead zone, full effect at 45 degrees
    float sx = fabsf(tx) < 8 ? 0 : (tx - (tx > 0 ? 8 : -8)) / 37.0f;
    float sy = fabsf(ty) < 8 ? 0 : (ty - (ty > 0 ? 8 : -8)) / 37.0f;
    if (sx > 1) sx = 1;
    if (sx < -1) sx = -1;
    if (sy > 1) sy = 1;
    if (sy < -1) sy = -1;
    // right side up = faster, right side down = slower, 1/8x .. 8x
    float speed = powf(2.0f, 3.0f * sx);
    // top edge up = higher, up to +/- 12 semitones
    float semis = -sy * 12.0f;
    s_speed += (speed - s_speed) * 0.3f;
    s_semis += (semis - s_semis) * 0.3f;
}

static void play_pump(void) {
    int16_t out[256];
    while (!s_play_eof && audio_play_queued() < QUEUE_MAX) {
        // resampling by `speed` raises pitch by `speed`; shift by the rest
        float ratio = powf(2.0f, s_semis / 12.0f) / s_speed;
        bool shift = fabsf(ratio - 1.0f) > 0.004f;
        int n = 0;
        for (; n < 256; n++) {
            float x;
            if (!src_get(&x)) { s_play_eof = true; break; }
            float y = shift ? pitch_shift(x, ratio) : x;
            if (!shift) { s_dl[s_dw] = x; s_dw = (s_dw + 1) & (PS_N - 1); }
            if (y > 32767) y = 32767;
            if (y < -32768) y = -32768;
            out[n] = (int16_t)y;
        }
        audio_play_write(out, n);
    }
}

// ---- main loop ----------------------------------------------------------------------------
static void go_back(void) {
    if (s_screen == SCR_PLAY) { play_stop(); s_confirm_delete = false; s_screen = SCR_LIST; s_sel = -1; redraw(); }
    else if (s_screen == SCR_LIST) { s_screen = SCR_MAIN; redraw(); }
    else {
        if (s_recording) rec_stop(true);
        amoled_set_brightness(0);
        return_to_launcher();
    }
}

int main(void) {
    stdio_init_all();
    board_init();
    sys_wait_keys_released();
    gfx_fill_rect(0, 0, LCD_WIDTH, LCD_HEIGHT, UI_BG);
    gfx_text_centered(LCD_WIDTH / 2, 200, "Starting...", &font_body, UI_DIM);
    gfx_flush();
    amoled_set_brightness(200);

    s_audio_ok = audio_init();
    s_imu_ok = qmi8658_init();
    scan();
    redraw();

    bool was_down = false, dragging = false;
    int sy = 0, last_y = 0, pressed = -1;   // pressed: 0 header btn, 1 big, 2 delete, 3 row
    absolute_time_t press_at = nil_time;
    bool long_done = false;
    absolute_time_t next_ui = get_absolute_time(), stop_at = nil_time;

    while (true) {
        switch (sys_poll()) {
            case SYS_HOME: go_back(); break;
            case SYS_ALARM:   // save the recording, then let the launcher start the Alarm app
                if (s_recording) rec_stop(true);
                if (s_playing) play_stop();
                amoled_set_brightness(0);
                return_to_launcher();
                break;
            case SYS_SCREEN_ON: redraw(); break;
            default: break;
        }

        if (s_recording && !rec_pump(false)) { rec_stop(false); draw_main(); }
        if (s_playing) {
            static absolute_time_t next_tilt;
            if (time_reached(next_tilt)) { next_tilt = make_timeout_time_ms(40); update_tilt(); }
            play_pump();
            if (s_play_eof && audio_play_queued() == 0) {
                if (is_nil_time(stop_at)) stop_at = make_timeout_time_ms(120);   // let the ring empty
                else if (time_reached(stop_at)) {
                    stop_at = nil_time;
                    play_stop();
                    s_play_read = 0;
                    if (sys_screen_is_on()) { draw_big_button(false); draw_play_progress(); }
                }
            }
        }

        if (!sys_screen_is_on()) {
            int x, y;
            if (touch_read(&x, &y)) {
                sys_screen_on();
                redraw();
                while (touch_read(&x, &y)) sleep_ms(20);
            }
            sleep_ms(10);
            continue;
        }

        if (time_reached(next_ui)) {
            next_ui = make_timeout_time_ms(66);
            if (s_recording) {
                static uint32_t shown = 0xFFFFFFFF;
                if (s_rec_samples / AUDIO_RATE != shown) { shown = s_rec_samples / AUDIO_RATE; draw_main_status(); }
                draw_meter(s_out_peak); s_out_peak = 0;
            } else if (s_screen == SCR_PLAY && s_playing) {
                draw_play_progress();
            }
        }

        int x = 0, y = 0;
        bool down = touch_read(&x, &y);
        if (down && !was_down) {
            sy = y; last_y = y; dragging = false; pressed = -1;
            press_at = get_absolute_time(); long_done = false;
            if (ui_hit(k_hdr_btn, x, y) && !(s_screen == SCR_MAIN && s_recording)) {
                pressed = 0;
                draw_header(s_screen == SCR_MAIN ? "Recorder" : s_screen == SCR_LIST ? "Recordings" : "Play",
                            s_screen == SCR_MAIN ? "List" : "Back", true);
                ui_flush(k_hdr_btn);
            } else if (s_screen != SCR_LIST && ui_hit(k_big, x, y)) {
                pressed = 1; draw_big_button(true);
            } else if (s_screen == SCR_PLAY && ui_hit(k_seek, x, y)) {
                pressed = 4;
                bool was = s_playing;
                seek_to_x(x);
                s_confirm_delete = false;
                if (!was) { draw_big_button(false); draw_delete(false); }
                draw_play_progress();
            } else if (s_screen == SCR_PLAY && ui_hit(k_delete, x, y)) {
                pressed = 2; draw_delete(true);
            } else if (s_screen == SCR_LIST && y >= LIST_Y) {
                int i = (y - LIST_Y + s_scroll) / ROW_H;
                if (i < s_rec_count) { pressed = 3; s_sel = i; draw_list(); }
            }
        } else if (down && pressed == 1 && s_screen == SCR_PLAY && !long_done &&
                   absolute_time_diff_us(press_at, get_absolute_time()) > 600000) {
            // long press on play: play in a loop (or switch looping on/off while playing)
            long_done = true;
            if (s_playing) s_loop = !s_loop;
            else play_start(true);
            s_confirm_delete = false;
            draw_big_button(true); draw_play_progress(); draw_delete(false);
        } else if (down && pressed == 4 && s_screen == SCR_PLAY) {
            if (x != last_y) { seek_to_x(x); last_y = x; draw_play_progress(); }   // drag along the bar
        } else if (down && s_screen == SCR_LIST) {
            if (!dragging && abs(y - sy) > 12) {
                dragging = true;
                if (pressed == 3) { pressed = -1; s_sel = -1; }
            }
            if (dragging && y != last_y) {
                int max = s_rec_count * ROW_H - LIST_H;
                s_scroll -= y - last_y;
                if (s_scroll > max) s_scroll = max;
                if (s_scroll < 0) s_scroll = 0;
                last_y = y;
                draw_list();
            }
        } else if (!down && was_down) {
            int p = pressed;
            pressed = -1;
            if (p == 0) {
                if (s_screen == SCR_MAIN) { s_screen = SCR_LIST; s_scroll = 0; s_sel = -1; s_msg[0] = 0; redraw(); }
                else go_back();
            } else if (p == 1 && s_screen == SCR_MAIN) {
                if (s_recording) { rec_stop(true); draw_main(); }
                else rec_start();
            } else if (p == 1 && s_screen == SCR_PLAY) {
                if (long_done) {}
                else if (s_playing) play_stop();
                else play_start(false);
                s_confirm_delete = false;
                draw_big_button(false); draw_play_progress(); draw_delete(false);
            } else if (p == 2) {
                if (!s_confirm_delete) { s_confirm_delete = true; draw_delete(false); }
                else {
                    play_stop();
                    char path[64];
                    snprintf(path, sizeof path, REC_DIR "/%s", s_recs[s_sel].name);
                    f_unlink(path);
                    s_confirm_delete = false;
                    scan();
                    s_screen = SCR_LIST; s_sel = -1;
                    int max = s_rec_count * ROW_H - LIST_H;
                    if (s_scroll > max) s_scroll = max > 0 ? max : 0;
                    redraw();
                }
            } else if (p == 3 && !dragging) {
                s_screen = SCR_PLAY;
                s_play_total = rec_secs(s_recs[s_sel].size) * AUDIO_RATE;
                s_play_read = 0;
                redraw();
            }
        }
        was_down = down;
        sleep_ms(s_recording || s_playing ? 2 : 10);
    }
}
