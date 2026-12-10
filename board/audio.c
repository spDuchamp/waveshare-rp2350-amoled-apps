#include "audio.h"

#include <math.h>
#include <string.h>

#include "audio.pio.h"
#include "board.h"
#include "hardware/clocks.h"
#include "hardware/dma.h"
#include "hardware/gpio.h"
#include "hardware/pio.h"
#include "i2c_bus.h"
#include "pico/stdlib.h"

#define ES 0x18
#define PIN_MCLK 22
#define PIN_LRCK 23
#define PIN_BCLK 24
#define PIN_ADC  21   // ES8311 ASDOUT -> MCU
#define PIN_DAC  20   // MCU -> ES8311 DSDIN
#define PIN_PA   19   // speaker amplifier enable
#define MCLK_HZ  (AUDIO_RATE * 256)

#define RING_BYTES_LOG2 13
#define RING_WORDS (1u << (RING_BYTES_LOG2 - 2))   // 2048 stereo frames, 85 ms
#define MONO_N 32768u                              // 1.36 s

static uint32_t s_ring[RING_WORDS] __attribute__((aligned(1u << RING_BYTES_LOG2)));
static int16_t s_mono[MONO_N];
static volatile uint32_t s_wr, s_rd;   // free-running indexes into s_mono
static uint32_t s_pos;                 // next ring index the timer handles
static volatile int s_peak;
static volatile uint32_t s_overruns;

static PIO const s_pio_in = pio1, s_pio_out = pio2;
static uint s_sm_mclk, s_sm_in, s_sm_out, s_off_in, s_off_out;
static int s_dma = -1;
static repeating_timer_t s_timer;
static enum { M_IDLE, M_REC, M_PLAY } s_mode;

static void wr(uint8_t reg, uint8_t v) { i2c_bus_write_reg(ES, reg, v); }
static uint8_t rd(uint8_t reg) { int v = i2c_bus_read_reg(ES, reg); return v < 0 ? 0 : (uint8_t)v; }

static void codec_init(void) {
    wr(0x00, 0x1F);   // reset
    sleep_ms(20);
    wr(0x00, 0x00);
    wr(0x00, 0x80);   // power on
    // clocks from the MCLK pin, all clocks on
    wr(0x01, 0x3F);
    wr(0x06, (rd(0x06) & ~0x20) | 0x03);
    // dividers for MCLK 6.144 MHz / 24 kHz (from Espressif's coefficient table)
    wr(0x02, (rd(0x02) & 0x07) | (0 << 5) | (0 << 3));   // pre_div 1, pre_multi 1x
    wr(0x03, (0 << 6) | 0x10);                           // single speed, adc osr
    wr(0x04, 0x10);                                      // dac osr
    wr(0x05, 0x00);                                      // adc_div 1, dac_div 1
    wr(0x06, (rd(0x06) & 0xE0) | (8 - 1));               // bclk = mclk / 8
    wr(0x07, (rd(0x07) & 0xC0) | 0x00);                  // lrck = mclk / 256
    wr(0x08, 0xFF);
    // I2S master, 16-bit in and out
    wr(0x00, rd(0x00) | 0x40);
    wr(0x09, 3 << 2);
    wr(0x0A, 3 << 2);
    wr(0x0D, 0x01);   // analog power
    wr(0x0E, 0x02);   // PGA and ADC modulator on
    wr(0x12, 0x00);   // DAC on
    wr(0x13, 0x10);   // output driver on
    wr(0x1C, 0x6A);   // ADC: bypass EQ, remove DC offset
    wr(0x37, 0x08);   // DAC: bypass EQ
    // analog microphone, PGA max, ADC volume +16 dB, +18 dB digital mic gain
    wr(0x17, 0xDF);
    wr(0x14, 0x1A);
    wr(0x16, 3);
}

void audio_set_volume(int pct) {
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    wr(0x32, pct == 0 ? 0 : (uint8_t)(pct * 256 / 100 - 1));
}

