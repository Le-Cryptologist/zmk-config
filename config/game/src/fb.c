/*
 * The framebuffer. Same layout and same v = 0/1/2 convention as the status
 * screen's, deliberately: whatever gets drawn here can be dropped straight
 * into the dongle's canvas buffer without a conversion step.
 *
 * SPDX-License-Identifier: MIT
 */

#include <string.h>

#include "totem_game.h"

void fb_clear(struct game_fb *f) { memset(f->bits, 0, GAME_BYTES); }

void fb_px(struct game_fb *f, int x, int y, int v) {
    if (x < 0 || x >= GAME_W || y < 0 || y >= GAME_H) {
        return;
    }

    uint8_t *byte = &f->bits[y * GAME_STRIDE + (x >> 3)];
    uint8_t mask = 0x80 >> (x & 7);

    switch (v) {
    case 0:
        *byte &= (uint8_t)~mask;
        break;
    case 1:
        *byte |= mask;
        break;
    default:
        *byte ^= mask;
        break;
    }
}

int fb_get(const struct game_fb *f, int x, int y) {
    if (x < 0 || x >= GAME_W || y < 0 || y >= GAME_H) {
        return 0;
    }
    return (f->bits[y * GAME_STRIDE + (x >> 3)] >> (7 - (x & 7))) & 1;
}

void fb_rect(struct game_fb *f, int x, int y, int w, int h, int v) {
    for (int row = y; row < y + h; row++) {
        for (int col = x; col < x + w; col++) {
            fb_px(f, col, row, v);
        }
    }
}

void fb_hline(struct game_fb *f, int x, int y, int w, int v) { fb_rect(f, x, y, w, 1, v); }

void fb_vline(struct game_fb *f, int x, int y, int h, int v) { fb_rect(f, x, y, 1, h, v); }

void fb_frame(struct game_fb *f, int x, int y, int w, int h, int v) {
    if (w <= 0 || h <= 0) {
        return;
    }
    fb_hline(f, x, y, w, v);
    fb_hline(f, x, y + h - 1, w, v);
    fb_vline(f, x, y, h, v);
    fb_vline(f, x + w - 1, y, h, v);
}

/* The +r widens each row by about half a pixel, which rounds the small
   sizes (radius 2 to 5 is all the games use) instead of making them diamonds. */
void fb_disc(struct game_fb *f, int cx, int cy, int r, int v) {
    for (int dy = -r; dy <= r; dy++) {
        int w = 0;

        while ((w + 1) * (w + 1) + dy * dy <= r * r + r) {
            w++;
        }
        fb_hline(f, cx - w, cy + dy, 2 * w + 1, v);
    }
}

void fb_circle(struct game_fb *f, int cx, int cy, int r, int v) {
    int x = r;
    int y = 0;
    int err = 1 - r;

    while (x >= y) {
        fb_px(f, cx + x, cy + y, v);
        fb_px(f, cx - x, cy + y, v);
        fb_px(f, cx + x, cy - y, v);
        fb_px(f, cx - x, cy - y, v);
        fb_px(f, cx + y, cy + x, v);
        fb_px(f, cx - y, cy + x, v);
        fb_px(f, cx + y, cy - x, v);
        fb_px(f, cx - y, cy - x, v);
        y++;
        if (err < 0) {
            err += 2 * y + 1;
        } else {
            x--;
            err += 2 * (y - x) + 1;
        }
    }
}

void fb_blit(struct game_fb *f, const uint8_t *rows, int w, int h, int x, int y, int v) {
    for (int row = 0; row < h; row++) {
        uint8_t bits = rows[row];

        for (int col = 0; col < w; col++) {
            if (bits & (0x80 >> col)) {
                fb_px(f, x + col, y + row, v);
            }
        }
    }
}

/* Text is condensed the same way the status screen does it: glyphs are drawn
   at their natural width and separated by a single column, so a 5-wide font
   reads tighter than a 6-wide grid would. */
static int glyph_index(char c) {
    if (c >= 'a' && c <= 'z') {
        c = (char)(c - 'a' + 'A');
    }
    if (c < GAME_FONT_FIRST || c >= GAME_FONT_FIRST + GAME_FONT_COUNT) {
        return -1;
    }
    return c - GAME_FONT_FIRST;
}

int fb_text_w(const char *s, int scale) {
    int w = 0;

    for (; *s; s++) {
        w += (GAME_FONT_W + 1) * scale;
    }
    return w ? w - scale : 0;
}

int fb_text(struct game_fb *f, int x, int y, const char *s, int scale, int v) {
    int at = x;

    for (; *s; s++) {
        int idx = glyph_index(*s);

        if (idx >= 0) {
            const uint8_t *rows = game_font5x7[idx];

            for (int row = 0; row < GAME_FONT_H; row++) {
                for (int col = 0; col < GAME_FONT_W; col++) {
                    if (!(rows[row] & (0x80 >> col))) {
                        continue;
                    }
                    if (scale == 1) {
                        fb_px(f, at + col, y + row, v);
                    } else {
                        fb_rect(f, at + col * scale, y + row * scale, scale, scale, v);
                    }
                }
            }
        }
        at += (GAME_FONT_W + 1) * scale;
    }

    return at - scale - x;
}

/* The outline pass first, over the whole string, then the strokes: doing it
   a glyph at a time would let one letter's outline bite into the last one. */
int fb_text_halo(struct game_fb *f, int x, int y, const char *s, int scale) {
    int at = x;

    for (const char *c = s; *c; c++) {
        int idx = glyph_index(*c);

        if (idx >= 0) {
            const uint8_t *rows = game_font5x7[idx];

            for (int row = 0; row < GAME_FONT_H; row++) {
                for (int col = 0; col < GAME_FONT_W; col++) {
                    if (rows[row] & (0x80 >> col)) {
                        fb_rect(f, at + col * scale - 1, y + row * scale - 1, scale + 2,
                                scale + 2, 0);
                    }
                }
            }
        }
        at += (GAME_FONT_W + 1) * scale;
    }
    return fb_text(f, x, y, s, scale, 1);
}

/* 3x5 digits, three bits a row in the low bits. */
static const uint8_t DIGITS3x5[10][5] = {
    {7, 5, 5, 5, 7}, {2, 6, 2, 2, 7}, {7, 1, 7, 4, 7}, {7, 1, 7, 1, 7}, {5, 5, 7, 1, 1},
    {7, 4, 7, 1, 7}, {7, 4, 7, 5, 7}, {7, 1, 1, 2, 2}, {7, 5, 7, 5, 7}, {7, 5, 7, 1, 7},
};

int fb_digits_w(const char *s) {
    int n = (int)strlen(s);

    return n ? n * 4 - 1 : 0;
}

int fb_digits(struct game_fb *f, int x, int y, const char *s) {
    int at = x;

    for (; *s; s++) {
        if (*s >= '0' && *s <= '9') {
            for (int row = 0; row < 5; row++) {
                for (int col = 0; col < 3; col++) {
                    if (DIGITS3x5[*s - '0'][row] & (4 >> col)) {
                        fb_px(f, at + col, y + row, 1);
                    }
                }
            }
        }
        at += 4;
    }
    return at - 1 - x;
}
