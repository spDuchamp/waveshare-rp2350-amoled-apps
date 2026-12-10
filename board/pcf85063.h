#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    int year;    // 2000..2099
    int month;   // 1..12
    int day;     // 1..31
    int hour;    // 0..23
    int minute;  // 0..59
    int second;  // 0..59
    int weekday; // 0 = Sunday
} rtc_time_t;

bool pcf85063_init(void);
// Returns false if the chip did not answer or its oscillator stopped (time lost).
bool pcf85063_get(rtc_time_t *t);
bool pcf85063_set(const rtc_time_t *t);
int  rtc_weekday(int y, int m, int d);   // 0 = Sunday
int  rtc_days_in_month(int y, int m);

// Alarm flag (AF in Control_2). The chip pulls PIN_RTC_INT low while it is set
// and the alarm interrupt is enabled.
bool pcf85063_alarm_fired(void);
void pcf85063_alarm_clear(void);
// Daily alarm at hour:minute: sets the alarm registers, clears AF and enables
// the alarm interrupt (PIN_RTC_INT goes low when it fires).
bool pcf85063_set_alarm(int hour, int minute);
void pcf85063_alarm_disable(void);

// Seconds since 2000-01-01 00:00 for a clock reading.
int32_t rtc_to_secs(const rtc_time_t *t);

// Countdown timer (Timer app). It shares PIN_RTC_INT with the alarm, so a timer
// keeps running while other apps are open or the board sleeps.
// pcf85063_set_timer(s): rings s seconds from now (up to about 4 hours). Times
// over 255 s count whole clock minutes first, then the leftover seconds;
// pcf85063_timer_service() starts that second stage when the first one ends.
bool pcf85063_set_timer(int32_t secs);
void pcf85063_timer_disable(void);
bool pcf85063_timer_fired(void);       // TF flag, whichever stage
// Call when PIN_RTC_INT is low. Returns true only when the whole countdown is over.
bool pcf85063_timer_service(void);
