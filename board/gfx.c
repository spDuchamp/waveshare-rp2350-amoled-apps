#include "gfx.h"

#include <string.h>

#include "amoled.h"

uint16_t gfx_fb[LCD_WIDTH * LCD_HEIGHT];

static uint16_t *s_buf = gfx_fb;
static int s_w = LCD_WIDTH, s_h = LCD_HEIGHT;
static int s_ox, s_oy;   // drawing coordinate of the target's top-left pixel

void gfx_set_target(uint16_t *buf, int w, int h) { s_buf = buf; s_w = w; s_h = h; s_ox = s_oy = 0; }
void gfx_set_origin(int ox, int oy) { s_ox = ox; s_oy = oy; }
void gfx_reset_target(void) { gfx_set_target(gfx_fb, LCD_WIDTH, LCD_HEIGHT); }

// Pixels are stored byte-swapped, the order the panel wants on the wire.
static inline uint16_t wire(uint16_t c) { return (uint16_t)((c >> 8) | (c << 8)); }

void gfx_fill_rect(int x, int y, int w, int h, uint16_t color) {
    x -= s_ox;
    y -= s_oy;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > s_w) w = s_w - x;
    if (y + h > s_h) h = s_h - y;
    if (w <= 0 || h <= 0) return;
    uint16_t c = wire(color);
    for (int j = 0; j < h; j++) {
        uint16_t *p = s_buf + (y + j) * s_w + x;
        for (int i = 0; i < w; i++) p[i] = c;
    }
}

void gfx_hline(int x, int y, int w, uint16_t color) { gfx_fill_rect(x, y, w, 1, color); }

void gfx_rect(int x, int y, int w, int h, int t, uint16_t color) {
    gfx_fill_rect(x, y, w, t, color);
    gfx_fill_rect(x, y + h - t, w, t, color);
    gfx_fill_rect(x, y, t, h, color);
    gfx_fill_rect(x + w - t, y, t, h, color);
}

static int arc_inset(int r, int j) {
    // horizontal inset of row j (0 = top) of a corner with radius r
    int dy = r - j;
    int dx = 0;
    while ((dx + 1) * (dx + 1) + dy * dy <= r * r) dx++;
    return r - dx;
}

void gfx_fill_round_rect(int x, int y, int w, int h, int r, uint16_t color) {
    if (r * 2 > h) r = h / 2;
    if (r * 2 > w) r = w / 2;
    gfx_fill_rect(x, y + r, w, h - 2 * r, color);
    for (int j = 0; j < r; j++) {
        int inset = arc_inset(r, j);
        gfx_hline(x + inset, y + j, w - 2 * inset, color);
        gfx_hline(x + inset, y + h - 1 - j, w - 2 * inset, color);
    }
}

void gfx_round_rect_outline(int x, int y, int w, int h, int r, int t, uint16_t color) {
    if (r * 2 > h) r = h / 2;
    if (r * 2 > w) r = w / 2;
    gfx_fill_rect(x + r, y, w - 2 * r, t, color);
    gfx_fill_rect(x + r, y + h - t, w - 2 * r, t, color);
    gfx_fill_rect(x, y + r, t, h - 2 * r, color);
    gfx_fill_rect(x + w - t, y + r, t, h - 2 * r, color);
    int ri = r - t;
    for (int j = 0; j < r; j++) {
        int outer = arc_inset(r, j);
        int inner = (j < t || ri <= 0) ? r : t + arc_inset(ri, j - t);
        if (inner > r) inner = r;
        int len = inner - outer;
        if (len < 1) len = 1;
        gfx_hline(x + outer, y + j, len, color);
        gfx_hline(x + w - outer - len, y + j, len, color);
        gfx_hline(x + outer, y + h - 1 - j, len, color);
        gfx_hline(x + w - outer - len, y + h - 1 - j, len, color);
    }
}

void gfx_fill_circle(int cx, int cy, int r, uint16_t color) {
    for (int dy = -r; dy <= r; dy++) {
        int dx = 0;
        while ((dx + 1) * (dx + 1) + dy * dy <= r * r) dx++;
        gfx_hline(cx - dx, cy + dy, 2 * dx + 1, color);
    }
}

