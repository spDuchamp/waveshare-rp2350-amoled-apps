#pragma once
#include <stdbool.h>
#include <stdint.h>

// Charge current used by axp2101_init(). Pick about 0.5C for your cell, e.g.
// 300 mA for a 600 mAh LiPo. Valid: 25..200 in 25 mA steps, 300..1000 in 100 mA steps.
#ifndef AXP_CHARGE_CURRENT_MA
#define AXP_CHARGE_CURRENT_MA 300
#endif

typedef enum {
    CHG_TRICKLE = 0, CHG_PRECHARGE = 1, CHG_CC = 2, CHG_CV = 3,
    CHG_DONE = 4, CHG_NOT_CHARGING = 5, CHG_UNKNOWN = 7
} axp_charge_state_t;

typedef struct {
    bool ok;               // PMU answered on I2C
    bool battery_present;
    bool vbus_present;     // USB power connected
    bool charging;
    axp_charge_state_t charge_state;
    int  percent;          // 0..100 from the fuel gauge, -1 if unknown
    int  vbat_mv;
    int  vbus_mv;
    int  vsys_mv;
} axp_status_t;

// Enables the ADCs and fuel gauge, configures the Li-ion charger (4.2 V,
// AXP_CHARGE_CURRENT_MA) and the power-key timings. Leaves the power rails alone.
bool axp2101_init(void);
void axp2101_read(axp_status_t *st);
// Cuts all rails. The board turns back on when the power key is pressed.
void axp2101_power_off(void);
// Reads and clears the power-key interrupt flags. Bits: 1 = short press, 2 = long press.
uint8_t axp2101_take_key_events(void);
