// Host simulator: runs the real app/launcher drawing code against fake hardware.
#include <dirent.h>
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "amoled.h"
#include "audio.h"
#include "axp2101.h"
#include "board.h"
#include "ff.h"
#include "gfx.h"
#include "pcf85063.h"
#include "pico/rand.h"
#include "pico/stdlib.h"
#include "qmi8658.h"
#include "syskeys.h"
#include "touch.h"
#include "hardware/watchdog.h"

sim_watchdog_hw_t sim_watchdog;
uint8_t sim_flash[1];

static uint16_t s_panel[LCD_WIDTH * LCD_HEIGHT];
static uint64_t s_now;               // virtual microseconds
static FILE *s_script;
static char s_line[600];
static long s_next_ms = -1;
static bool s_touch;
static int s_tx, s_ty;
static float s_ax = 0, s_ay = 0, s_az = 1;
static int s_tone_hz;
static int s_pending_sys;
static bool s_boot_down;
static const char *s_sd = "sd";

void sim_shot(const char *path) {
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); exit(2); }
    fprintf(f, "P6\n%d %d\n255\n", LCD_WIDTH, LCD_HEIGHT);
    for (int i = 0; i < LCD_WIDTH * LCD_HEIGHT; i++) {
        uint16_t w = s_panel[i], c = (uint16_t)((w >> 8) | (w << 8));
        int r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
        unsigned char px[3] = {(unsigned char)(r * 255 / 31), (unsigned char)(g * 255 / 63), (unsigned char)(b * 255 / 31)};
        fwrite(px, 1, 3, f);
    }
    fclose(f);
    fprintf(stderr, "[sim %.2fs] shot %s\n", s_now / 1e6, path);
}

static void read_next(void) {
    s_next_ms = -1;
    while (s_script && fgets(s_line, sizeof s_line, s_script)) {
        if (s_line[0] == '#' || s_line[0] == '\n') continue;
        s_next_ms = strtol(s_line, NULL, 10);
        return;
    }
}

static void run_events(void) {
    while (s_next_ms >= 0 && (uint64_t)s_next_ms * 1000 <= s_now) {
        char cmd[32] = {0}, arg[512] = {0};
        long t;
        sscanf(s_line, "%ld %31s %511[^\n]", &t, cmd, arg);
        if (!strcmp(cmd, "touch")) { s_touch = true; sscanf(arg, "%d %d", &s_tx, &s_ty); }
        else if (!strcmp(cmd, "up")) s_touch = false;
        else if (!strcmp(cmd, "accel")) sscanf(arg, "%f %f %f", &s_ax, &s_ay, &s_az);
        else if (!strcmp(cmd, "tone")) s_tone_hz = atoi(arg);
        else if (!strcmp(cmd, "shot")) sim_shot(arg);
        else if (!strcmp(cmd, "home")) s_pending_sys = SYS_HOME;
        else if (!strcmp(cmd, "bootdown")) s_boot_down = true;
        else if (!strcmp(cmd, "bootup")) s_boot_down = false;
        else if (!strcmp(cmd, "exit")) { fprintf(stderr, "[sim] exit\n"); exit(0); }
        read_next();
    }
    if (s_now > 900ull * 1000000) { fprintf(stderr, "[sim] timeout\n"); exit(3); }
}

__attribute__((constructor)) static void sim_init(void) {
    const char *sc = getenv("SIM_SCRIPT");
    if (sc) { s_script = fopen(sc, "r"); if (!s_script) { perror(sc); exit(2); } }
    if (getenv("SIM_SD")) s_sd = getenv("SIM_SD");
    read_next();
}

static void advance(uint64_t us) { s_now += us; run_events(); }
uint64_t time_us_64(void) { advance(5); return s_now; }
void sleep_ms(uint32_t ms) { advance((uint64_t)ms * 1000); }
void sleep_us(uint64_t us) { advance(us); }
int getchar_timeout_us(uint32_t us) { advance(us); return PICO_ERROR_TIMEOUT; }
uint32_t get_rand_32(void) { static uint32_t x = 0x12345678; x ^= x << 13; x ^= x >> 17; x ^= x << 5; return x; }
void watchdog_reboot(uint32_t a, uint32_t b, uint32_t c) { (void)a; (void)b; (void)c; fprintf(stderr, "[sim] reboot\n"); exit(0); }

