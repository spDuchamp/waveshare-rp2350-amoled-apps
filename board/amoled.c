// AMOLED panel driver (SH8601 on board V1, CO5300 on board V2).
// Init sequences and the QSPI framing are taken from Waveshare's
// RP2350-Touch-AMOLED-1.8 C examples (Apache-2.0), restructured so one
// firmware supports both board revisions at runtime.
#include "amoled.h"

#include "hardware/dma.h"
#include "hardware/gpio.h"
#include "hardware/pio.h"
#include "pico/stdlib.h"
#include "qspi.pio.h"

static PIO s_pio = pio0;
static uint s_sm;
static int s_dma = -1;
static dma_channel_config s_dma_cfg;
static board_rev_t s_rev = BOARD_REV_V2;
static int s_x_offset = 0;   // CO5300 panel RAM starts 16 columns in

static inline void cs(bool level) { gpio_put(PIN_LCD_CS, level); }

static void wait_idle(void) {
    // Wait until the FIFO has drained and the state machine stalls waiting for
    // more data, i.e. the last nibble is on the wire, before toggling CS.
    uint32_t mask = 1u << (PIO_FDEBUG_TXSTALL_LSB + s_sm);
    s_pio->fdebug = mask;
    while (!(s_pio->fdebug & mask)) tight_loop_contents();
}

static inline void put_byte_quad(uint8_t b) {
    pio_sm_put_blocking(s_pio, s_sm, (uint32_t)b << 24);
}

// Send one byte on D0 only (single-wire SPI) by spreading its bits so each
// 4-bit nibble carries one data bit in its lowest position.
static void put_byte_single(uint8_t v) {
    for (int i = 3; i >= 0; --i) {
        uint8_t hi = (v >> (2 * i + 1)) & 1;
        uint8_t lo = (v >> (2 * i)) & 1;
        put_byte_quad((uint8_t)((hi << 4) | lo));
    }
}

static void write_reg(uint8_t reg, const uint8_t *data, int len) {
    cs(0);
    put_byte_single(0x02);
    put_byte_single(0x00);
    put_byte_single(reg);
    put_byte_single(0x00);
    for (int i = 0; i < len; i++) put_byte_single(data[i]);
    wait_idle();
    cs(1);
}

static void write_reg0(uint8_t reg) { write_reg(reg, NULL, 0); }
static void write_reg1(uint8_t reg, uint8_t v) { write_reg(reg, &v, 1); }

static void set_window(int x0, int y0, int x1, int y1) {
    x0 += s_x_offset;
    x1 += s_x_offset;
    uint8_t ca[4] = {(uint8_t)(x0 >> 8), (uint8_t)x0, (uint8_t)((x1 - 1) >> 8), (uint8_t)(x1 - 1)};
    uint8_t ra[4] = {(uint8_t)(y0 >> 8), (uint8_t)y0, (uint8_t)((y1 - 1) >> 8), (uint8_t)(y1 - 1)};
    write_reg(0x2A, ca, 4);
    write_reg(0x2B, ra, 4);
}

static void dma_bytes(const void *src, uint32_t n) {
    dma_channel_configure(s_dma, &s_dma_cfg, &s_pio->txf[s_sm], src, n, true);
    dma_channel_wait_for_finish_blocking(s_dma);
}

// Streams rows of `w` pixels starting at `src` (row pitch `stride` pixels) into
// the panel window [x0,x1) x [y0,y1).
static void push_rows(const uint16_t *src, int stride, int x0, int y0, int x1, int y1) {
    set_window(x0, y0, x1, y1);
    cs(0);
    put_byte_single(0x32);
    put_byte_single(0x00);
    put_byte_single(0x2C);
    put_byte_single(0x00);
    int w = x1 - x0;
    if (stride == w) {
        dma_bytes(src, (uint32_t)(y1 - y0) * (uint32_t)w * 2);
    } else {
        for (int y = y0; y < y1; y++, src += stride) dma_bytes(src, (uint32_t)w * 2);
    }
    wait_idle();
    cs(1);
}

