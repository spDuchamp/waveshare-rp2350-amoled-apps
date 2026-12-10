#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "board.h"

// Framebuffer pixels are RGB565 stored big-endian (byte-swapped), which is the
// order the panel expects on the wire. Use gfx.h helpers instead of writing
// raw values.
void amoled_init(board_rev_t rev);
// Send the rectangle [x0,x1) x [y0,y1) of a full LCD_WIDTH x LCD_HEIGHT framebuffer.
void amoled_push(const uint16_t *fb, int x0, int y0, int x1, int y1);
// Send a separate buffer (row pitch `stride` pixels) to the panel at (x, y).
// x, y, w and h must be even.
void amoled_push_buffer(const uint16_t *buf, int stride, int x, int y, int w, int h);
void amoled_set_brightness(uint8_t level);   // 0..255
uint8_t amoled_get_brightness(void);
void amoled_sleep(bool sleep);               // true: display off + sleep-in
