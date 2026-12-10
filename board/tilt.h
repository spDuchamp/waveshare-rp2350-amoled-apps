// Tilt as screen-space "downhill" direction, for games. Uses the QMI8658.
// Flat (screen up) is level. If the Level app has been calibrated, its saved
// sensor offset is used (tilt_load_calibration, needs the TF card mounted).
#pragma once
#include <math.h>
#include <stdbool.h>

#include <stdio.h>

#include "ff.h"
#include "qmi8658.h"

// Sensor axes to screen axes (same mapping as the Level app).
#define TILT_SCREEN_X(ax, ay) (ay)
#define TILT_SCREEN_Y(ax, ay) (-(ax))

static float s_tilt_bx, s_tilt_by;

// Downhill direction in g: gx > 0 means a ball would roll right, gy > 0 down.
static inline bool tilt_raw(float *gx, float *gy) {
    float ax, ay, az;
    if (!qmi8658_read_accel(&ax, &ay, &az)) return false;
    *gx = -TILT_SCREEN_X(ax, ay);
    *gy = -TILT_SCREEN_Y(ax, ay);
    return true;
}

// Loads the sensor offset saved by the Level app's calibration, if any.
static inline void tilt_load_calibration(void) {
    FIL f;
    if (f_open(&f, "0:/level.cfg", FA_READ) != FR_OK) return;
    char b[64] = {0};
    UINT n;
    f_read(&f, b, sizeof b - 1, &n);
    f_close(&f);
    float bx, by;   // offsets of the raw sensor x and y axes, in g
    if (sscanf(b, "cal %f %f", &bx, &by) == 2) {
        s_tilt_bx = -TILT_SCREEN_X(bx, by);
        s_tilt_by = -TILT_SCREEN_Y(bx, by);
    }
}

static inline void tilt_zero(void) {
    float x = 0, y = 0, gx, gy;
    int n = 0;
    for (int i = 0; i < 8; i++)
        if (tilt_raw(&gx, &gy)) { x += gx; y += gy; n++; }
    if (n) { s_tilt_bx = x / n; s_tilt_by = y / n; }
}

static inline bool tilt_read(float *gx, float *gy) {
    if (!tilt_raw(gx, gy)) return false;
    *gx -= s_tilt_bx;
    *gy -= s_tilt_by;
    return true;
}
