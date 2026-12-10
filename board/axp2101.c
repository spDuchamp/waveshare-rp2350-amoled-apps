// Minimal AXP2101 PMU driver. Register map cross-checked against the AXP2101
// datasheet and lewisxhe/XPowersLib.
#include "axp2101.h"

#include "board.h"
#include "i2c_bus.h"
#include "pico/stdlib.h"

#define A I2C_ADDR_AXP2101

#define REG_STATUS1        0x00
#define REG_STATUS2        0x01
#define REG_COMMON_CFG     0x10
#define REG_CHG_GAUGE_WDT  0x18
#define REG_PWROFF_EN      0x22
#define REG_PWRKEY_LEVEL   0x27
#define REG_ADC_CTRL       0x30
#define REG_VBAT_H         0x34
#define REG_VBUS_H         0x38
#define REG_VSYS_H         0x3A
#define REG_INTEN2         0x41
#define REG_INTSTS1        0x48
#define REG_INTSTS2        0x49
#define REG_INTSTS3        0x4A
#define REG_TS_CTRL        0x50
#define REG_IPRECHG        0x61
#define REG_ICC            0x62
#define REG_ITERM          0x63
#define REG_CV             0x64
#define REG_BAT_DET        0x68
#define REG_BAT_PERCENT    0xA4

static bool s_ok;

static void update_bits(uint8_t reg, uint8_t mask, uint8_t val) {
    int v = i2c_bus_read_reg(A, reg);
    if (v < 0) return;
    i2c_bus_write_reg(A, reg, (uint8_t)((v & ~mask) | (val & mask)));
}

static uint8_t icc_code(int ma) {
    if (ma <= 200) return (uint8_t)(ma / 25);          // 0..8 -> 0..200 mA
    if (ma >= 1000) return 16;
    return (uint8_t)(9 + (ma - 300) / 100);            // 9..16 -> 300..1000 mA
}

bool axp2101_init(void) {
    s_ok = i2c_bus_read_reg(A, REG_STATUS1) >= 0;
    if (!s_ok) return false;

    // Measurement: battery, VBUS and VSYS voltage ADCs on, battery detection on.
    update_bits(REG_ADC_CTRL, 0x0D, 0x0D);
    update_bits(REG_BAT_DET, 0x01, 0x01);

    // The board ties TS to a fixed 10k resistor (no real thermistor), so treat
    // TS as a fixed input that must not block charging.
    update_bits(REG_TS_CTRL, 0x1F, 0x10);
    update_bits(REG_ADC_CTRL, 0x02, 0x00);

    // Li-ion charger: 4.2 V target, 50 mA precharge, 25 mA termination.
    update_bits(REG_CV, 0x07, 0x03);
    update_bits(REG_IPRECHG, 0x0F, 0x02);
    update_bits(REG_ITERM, 0x1F, 0x11);   // bit4 = termination enable, 1 x 25 mA
    update_bits(REG_ICC, 0x1F, icc_code(AXP_CHARGE_CURRENT_MA));

    // Charger (bit1) and fuel gauge (bit3) on.
    update_bits(REG_CHG_GAUGE_WDT, 0x0A, 0x0A);

    // Power key: 512 ms press to turn on, 6 s hold forces a hard power-off
    // (a safety net if firmware hangs), long-press IRQ level 1 s.
    update_bits(REG_PWRKEY_LEVEL, 0x3F, (0 << 4) | (1 << 2) | 1);
    update_bits(REG_PWROFF_EN, 0x03, 0x02);   // hard power-off on long hold, no restart

    // Enable short/long press IRQs and clear any stale flags.
    update_bits(REG_INTEN2, 0x0C, 0x0C);
    i2c_bus_write_reg(A, REG_INTSTS1, 0xFF);
    i2c_bus_write_reg(A, REG_INTSTS2, 0xFF);
    i2c_bus_write_reg(A, REG_INTSTS3, 0xFF);
    return true;
}

static int read_h_l(uint8_t reg, uint8_t hmask) {
    uint8_t b[2];
    if (!i2c_bus_read_regs(A, reg, b, 2)) return -1;
    return ((b[0] & hmask) << 8) | b[1];
}

void axp2101_read(axp_status_t *st) {
    *st = (axp_status_t){0};
    st->percent = -1;
    st->charge_state = CHG_UNKNOWN;
    uint8_t s[2];
    if (!s_ok || !i2c_bus_read_regs(A, REG_STATUS1, s, 2)) return;
    st->ok = true;
    st->vbus_present = (s[0] >> 5) & 1;
    st->battery_present = (s[0] >> 3) & 1;
    st->charge_state = (axp_charge_state_t)(s[1] & 0x07);
    st->charging = ((s[1] >> 5) & 0x03) == 0x01;
    st->vsys_mv = read_h_l(REG_VSYS_H, 0x3F);
    if (st->vbus_present) st->vbus_mv = read_h_l(REG_VBUS_H, 0x3F);
    if (st->battery_present) {
        st->vbat_mv = read_h_l(REG_VBAT_H, 0x1F);
        int p = i2c_bus_read_reg(A, REG_BAT_PERCENT);
        if (p >= 0 && p <= 100) st->percent = p;
    }
}

void axp2101_power_off(void) {
    if (!s_ok) return;
    i2c_bus_write_reg(A, REG_INTSTS1, 0xFF);
    i2c_bus_write_reg(A, REG_INTSTS2, 0xFF);
    i2c_bus_write_reg(A, REG_INTSTS3, 0xFF);
    update_bits(REG_COMMON_CFG, 0x01, 0x01);
    sleep_ms(500);
}

uint8_t axp2101_take_key_events(void) {
    int v = i2c_bus_read_reg(A, REG_INTSTS2);
    if (v <= 0) return 0;
    i2c_bus_write_reg(A, REG_INTSTS2, (uint8_t)(v & 0x0C));
    uint8_t ev = 0;
    if (v & 0x08) ev |= 1;
    if (v & 0x04) ev |= 2;
    return ev;
}