void gfx_fill_triangle(int x0, int y0, int x1, int y1, int x2, int y2, uint16_t color) {
    int miny = y0 < y1 ? (y0 < y2 ? y0 : y2) : (y1 < y2 ? y1 : y2);
    int maxy = y0 > y1 ? (y0 > y2 ? y0 : y2) : (y1 > y2 ? y1 : y2);
    int px[3] = {x0, x1, x2}, py[3] = {y0, y1, y2};
    for (int y = miny; y <= maxy; y++) {
        int xs[3], n = 0;
        for (int e = 0; e < 3; e++) {
            int ax = px[e], ay = py[e], bx = px[(e + 1) % 3], by = py[(e + 1) % 3];
            if (ay == by) continue;
            if ((y >= ay && y < by) || (y >= by && y < ay)) xs[n++] = ax + (y - ay) * (bx - ax) / (by - ay);
        }
        if (n >= 2) {
            int a = xs[0] < xs[1] ? xs[0] : xs[1];
            int b = xs[0] < xs[1] ? xs[1] : xs[0];
            gfx_hline(a, y, b - a + 1, color);
        }
    }
}

// ---- text -------------------------------------------------------------------

static inline uint16_t blend(uint16_t bg, uint16_t fg, int a /*0..15*/) {
    int r = ((fg >> 11) * a + (bg >> 11) * (15 - a)) / 15;
    int g = (((fg >> 5) & 63) * a + ((bg >> 5) & 63) * (15 - a)) / 15;
    int b = ((fg & 31) * a + (bg & 31) * (15 - a)) / 15;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

static const font_glyph_t *glyph_of(const font_t *f, char ch) {
    unsigned c = (unsigned char)ch;
    if (c < f->first || c > f->last) c = '?';
    if (c < f->first || c > f->last) c = f->first;
    return &f->glyphs[c - f->first];
}

static int draw_glyph(int x, int y, char ch, const font_t *f, uint16_t color) {
    const font_glyph_t *g = glyph_of(f, ch);
    const uint8_t *bits = f->bits + g->offset;
    uint16_t solid = wire(color);
    x -= s_ox;
    y -= s_oy;
    for (int row = 0; row < g->h; row++) {
        int py = y + g->y_off + row;
        if (py < 0 || py >= s_h) continue;
        uint16_t *line = s_buf + py * s_w;
        for (int col = 0; col < g->w; col++) {
            int i = row * g->w + col;
            int a = (i & 1) ? (bits[i >> 1] & 0x0F) : (bits[i >> 1] >> 4);
            if (!a) continue;
            int px = x + g->x_off + col;
            if (px < 0 || px >= s_w) continue;
            if (a == 15) line[px] = solid;
            else line[px] = wire(blend(wire(line[px]), color, a));
        }
    }
    return g->advance;
}

int gfx_text(int x, int y, const char *s, const font_t *f, uint16_t color) {
    for (; *s; s++) x += draw_glyph(x, y, *s, f, color);
    return x;
}

int gfx_text_width(const char *s, const font_t *f) {
    int w = 0;
    for (; *s; s++) w += glyph_of(f, *s)->advance;
    return w;
}

void gfx_text_centered(int cx, int y, const char *s, const font_t *f, uint16_t color) {
    gfx_text(cx - gfx_text_width(s, f) / 2, y, s, f, color);
}

void gfx_text_right(int right_x, int y, const char *s, const font_t *f, uint16_t color) {
    gfx_text(right_x - gfx_text_width(s, f), y, s, f, color);
}

void gfx_text_clip(int x, int y, const char *s, const font_t *f, uint16_t color, int max_w) {
    if (gfx_text_width(s, f) <= max_w) {
        gfx_text(x, y, s, f, color);
        return;
    }
    int dots = gfx_text_width("...", f);
    int w = 0;
    for (; *s; s++) {
        int adv = glyph_of(f, *s)->advance;
        if (w + adv + dots > max_w) break;
        draw_glyph(x + w, y, *s, f, color);
        w += adv;
    }
    gfx_text(x + w, y, "...", f, color);
}

// ---- flushing -----------------------------------------------------------------

void gfx_flush_rect(int x, int y, int w, int h) { board_feed_watchdog(); amoled_push(gfx_fb, x, y, x + w, y + h); }
void gfx_flush(void) { amoled_push(gfx_fb, 0, 0, LCD_WIDTH, LCD_HEIGHT); }
void gfx_flush_buffer(const uint16_t *buf, int x, int y, int w, int h) { amoled_push_buffer(buf, w, x, y, w, h); }
