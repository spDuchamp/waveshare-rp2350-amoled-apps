// PCF85063A real-time clock. It runs from the AXP2101 RTC LDO, so it keeps
// time while the board is powered off as long as a battery is connected.
#include "pcf85063.h"

#include "board.h"
#include "i2c_bus.h"

#define R I2C_ADDR_PCF85063
#define REG_CTRL1   0x00
#define REG_SECONDS 0x04

static uint8_t bcd(int v) { return (uint8_t)(((v / 10) << 4) | (v % 10)); }
static int unbcd(uint8_t v) { return (v >> 4) * 10 + (v & 0x0F); }

bool pcf85063_init(void) {
    int c = i2c_bus_read_reg(R, REG_CTRL1);
    if (c < 0) return false;
    // Running (STOP=0), 24-hour mode, 12.5 pF load setting left as is.
    if (c & 0x22) i2c_bus_write_reg(R, REG_CTRL1, (uint8_t)(c & ~0x22));
    return true;
}

bool pcf85063_get(rtc_time_t *t) {
    uint8_t b[7];
    if (!i2c_bus_read_regs(R, REG_SECONDS, b, 7)) return false;
    t->second = unbcd(b[0] & 0x7F);
    t->minute = unbcd(b[1] & 0x7F);
    t->hour = unbcd(b[2] & 0x3F);
    t->day = unbcd(b[3] & 0x3F);
    t->weekday = b[4] & 0x07;
    t->month = unbcd(b[5] & 0x1F);
    t->year = 2000 + unbcd(b[6]);
    return !(b[0] & 0x80);   // OS flag: oscillator stopped, time not valid
}

bool pcf85063_set(const rtc_time_t *t) {
    uint8_t b[7] = {
        bcd(t->second),   // writing seconds also clears the OS flag
        bcd(t->minute),
        bcd(t->hour),
        bcd(t->day),
        (uint8_t)rtc_weekday(t->year, t->month, t->day),
        bcd(t->month),
        bcd(t->year - 2000),
    };
    return i2c_bus_write_regs(R, REG_SECONDS, b, 7);
}

int rtc_weekday(int y, int m, int d) {
    static const int k[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    if (m < 3) y -= 1;
    return (y + y / 4 - y / 100 + y / 400 + k[m - 1] + d) % 7;
}

int rtc_days_in_month(int y, int m) {
    static const int dm[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) return 29;
    return dm[(m - 1) % 12];
}

bool pcf85063_alarm_fired(void) {
    int v = i2c_bus_read_reg(I2C_ADDR_PCF85063, 0x01);
    return v >= 0 && (v & 0x40);
}

void pcf85063_alarm_clear(void) {
    int v = i2c_bus_read_reg(I2C_ADDR_PCF85063, 0x01);
    if (v >= 0) i2c_bus_write_reg(I2C_ADDR_PCF85063, 0x01, (uint8_t)(v & ~0x40));
}

bool pcf85063_set_alarm(int hour, int minute) {
    // 0x0B..0x0F: second, minute, hour, day, weekday alarms. Bit 7 set = ignore.
    uint8_t b[5] = {0x80, bcd(minute), bcd(hour), 0x80, 0x80};
    if (!i2c_bus_write_regs(R, 0x0B, b, 5)) return false;
    int v = i2c_bus_read_reg(R, 0x01);
    if (v < 0) return false;
    return i2c_bus_write_reg(R, 0x01, (uint8_t)((v & ~0x40) | 0x80));   // AF=0, AIE=1
}

void pcf85063_alarm_disable(void) {
    uint8_t b[5] = {0x80, 0x80, 0x80, 0x80, 0x80};
    i2c_bus_write_regs(R, 0x0B, b, 5);
    int v = i2c_bus_read_reg(R, 0x01);
    if (v >= 0) i2c_bus_write_reg(R, 0x01, (uint8_t)(v & ~0xC0));
}

int32_t rtc_to_secs(const rtc_time_t *t) {
    int32_t days = 0;
    for (int y = 2000; y < t->year; y++) days += ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0) ? 366 : 365;
    for (int m = 1; m < t->month; m++) days += rtc_days_in_month(t->year, m);
    days += t->day - 1;
    return ((days * 24 + t->hour) * 60 + t->minute) * 60 + t->second;
}

// ---- countdown timer ----------------------------------------------------------------
// 0x10 Timer_value, 0x11 Timer_mode: TCF[4:3] (2 = 1 Hz, 3 = 1/60 Hz), TE bit 2,
// TIE bit 1, TI_TP bit 0 (0 = INT follows TF). TF is bit 3 of Control_2. The one
// RAM byte (0x03) holds the seconds still to count after a minutes stage, with bit 7 set.
#define REG_CTRL2  0x01
#define REG_RAM    0x03
#define REG_TVAL   0x10
#define REG_TMODE  0x11
#define TF_BIT     0x08

static void timer_flag_clear(void) {
    int v = i2c_bus_read_reg(R, REG_CTRL2);
    if (v >= 0) i2c_bus_write_reg(R, REG_CTRL2, (uint8_t)(v & ~TF_BIT));
}

static bool timer_start(int value, int tcf) {
    i2c_bus_write_reg(R, REG_TMODE, 0);   // stop while loading
    timer_flag_clear();
    if (!i2c_bus_write_reg(R, REG_TVAL, (uint8_t)value)) return false;
    return i2c_bus_write_reg(R, REG_TMODE, (uint8_t)((tcf << 3) | 0x04 | 0x02));
}

bool pcf85063_set_timer(int32_t secs) {
    if (secs < 1) secs = 1;
    if (secs <= 255) {
        i2c_bus_write_reg(R, REG_RAM, 0);
        return timer_start((int)secs, 2);
    }
    // The 1/60 Hz source ticks on the clock's minute boundaries, so the first
    // stage ends on the N-th minute change from now and the rest is counted in seconds.
    rtc_time_t now;
    pcf85063_get(&now);
    int32_t n = (secs + now.second) / 60;
    if (n > 255) n = 255;
    int32_t left = secs + now.second - n * 60;
    if (left > 127) left = 127;
    i2c_bus_write_reg(R, REG_RAM, (uint8_t)(0x80 | left));
    return timer_start((int)n, 3);
}

void pcf85063_timer_disable(void) {
    i2c_bus_write_reg(R, REG_TMODE, 0);
    i2c_bus_write_reg(R, REG_RAM, 0);
    timer_flag_clear();
}

bool pcf85063_timer_fired(void) {
    int v = i2c_bus_read_reg(R, REG_CTRL2);
    return v >= 0 && (v & TF_BIT);
}

bool pcf85063_timer_service(void) {
    if (!pcf85063_timer_fired()) return false;
    int mode = i2c_bus_read_reg(R, REG_TMODE);
    int ram = i2c_bus_read_reg(R, REG_RAM);
    if (mode < 0 || !(mode & 0x02)) { timer_flag_clear(); return false; }   // not ours
    if (ram > 0 && (ram & 0x80)) {
        int left = ram & 0x7F;
        i2c_bus_write_reg(R, REG_RAM, 0);
        if (left > 0) { timer_start(left, 2); return false; }
    }
    // Done. Stop counting (it would reload and go again) but keep TF and its
    // interrupt, so the line stays low until the Timer app takes over.
    i2c_bus_write_reg(R, REG_TMODE, 0x02);
    return true;
}