// ---- board ----
board_rev_t board_init(void) { return BOARD_REV_V2; }
board_rev_t board_rev(void) { return BOARD_REV_V2; }
void board_feed_watchdog(void) {}
bool board_restarted_after_freeze(void) { return false; }
bool board_pwr_key_down(void) { return false; }
board_rev_t touch_init(void) { return BOARD_REV_V2; }
__attribute__((weak)) int sim_touch_autopilot(int *x, int *y) { (void)x; (void)y; return -1; }
bool touch_read(int *x, int *y) { advance(200);
    { int r = sim_touch_autopilot(x, y); if (r >= 0) return r; } if (s_touch) { *x = s_tx; *y = s_ty; } return s_touch; }
void touch_sleep(void) {}
static uint8_t s_bright = 200;
void amoled_init(board_rev_t r) { (void)r; }
void amoled_push(const uint16_t *fb, int x0, int y0, int x1, int y1) {
    for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++)
        if (x >= 0 && y >= 0 && x < LCD_WIDTH && y < LCD_HEIGHT) s_panel[y * LCD_WIDTH + x] = fb[y * LCD_WIDTH + x];
}
void amoled_push_buffer(const uint16_t *buf, int stride, int x, int y, int w, int h) {
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
        int X = x + i, Y = y + j;
        if (X >= 0 && Y >= 0 && X < LCD_WIDTH && Y < LCD_HEIGHT) s_panel[Y * LCD_WIDTH + X] = buf[j * stride + i];
    }
}
void amoled_set_brightness(uint8_t l) { s_bright = l; }
uint8_t amoled_get_brightness(void) { return s_bright; }
void amoled_sleep(bool s) { (void)s; }
__attribute__((weak)) bool sim_autopilot(float *gx, float *gy) { (void)gx; (void)gy; return false; }
uint64_t sim_now_us(void) { return s_now; }
bool qmi8658_init(void) { return true; }
bool qmi8658_read_accel(float *ax, float *ay, float *az) {
    // a little sensor noise
    *ax = s_ax + ((int)(get_rand_32() % 1000) - 500) * 0.0000004f;
    *ay = s_ay + ((int)(get_rand_32() % 1000) - 500) * 0.0000004f;
    *az = s_az;
    float gx, gy;
    if (sim_autopilot(&gx, &gy)) { *ax = gy; *ay = -gx; *az = sqrtf(fmaxf(0.f, 1 - gx * gx - gy * gy)); }
    return true;
}
void qmi8658_power_down(void) {}

// ---- keys ----
bool key_boot_down(void) { return s_boot_down; }
bool key_pwr_down(void) { return false; }
sys_event_t sys_poll(void) { advance(100); int e = s_pending_sys; s_pending_sys = 0; return (sys_event_t)e; }
void sys_enable_boot_hold(bool on) { (void)on; }
void sys_set_alarm_watch(bool on) { (void)on; }
void sys_set_timer_watch(bool on) { (void)on; }
bool sys_screen_is_on(void) { return true; }
void sys_screen_off(void) {}
void sys_screen_on(void) {}
void sys_power_off(void) { exit(0); }
void sys_wait_keys_released(void) {}

// ---- PMU ----
bool axp2101_init(void) { return true; }
void axp2101_read(axp_status_t *st) {
    memset(st, 0, sizeof *st);
    st->ok = true; st->battery_present = true;
    st->vbus_present = getenv("SIM_USB") != NULL; st->charging = st->vbus_present;
    st->charge_state = st->charging ? CHG_CC : CHG_NOT_CHARGING;
    st->percent = 82; st->vbat_mv = 3998; st->vbus_mv = st->vbus_present ? 5020 : 0; st->vsys_mv = 3990;
}
void axp2101_power_off(void) { exit(0); }
uint8_t axp2101_take_key_events(void) { return 0; }

