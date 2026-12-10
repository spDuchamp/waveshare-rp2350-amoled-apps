#pragma once
#include <stdbool.h>

// QMI8658 6-axis IMU (accelerometer used here). Axes are the chip's own; on
// this board +Z points out of the screen when the board lies face up.
bool qmi8658_init(void);
// Acceleration in g. Returns false on I2C error.
bool qmi8658_read_accel(float *ax, float *ay, float *az);
// Turns the sensor off (it keeps running across a reset otherwise).
void qmi8658_power_down(void);