bool audio_init(void) {
    gpio_init(PIN_PA);
    gpio_set_dir(PIN_PA, GPIO_OUT);
    gpio_put(PIN_PA, 0);

    // MCLK: 4 PIO cycles per period
    s_sm_mclk = (uint)pio_claim_unused_sm(s_pio_in, true);
    uint off = pio_add_program(s_pio_in, &audio_mclk_program);
    pio_sm_config c = audio_mclk_program_get_default_config(off);
    sm_config_set_set_pins(&c, PIN_MCLK, 1);
    sm_config_set_clkdiv(&c, (float)clock_get_hz(clk_sys) / (MCLK_HZ * 4.0f));
    pio_gpio_init(s_pio_in, PIN_MCLK);
    pio_sm_set_consecutive_pindirs(s_pio_in, s_sm_mclk, PIN_MCLK, 1, true);
    pio_sm_init(s_pio_in, s_sm_mclk, off, &c);
    pio_sm_set_enabled(s_pio_in, s_sm_mclk, true);
    sleep_ms(5);

    if (i2c_bus_read_reg(ES, 0xFD) < 0) return false;   // chip id register
    codec_init();
    audio_set_volume(80);

    // input and output state machines (enabled on start)
    s_sm_in = (uint)pio_claim_unused_sm(s_pio_in, true);
    s_off_in = pio_add_program(s_pio_in, &audio_in_program);
    s_sm_out = (uint)pio_claim_unused_sm(s_pio_out, true);
    s_off_out = pio_add_program(s_pio_out, &audio_out_program);
    gpio_init(PIN_LRCK); gpio_set_dir(PIN_LRCK, GPIO_IN);
    gpio_init(PIN_BCLK); gpio_set_dir(PIN_BCLK, GPIO_IN);
    gpio_init(PIN_ADC);  gpio_set_dir(PIN_ADC, GPIO_IN);
    pio_gpio_init(s_pio_out, PIN_DAC);
    s_dma = dma_claim_unused_channel(true);
    return true;
}

// ---- 10 ms timer: ring <-> mono buffer ----------------------------------------
static bool on_timer(repeating_timer_t *t) {
    if (s_mode == M_REC) {
        uint32_t hw = ((uint32_t)dma_hw->ch[s_dma].write_addr - (uint32_t)s_ring) / 4 % RING_WORDS;
        int peak = s_peak;
        while (s_pos != hw) {
            int16_t v = (int16_t)(s_ring[s_pos] >> 16);   // left channel
            if (s_wr - s_rd < MONO_N) s_mono[s_wr++ % MONO_N] = v;
            else s_overruns++;
            int a = v < 0 ? -v : v;
            if (a > peak) peak = a;
            s_pos = (s_pos + 1) % RING_WORDS;
        }
        s_peak = peak;
    } else if (s_mode == M_PLAY) {
        uint32_t hw = ((uint32_t)dma_hw->ch[s_dma].read_addr - (uint32_t)s_ring) / 4 % RING_WORDS;
        uint32_t stop = (hw + RING_WORDS - 1) % RING_WORDS;   // fill up to just behind the reader
        while (s_pos != stop) {
            uint16_t v = 0;
            if (s_wr != s_rd) v = (uint16_t)s_mono[s_rd++ % MONO_N];
            s_ring[s_pos] = ((uint32_t)v << 16) | v;
            s_pos = (s_pos + 1) % RING_WORDS;
        }
    }
    return true;
}

static void start_dma(bool rec) {
    dma_channel_config c = dma_channel_get_default_config((uint)s_dma);
    channel_config_set_transfer_data_size(&c, DMA_SIZE_32);
    if (rec) {
        channel_config_set_read_increment(&c, false);
        channel_config_set_write_increment(&c, true);
        channel_config_set_ring(&c, true, RING_BYTES_LOG2);
        channel_config_set_dreq(&c, pio_get_dreq(s_pio_in, s_sm_in, false));
        dma_channel_configure((uint)s_dma, &c, s_ring, &s_pio_in->rxf[s_sm_in], dma_encode_endless_transfer_count(), true);
    } else {
        channel_config_set_read_increment(&c, true);
        channel_config_set_write_increment(&c, false);
        channel_config_set_ring(&c, false, RING_BYTES_LOG2);
        channel_config_set_dreq(&c, pio_get_dreq(s_pio_out, s_sm_out, true));
        dma_channel_configure((uint)s_dma, &c, &s_pio_out->txf[s_sm_out], s_ring, dma_encode_endless_transfer_count(), true);
    }
}