void amoled_push(const uint16_t *fb, int x0, int y0, int x1, int y1) {
    // Both controllers want even start columns/rows and even sizes.
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > LCD_WIDTH) x1 = LCD_WIDTH;
    if (y1 > LCD_HEIGHT) y1 = LCD_HEIGHT;
    x0 &= ~1; y0 &= ~1;
    x1 = (x1 + 1) & ~1; y1 = (y1 + 1) & ~1;
    if (x1 <= x0 || y1 <= y0) return;
    push_rows(fb + y0 * LCD_WIDTH + x0, LCD_WIDTH, x0, y0, x1, y1);
}

void amoled_push_buffer(const uint16_t *buf, int stride, int x, int y, int w, int h) {
    // x, y, w, h must be even and on screen.
    if (w <= 0 || h <= 0) return;
    push_rows(buf, stride, x, y, x + w, y + h);
}

static uint8_t s_brightness;

void amoled_set_brightness(uint8_t level) {
    s_brightness = level;
    write_reg1(0x51, level);
}

uint8_t amoled_get_brightness(void) { return s_brightness; }

void amoled_sleep(bool sleep) {
    if (sleep) {
        write_reg0(0x28);   // display off
        sleep_ms(20);
        write_reg0(0x10);   // sleep in
        sleep_ms(120);
    } else {
        write_reg0(0x11);   // sleep out
        sleep_ms(120);
        write_reg0(0x29);   // display on
        sleep_ms(20);
    }
}

static void init_regs_v1(void) {   // SH8601
    write_reg0(0x11);
    sleep_ms(120);
    write_reg(0x44, (const uint8_t[]){0x01, 0xC5}, 2);
    write_reg1(0x35, 0x00);
    write_reg1(0x3A, 0x55);
    write_reg1(0xC4, 0x80);
    write_reg1(0x53, 0x20);
    write_reg1(0x51, 0x00);
    write_reg0(0x29);
    sleep_ms(10);
}

static void init_regs_v2(void) {   // CO5300
    write_reg0(0x11);
    sleep_ms(120);
    write_reg1(0xC4, 0x80);
    write_reg(0x44, (const uint8_t[]){0x01, 0xD7}, 2);
    write_reg1(0x35, 0x00);
    write_reg1(0x53, 0x20);
    sleep_ms(10);
    write_reg0(0x29);
    sleep_ms(10);
    write_reg1(0x51, 0x00);
    write_reg0(0x20);
    write_reg1(0x36, 0x00);
    write_reg1(0x3A, 0x05);
}

void amoled_init(board_rev_t rev) {
    s_rev = (rev == BOARD_REV_V1) ? BOARD_REV_V1 : BOARD_REV_V2;
    s_x_offset = (s_rev == BOARD_REV_V2) ? 16 : 0;

    gpio_init(PIN_LCD_CS);
    gpio_set_dir(PIN_LCD_CS, GPIO_OUT);
    gpio_put(PIN_LCD_CS, 1);
    gpio_init(PIN_LCD_PWR_EN);
    gpio_set_dir(PIN_LCD_PWR_EN, GPIO_OUT);
    gpio_put(PIN_LCD_PWR_EN, 1);
    gpio_init(PIN_LCD_RST);
    gpio_set_dir(PIN_LCD_RST, GPIO_OUT);

    if (s_dma < 0) {
        s_sm = (uint)pio_claim_unused_sm(s_pio, true);
        uint offset = pio_add_program(s_pio, &qspi_4wire_program);
        // Waveshare runs this at clkdiv 1 with clk_sys = 150 MHz (75 MHz SCLK).
        qspi_4wire_program_init(s_pio, s_sm, offset, PIN_LCD_SCLK, PIN_LCD_D0, 1.0f);
        s_dma = dma_claim_unused_channel(true);
        s_dma_cfg = dma_channel_get_default_config((uint)s_dma);
        channel_config_set_transfer_data_size(&s_dma_cfg, DMA_SIZE_8);
        channel_config_set_read_increment(&s_dma_cfg, true);
        channel_config_set_write_increment(&s_dma_cfg, false);
        channel_config_set_dreq(&s_dma_cfg, pio_get_dreq(s_pio, s_sm, true));
    }

    gpio_put(PIN_LCD_RST, 1);
    sleep_ms(50);
    gpio_put(PIN_LCD_RST, 0);
    sleep_ms(50);
    gpio_put(PIN_LCD_RST, 1);
    sleep_ms(300);

    if (s_rev == BOARD_REV_V1) init_regs_v1(); else init_regs_v2();
}