// ---- RTC ----
static int32_t s_base_secs = -1;
int rtc_weekday(int y, int m, int d) {
    static const int t[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    if (m < 3) y -= 1;
    return (y + y / 4 - y / 100 + y / 400 + t[m - 1] + d) % 7;
}
int rtc_days_in_month(int y, int m) {
    static const int d[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (m == 2 && ((y % 4 == 0 && y % 100) || y % 400 == 0)) return 29;
    return d[m - 1];
}
int32_t rtc_to_secs(const rtc_time_t *t) {
    int32_t days = 0;
    for (int y = 2000; y < t->year; y++) days += ((y % 4 == 0 && y % 100) || y % 400 == 0) ? 366 : 365;
    for (int m = 1; m < t->month; m++) days += rtc_days_in_month(t->year, m);
    days += t->day - 1;
    return days * 86400 + t->hour * 3600 + t->minute * 60 + t->second;
}
static void secs_to_rtc(int32_t s, rtc_time_t *t) {
    int y = 2000;
    for (;;) { int n = ((y % 4 == 0 && y % 100) || y % 400 == 0) ? 366 : 365; if (s < n * 86400) break; s -= n * 86400; y++; }
    int m = 1;
    for (;;) { int n = rtc_days_in_month(y, m); if (s < n * 86400) break; s -= n * 86400; m++; }
    t->year = y; t->month = m; t->day = s / 86400 + 1; s %= 86400;
    t->hour = s / 3600; t->minute = s / 60 % 60; t->second = s % 60;
    t->weekday = rtc_weekday(y, m, t->day);
}
bool pcf85063_init(void) { return true; }
bool pcf85063_get(rtc_time_t *t) {
    if (s_base_secs < 0) {
        rtc_time_t b = {2026, 12, 10, 9, 41, 0, 0};
        const char *e = getenv("SIM_RTC");
        if (e) sscanf(e, "%d-%d-%d %d:%d:%d", &b.year, &b.month, &b.day, &b.hour, &b.minute, &b.second);
        s_base_secs = rtc_to_secs(&b);
    }
    secs_to_rtc(s_base_secs + (int32_t)(s_now / 1000000), t);
    return true;
}
bool pcf85063_set(const rtc_time_t *t) { s_base_secs = rtc_to_secs(t) - (int32_t)(s_now / 1000000); return true; }
bool pcf85063_alarm_fired(void) { return false; }
void pcf85063_alarm_clear(void) {}
bool pcf85063_set_alarm(int h, int m) { (void)h; (void)m; return true; }
void pcf85063_alarm_disable(void) {}
bool pcf85063_set_timer(int32_t s) { (void)s; return true; }
void pcf85063_timer_disable(void) {}
bool pcf85063_timer_fired(void) { return false; }
bool pcf85063_timer_service(void) { return false; }

// ---- audio ----
static uint64_t s_rec_us;
static double s_phase;
bool audio_init(void) { return true; }
void audio_set_volume(int p) { (void)p; }
void audio_rec_start(void) { s_rec_us = s_now; }
int audio_rec_read(int16_t *dst, int max) {
    int avail = (int)((s_now - s_rec_us) * AUDIO_RATE / 1000000);
    if (avail > max) avail = max;
    if (avail <= 0) return 0;
    s_rec_us += (uint64_t)avail * 1000000 / AUDIO_RATE;
    for (int i = 0; i < avail; i++) {
        double v = 0;
        if (s_tone_hz) {   // a plucked-string-ish tone with a couple of harmonics
            v = 9000 * sin(s_phase) + 3000 * sin(2 * s_phase) + 1200 * sin(3 * s_phase);
            s_phase += 2 * M_PI * s_tone_hz / AUDIO_RATE;
        }
        dst[i] = (int16_t)(v + ((int)(get_rand_32() % 200) - 100));
    }
    return avail;
}
int audio_rec_peak(void) { return s_tone_hz ? 12000 : 300; }
uint32_t audio_rec_overruns(void) { return 0; }
// playback: a 1.4 s buffer that drains at AUDIO_RATE
#define PLAY_CAP 33600
static double s_q; static uint64_t s_q_t;
static void drain(void) { s_q -= (double)(s_now - s_q_t) * AUDIO_RATE / 1e6; if (s_q < 0) s_q = 0; s_q_t = s_now; }
void audio_play_start(void) { s_q = 0; s_q_t = s_now; }
int audio_play_space(void) { drain(); return PLAY_CAP - (int)s_q; }
int audio_play_write(const int16_t *src, int n) { (void)src; int sp = audio_play_space(); if (n > sp) n = sp; s_q += n; return n; }
int audio_play_queued(void) { drain(); return (int)s_q; }
bool audio_play_tone(int f, int ms, int a) { (void)f; (void)a; int n = ms * AUDIO_RATE / 1000; if (audio_play_space() < n) return false; s_q += n; return true; }
void audio_stop(void) { s_q = 0; }

// ---- FatFs on a host folder ----
static void host_path(const char *p, char *out, size_t n) {
    if (!strncmp(p, "0:", 2)) p += 2;
    snprintf(out, n, "%s/%s", s_sd, *p == '/' ? p + 1 : p);
    size_t l = strlen(out);
    if (l > 1 && out[l - 1] == '/') out[l - 1] = 0;
}
FRESULT f_mount(FATFS *fs, const TCHAR *p, BYTE o) { (void)fs; (void)p; (void)o; struct stat st; return stat(s_sd, &st) == 0 ? FR_OK : FR_NOT_READY; }
FRESULT f_unmount(const TCHAR *p) { (void)p; return FR_OK; }
FRESULT f_open(FIL *fp, const TCHAR *path, BYTE mode) {
    char hp[600]; host_path(path, hp, sizeof hp);
    const char *m = (mode & FA_CREATE_ALWAYS) ? ((mode & FA_READ) ? "w+b" : "wb") : (mode & FA_WRITE) ? "r+b" : "rb";
    fp->fp = fopen(hp, m);
    if (!fp->fp && (mode & (FA_OPEN_ALWAYS | FA_CREATE_NEW))) fp->fp = fopen(hp, "w+b");
    if (!fp->fp) return errno == ENOENT ? FR_NO_FILE : FR_DENIED;
    return FR_OK;
}
FRESULT f_close(FIL *fp) { if (fp->fp) fclose(fp->fp); fp->fp = NULL; return FR_OK; }
FRESULT f_read(FIL *fp, void *b, UINT n, UINT *r) { *r = (UINT)fread(b, 1, n, fp->fp); return FR_OK; }
FRESULT f_write(FIL *fp, const void *b, UINT n, UINT *w) { *w = (UINT)fwrite(b, 1, n, fp->fp); return FR_OK; }
FRESULT f_lseek(FIL *fp, FSIZE_t o) { fseek(fp->fp, (long)o, SEEK_SET); return FR_OK; }
FRESULT f_sync(FIL *fp) { fflush(fp->fp); return FR_OK; }
FSIZE_t f_tell(FIL *fp) { return (FSIZE_t)ftell(fp->fp); }
FSIZE_t f_size(FIL *fp) { long c = ftell(fp->fp); fseek(fp->fp, 0, SEEK_END); long s = ftell(fp->fp); fseek(fp->fp, c, SEEK_SET); return (FSIZE_t)s; }
int f_eof(FIL *fp) { return f_tell(fp) >= f_size(fp); }
int f_puts(const TCHAR *s, FIL *fp) { return fputs(s, fp->fp) < 0 ? -1 : (int)strlen(s); }
int f_printf(FIL *fp, const TCHAR *fmt, ...) { va_list a; va_start(a, fmt); int r = vfprintf(fp->fp, fmt, a); va_end(a); return r; }
TCHAR *f_gets(TCHAR *b, int l, FIL *fp) { return fgets(b, l, fp->fp); }
static void fill_info(const char *hp, const char *name, FILINFO *fi) {
    struct stat st; stat(hp, &st);
    memset(fi, 0, sizeof *fi);
    snprintf(fi->fname, sizeof fi->fname, "%s", name);
    fi->fsize = (FSIZE_t)st.st_size;
    fi->fattrib = S_ISDIR(st.st_mode) ? AM_DIR : AM_ARC;
    struct tm tm; localtime_r(&st.st_mtime, &tm);
    fi->fdate = (WORD)(((tm.tm_year - 80) << 9) | ((tm.tm_mon + 1) << 5) | tm.tm_mday);
    fi->ftime = (WORD)((tm.tm_hour << 11) | (tm.tm_min << 5) | (tm.tm_sec / 2));
}
FRESULT f_opendir(DIR *dp, const TCHAR *path) {
    host_path(path, dp->path, sizeof dp->path);
    dp->d = opendir(dp->path);
    return dp->d ? FR_OK : FR_NO_PATH;
}
FRESULT f_closedir(DIR *dp) { if (dp->d) closedir(dp->d); dp->d = NULL; return FR_OK; }
FRESULT f_readdir(DIR *dp, FILINFO *fi) {
    struct dirent *e;
    while ((e = readdir(dp->d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char hp[1200]; snprintf(hp, sizeof hp, "%s/%s", dp->path, e->d_name);
        fill_info(hp, e->d_name, fi);
        return FR_OK;
    }
    fi->fname[0] = 0;
    return FR_OK;
}
FRESULT f_mkdir(const TCHAR *path) { char hp[600]; host_path(path, hp, sizeof hp); if (mkdir(hp, 0755) == 0) return FR_OK; return errno == EEXIST ? FR_EXIST : FR_NO_PATH; }
FRESULT f_unlink(const TCHAR *path) { char hp[600]; host_path(path, hp, sizeof hp); return remove(hp) == 0 ? FR_OK : FR_NO_FILE; }
FRESULT f_stat(const TCHAR *path, FILINFO *fi) {
    char hp[600]; host_path(path, hp, sizeof hp);
    struct stat st; if (stat(hp, &st)) return FR_NO_FILE;
    const char *n = strrchr(hp, '/'); fill_info(hp, n ? n + 1 : hp, fi); return FR_OK;
}
FRESULT f_rename(const TCHAR *a, const TCHAR *b) { char ha[600], hb[600]; host_path(a, ha, sizeof ha); host_path(b, hb, sizeof hb); return rename(ha, hb) ? FR_DENIED : FR_OK; }