void audio_rec_start(void) {
    audio_stop();
    s_wr = s_rd = 0; s_pos = 0; s_peak = 0; s_overruns = 0;
    pio_sm_config c = audio_in_program_get_default_config(s_off_in);
    sm_config_set_in_pins(&c, PIN_ADC);
    sm_config_set_in_shift(&c, false, true, 32);
    sm_config_set_fifo_join(&c, PIO_FIFO_JOIN_RX);
    pio_sm_init(s_pio_in, s_sm_in, s_off_in, &c);
    pio_sm_clear_fifos(s_pio_in, s_sm_in);
    s_mode = M_REC;
    start_dma(true);
    pio_sm_set_enabled(s_pio_in, s_sm_in, true);
    add_repeating_timer_ms(-10, on_timer, NULL, &s_timer);
}

int audio_rec_read(int16_t *dst, int max) {
    int n = 0;
    while (n < max && s_rd != s_wr) dst[n++] = s_mono[s_rd++ % MONO_N];
    return n;
}

int audio_rec_peak(void) { int p = s_peak; s_peak = 0; return p; }
uint32_t audio_rec_overruns(void) { return s_overruns; }

void audio_play_start(void) {
    audio_stop();
    s_wr = s_rd = 0; s_pos = 0;
    memset(s_ring, 0, sizeof s_ring);
    pio_sm_config c = audio_out_program_get_default_config(s_off_out);
    sm_config_set_out_pins(&c, PIN_DAC, 1);
    sm_config_set_out_shift(&c, false, false, 32);
    sm_config_set_fifo_join(&c, PIO_FIFO_JOIN_TX);
    pio_sm_set_consecutive_pindirs(s_pio_out, s_sm_out, PIN_DAC, 1, true);
    pio_sm_init(s_pio_out, s_sm_out, s_off_out, &c);
    pio_sm_clear_fifos(s_pio_out, s_sm_out);
    s_mode = M_PLAY;
    start_dma(false);
    pio_sm_set_enabled(s_pio_out, s_sm_out, true);
    gpio_put(PIN_PA, 1);
    add_repeating_timer_ms(-10, on_timer, NULL, &s_timer);
}

int audio_play_space(void) { return (int)(MONO_N - (s_wr - s_rd)); }

int audio_play_write(const int16_t *src, int n) {
    int i = 0;
    while (i < n && s_wr - s_rd < MONO_N) s_mono[s_wr % MONO_N] = src[i++], s_wr++;
    return i;
}

int audio_play_queued(void) { return (int)(s_wr - s_rd); }

void audio_stop(void) {
    if (s_mode == M_IDLE) return;
    cancel_repeating_timer(&s_timer);
    gpio_put(PIN_PA, 0);
    dma_channel_abort((uint)s_dma);
    if (s_mode == M_REC) pio_sm_set_enabled(s_pio_in, s_sm_in, false);
    else pio_sm_set_enabled(s_pio_out, s_sm_out, false);
    s_mode = M_IDLE;
}

bool audio_play_tone(int freq_hz, int ms, int amplitude) {
    int n = AUDIO_RATE * ms / 1000;
    if (audio_play_space() < n) return false;
    static float phase;
    float step = 2.0f * 3.14159265f * (float)freq_hz / AUDIO_RATE;
    int16_t buf[128];
    for (int i = 0; i < n;) {
        int k = n - i < 128 ? n - i : 128;
        for (int j = 0; j < k; j++, i++) {
            // 4 ms fade in/out against clicks
            int edge = i < n - i ? i : n - i;
            float env = edge < AUDIO_RATE / 250 ? (float)edge / (AUDIO_RATE / 250) : 1.0f;
            buf[j] = freq_hz ? (int16_t)(sinf(phase) * amplitude * env) : 0;
            phase += step;
            if (phase > 6.2831853f) phase -= 6.2831853f;
        }
        audio_play_write(buf, k);
    }
    return true;
}
