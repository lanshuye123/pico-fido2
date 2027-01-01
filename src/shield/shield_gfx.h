/* SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef SHIELD_GFX_H
#define SHIELD_GFX_H

#include <stdint.h>

#include "shield_emblem.h"
#include "shield_fonts.h"

#define SHIELD_LCD_WIDTH 240
#define SHIELD_LCD_HEIGHT 135

#define SHIELD_RGB565(r, g, b) \
    ((uint16_t)((((uint16_t)(r) & 0xF8U) << 8U) | (((uint16_t)(g) & 0xFCU) << 3U) | (((uint16_t)(b) & 0xF8U) >> 3U)))

typedef struct {
    uint16_t *pixels;
    int width;
    int band_y;
    int band_h;
    int clip_x0;
    int clip_y0;
    int clip_x1;
    int clip_y1;
} shield_gfx_t;

void shield_gfx_init(shield_gfx_t *gfx, uint16_t *pixels, int width, int band_y, int band_h);
void shield_gfx_clear(shield_gfx_t *gfx, uint16_t color);
void shield_gfx_set_clip(shield_gfx_t *gfx, int x0, int y0, int x1, int y1);
void shield_gfx_reset_clip(shield_gfx_t *gfx);

void shield_gfx_pixel(shield_gfx_t *gfx, int x, int y, uint16_t color);
void shield_gfx_blend_pixel(shield_gfx_t *gfx, int x, int y, uint16_t color, uint8_t alpha);
void shield_gfx_fill_rect(shield_gfx_t *gfx, int x, int y, int w, int h, uint16_t color);
void shield_gfx_rect(shield_gfx_t *gfx, int x, int y, int w, int h, uint16_t color);
void shield_gfx_hline(shield_gfx_t *gfx, int x, int y, int w, uint16_t color);
void shield_gfx_vline(shield_gfx_t *gfx, int x, int y, int h, uint16_t color);
void shield_gfx_line(shield_gfx_t *gfx, int x0, int y0, int x1, int y1, uint16_t color);
void shield_gfx_circle(shield_gfx_t *gfx, int cx, int cy, int radius, uint16_t color);
void shield_gfx_fill_circle(shield_gfx_t *gfx, int cx, int cy, int radius, uint16_t color);
void shield_gfx_polar(int cx, int cy, int radius, uint16_t turn, int *x, int *y);
void shield_gfx_blit_emblem(shield_gfx_t *gfx, const shield_emblem_t *emblem, int x, int y,
                            uint16_t tint);

const shield_glyph_t *shield_font_find(uint32_t codepoint);
int shield_gfx_text_width(const char *text);
int shield_gfx_text(shield_gfx_t *gfx, int x, int y, const char *text, uint16_t color, int max_width);
int shield_gfx_text_wrapped(shield_gfx_t *gfx, int x, int y, const char *text, uint16_t color,
                            int max_width, int line_height, int max_lines);

#endif
