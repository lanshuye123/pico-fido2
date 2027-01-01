/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "shield_gfx.h"

#include <stdbool.h>
#include <string.h>

#include "shield_fonts.h"

/*
 * A small, deliberately unambitious renderer.  It draws straight into a
 * strip of the panel, so no 64 KB full-screen framebuffer is needed.  That is
 * important here: pico-fido2's image runs from the RP2350's SRAM.
 */

static const int16_t sin_table[65] = {
    0,   100, 199, 297, 392, 485, 574, 659, 740, 815, 883, 944, 998, 1044, 1082, 1111,
    1131, 1143, 1146, 1140, 1125, 1101, 1068, 1027, 978,  922, 860, 792, 719, 642, 561, 477,
    391,  302, 212, 120, 25,  -70, -164, -257, -347, -435, -518, -597, -670, -737, -797, -850,
    -894, -930, -957, -976, -985, -985, -976, -957, -930, -894, -850, -797, -737, -670, -597, -518,
    -435
};

static uint16_t mix565(uint16_t a, uint16_t b, uint8_t t) {
    uint32_t ar = (a >> 11) & 0x1FU;
    uint32_t ag = (a >> 5) & 0x3FU;
    uint32_t ab = a & 0x1FU;
    uint32_t br = (b >> 11) & 0x1FU;
    uint32_t bg = (b >> 5) & 0x3FU;
    uint32_t bb = b & 0x1FU;
    uint32_t r = (ar * (255U - t) + br * t + 127U) / 255U;
    uint32_t g = (ag * (255U - t) + bg * t + 127U) / 255U;
    uint32_t bl = (ab * (255U - t) + bb * t + 127U) / 255U;
    return (uint16_t)((r << 11) | (g << 5) | bl);
}

static bool clip_xy(const shield_gfx_t *gfx, int x, int y) {
    return x >= gfx->clip_x0 && x < gfx->clip_x1 &&
           y >= gfx->clip_y0 && y < gfx->clip_y1 &&
           y >= 0 && y < SHIELD_LCD_HEIGHT;
}

void shield_gfx_init(shield_gfx_t *gfx, uint16_t *pixels, int width, int band_y, int band_h) {
    memset(gfx, 0, sizeof(*gfx));
    gfx->pixels = pixels;
    gfx->width = width;
    gfx->band_y = band_y;
    gfx->band_h = band_h;
    gfx->clip_x0 = 0;
    gfx->clip_y0 = 0;
    gfx->clip_x1 = width;
    gfx->clip_y1 = SHIELD_LCD_HEIGHT;
}

void shield_gfx_clear(shield_gfx_t *gfx, uint16_t color) {
    for (int y = 0; y < gfx->band_h; ++y) {
        uint16_t *row = gfx->pixels + y * gfx->width;
        for (int x = 0; x < gfx->width; ++x) {
            row[x] = color;
        }
    }
}

void shield_gfx_set_clip(shield_gfx_t *gfx, int x0, int y0, int x1, int y1) {
    if (x0 > gfx->clip_x0) {
        gfx->clip_x0 = x0;
    }
    if (y0 > gfx->clip_y0) {
        gfx->clip_y0 = y0;
    }
    if (x1 < gfx->clip_x1) {
        gfx->clip_x1 = x1;
    }
    if (y1 < gfx->clip_y1) {
        gfx->clip_y1 = y1;
    }
}

void shield_gfx_reset_clip(shield_gfx_t *gfx) {
    gfx->clip_x0 = 0;
    gfx->clip_y0 = 0;
    gfx->clip_x1 = gfx->width;
    gfx->clip_y1 = SHIELD_LCD_HEIGHT;
}

void shield_gfx_pixel(shield_gfx_t *gfx, int x, int y, uint16_t color) {
    if (!clip_xy(gfx, x, y)) {
        return;
    }
    int ly = y - gfx->band_y;
    if (ly < 0 || ly >= gfx->band_h) {
        return;
    }
    gfx->pixels[ly * gfx->width + x] = color;
}

void shield_gfx_blend_pixel(shield_gfx_t *gfx, int x, int y, uint16_t color, uint8_t alpha) {
    if (!clip_xy(gfx, x, y)) {
        return;
    }
    int ly = y - gfx->band_y;
    if (ly < 0 || ly >= gfx->band_h) {
        return;
    }
    uint16_t *dst = &gfx->pixels[ly * gfx->width + x];
    *dst = mix565(*dst, color, alpha);
}

void shield_gfx_fill_rect(shield_gfx_t *gfx, int x, int y, int w, int h, uint16_t color) {
    int x0 = x < gfx->clip_x0 ? gfx->clip_x0 : x;
    int y0 = y < gfx->clip_y0 ? gfx->clip_y0 : y;
    int x1 = x + w > gfx->clip_x1 ? gfx->clip_x1 : x + w;
    int y1 = y + h > gfx->clip_y1 ? gfx->clip_y1 : y + h;
    for (int py = y0; py < y1; ++py) {
        for (int px = x0; px < x1; ++px) {
            shield_gfx_pixel(gfx, px, py, color);
        }
    }
}

void shield_gfx_rect(shield_gfx_t *gfx, int x, int y, int w, int h, uint16_t color) {
    shield_gfx_hline(gfx, x, y, w, color);
    shield_gfx_hline(gfx, x, y + h - 1, w, color);
    shield_gfx_vline(gfx, x, y, h, color);
    shield_gfx_vline(gfx, x + w - 1, y, h, color);
}

void shield_gfx_hline(shield_gfx_t *gfx, int x, int y, int w, uint16_t color) {
    for (int i = 0; i < w; ++i) {
        shield_gfx_pixel(gfx, x + i, y, color);
    }
}

void shield_gfx_vline(shield_gfx_t *gfx, int x, int y, int h, uint16_t color) {
    for (int i = 0; i < h; ++i) {
        shield_gfx_pixel(gfx, x, y + i, color);
    }
}

void shield_gfx_line(shield_gfx_t *gfx, int x0, int y0, int x1, int y1, uint16_t color) {
    int dx = x1 > x0 ? x1 - x0 : x0 - x1;
    int sx = x0 < x1 ? 1 : -1;
    int dy = y1 > y0 ? y0 - y1 : y1 - y0;
    int sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        shield_gfx_pixel(gfx, x0, y0, color);
        if (x0 == x1 && y0 == y1) {
            break;
        }
        int e2 = 2 * err;
        if (e2 >= dy) {
            err += dy;
            x0 += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y0 += sy;
        }
    }
}

void shield_gfx_circle(shield_gfx_t *gfx, int cx, int cy, int radius, uint16_t color) {
    int x = radius;
    int y = 0;
    int err = 1 - radius;
    while (x >= y) {
        shield_gfx_pixel(gfx, cx + x, cy + y, color);
        shield_gfx_pixel(gfx, cx + y, cy + x, color);
        shield_gfx_pixel(gfx, cx - y, cy + x, color);
        shield_gfx_pixel(gfx, cx - x, cy + y, color);
        shield_gfx_pixel(gfx, cx - x, cy - y, color);
        shield_gfx_pixel(gfx, cx - y, cy - x, color);
        shield_gfx_pixel(gfx, cx + y, cy - x, color);
        shield_gfx_pixel(gfx, cx + x, cy - y, color);
        ++y;
        if (err < 0) {
            err += 2 * y + 1;
        }
        else {
            --x;
            err += 2 * (y - x) + 1;
        }
    }
}

void shield_gfx_fill_circle(shield_gfx_t *gfx, int cx, int cy, int radius, uint16_t color) {
    for (int dy = -radius; dy <= radius; ++dy) {
        int span = radius * radius - dy * dy;
        int dx = 0;
        while ((dx + 1) * (dx + 1) <= span) {
            ++dx;
        }
        for (int x = cx - dx; x <= cx + dx; ++x) {
            shield_gfx_pixel(gfx, x, cy + dy, color);
        }
    }
}

void shield_gfx_polar(int cx, int cy, int radius, uint16_t turn, int *x, int *y) {
    unsigned int index = (turn & 0x3FFU) * 64U / 1024U;
    unsigned int cos_index = (index + 16U) & 63U;
    int sx = sin_table[index];
    int cxv = sin_table[cos_index];
    *x = cx + radius * cxv / 1146;
    *y = cy + radius * sx / 1146;
}

void shield_gfx_blit_emblem(shield_gfx_t *gfx, const shield_emblem_t *emblem, int x, int y,
                            uint16_t tint) {
    if (emblem == NULL) {
        return;
    }
    int alpha_stride = (emblem->width + 1) / 2;
    for (int my = 0; my < emblem->height; ++my) {
        const uint8_t *row = emblem->data + (size_t)my * emblem->stride;
        const uint8_t *alpha_row =
            emblem->alpha == NULL ? NULL : emblem->alpha + (size_t)my * alpha_stride;
        for (int mx = 0; mx < emblem->width; ++mx) {
            uint16_t color = tint;
            if (emblem->palette == NULL) {
                if ((row[mx >> 3] & (1U << (7 - (mx & 7)))) == 0) {
                    continue;
                }
                shield_gfx_pixel(gfx, x + mx, y + my, color);
                continue;
            }
            uint8_t index;
            if (emblem->bits_per_pixel == 8) {
                index = row[mx];
            }
            else if (emblem->bits_per_pixel == 4) {
                uint8_t pair = row[mx >> 1];
                index = (uint8_t)((mx & 1) ? (pair & 0x0F) : (pair >> 4));
            }
            else {
                continue;
            }
            if (index >= emblem->palette_size) {
                continue;
            }
            uint8_t alpha = 255;
            if (alpha_row != NULL) {
                uint8_t pair = alpha_row[mx >> 1];
                uint8_t nibble = (uint8_t)((mx & 1) ? (pair & 0x0F) : (pair >> 4));
                alpha = (uint8_t)(nibble * 17U);
                if (alpha == 0) {
                    continue;
                }
            }
            color = emblem->palette[index];
            if (alpha == 255) {
                shield_gfx_pixel(gfx, x + mx, y + my, color);
            }
            else {
                shield_gfx_blend_pixel(gfx, x + mx, y + my, color, alpha);
            }
        }
    }
}

/* ---------- bitmap text ---------- */

static uint32_t utf8_next(const char **cursor) {
    const uint8_t *p = (const uint8_t *)*cursor;
    uint32_t cp;
    size_t extra;
    if (p[0] < 0x80) {
        cp = p[0];
        extra = 0;
    }
    else if ((p[0] & 0xE0) == 0xC0) {
        cp = p[0] & 0x1F;
        extra = 1;
    }
    else if ((p[0] & 0xF0) == 0xE0) {
        cp = p[0] & 0x0F;
        extra = 2;
    }
    else if ((p[0] & 0xF8) == 0xF0) {
        cp = p[0] & 0x07;
        extra = 3;
    }
    else {
        *cursor += 1;
        return (uint32_t)'?';
    }
    for (size_t i = 0; i < extra; ++i) {
        if ((p[i + 1] & 0xC0) != 0x80) {
            *cursor += 1;
            return (uint32_t)'?';
        }
        cp = (cp << 6) | (p[i + 1] & 0x3F);
    }
    *cursor += extra + 1;
    return cp;
}

const shield_glyph_t *shield_font_find(uint32_t codepoint) {
    size_t lo = 0;
    size_t hi = shield_font_glyph_count;
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        uint32_t value = shield_font_glyphs[mid].codepoint;
        if (value == codepoint) {
            return &shield_font_glyphs[mid];
        }
        if (value < codepoint) {
            lo = mid + 1;
        }
        else {
            hi = mid;
        }
    }
    return NULL;
}

static const shield_glyph_t *glyph_or_fallback(uint32_t codepoint) {
    const shield_glyph_t *glyph = shield_font_find(codepoint);
    if (glyph == NULL) {
        glyph = shield_font_find((uint32_t)'?');
    }
    return glyph;
}

static int glyph_width(uint32_t codepoint) {
    const shield_glyph_t *glyph = glyph_or_fallback(codepoint);
    return glyph == NULL ? 8 : (int)glyph->advance;
}

static int draw_glyph(shield_gfx_t *gfx, int x, int y, uint32_t codepoint, uint16_t color) {
    const shield_glyph_t *glyph = glyph_or_fallback(codepoint);
    if (glyph == NULL) {
        return 8;
    }
    for (int gy = 0; gy < SHIELD_GLYPH_ROWS; ++gy) {
        for (int gx = 0; gx < 16; ++gx) {
            uint8_t bits = glyph->bitmap[gy * SHIELD_GLYPH_STRIDE + (gx >> 3)];
            if (bits & (1U << (7 - (gx & 7)))) {
                shield_gfx_pixel(gfx, x + gx, y + gy, color);
            }
        }
    }
    return glyph->advance;
}

int shield_gfx_text_width(const char *text) {
    int width = 0;
    while (text != NULL && *text != '\0') {
        uint32_t cp = utf8_next(&text);
        width += glyph_width(cp);
    }
    return width;
}

int shield_gfx_text(shield_gfx_t *gfx, int x, int y, const char *text, uint16_t color, int max_width) {
    int used = 0;
    int start_x = x;
    while (text != NULL && *text != '\0') {
        uint32_t cp = utf8_next(&text);
        int advance = glyph_width(cp);
        if (max_width > 0 && used + advance > max_width) {
            break;
        }
        draw_glyph(gfx, x, y, cp, color);
        x += advance;
        used += advance;
    }
    return x - start_x;
}

static int draw_text_fit(shield_gfx_t *gfx, int x, int y, const char *text, uint16_t color, int max_width) {
    int width = shield_gfx_text_width(text);
    if (max_width <= 0 || width <= max_width) {
        return shield_gfx_text(gfx, x, y, text, color, max_width);
    }
    int dots = 3 * glyph_width((uint32_t)'.');
    int budget = max_width > dots ? max_width - dots : 0;
    int used = 0;
    const char *cursor = text;
    while (*cursor != '\0') {
        uint32_t cp = utf8_next(&cursor);
        int advance = glyph_width(cp);
        if (used + advance > budget) {
            break;
        }
        draw_glyph(gfx, x + used, y, cp, color);
        used += advance;
    }
    const char *dots_text = "...";
    while (*dots_text != '\0') {
        uint32_t cp = utf8_next(&dots_text);
        int advance = draw_glyph(gfx, x + used, y, cp, color);
        used += advance;
        if (used > max_width) {
            break;
        }
    }
    return used;
}

int shield_gfx_text_wrapped(shield_gfx_t *gfx, int x, int y, const char *text, uint16_t color,
                            int max_width, int line_height, int max_lines) {
    int line = 0;
    const char *line_start = text;
    if (max_lines < 1) {
        return 0;
    }
    while (*line_start != '\0' && line < max_lines) {
        const char *cursor = line_start;
        const char *line_end = line_start;
        int used = 0;
        bool more = false;
        while (*cursor != '\0') {
            const char *before = cursor;
            uint32_t cp = utf8_next(&cursor);
            int advance = glyph_width(cp);
            if (used + advance > max_width && line_end != line_start) {
                more = true;
                cursor = before;
                break;
            }
            used += advance;
            line_end = cursor;
        }
        if (*cursor != '\0') {
            more = true;
        }
        if (line == max_lines - 1 && more) {
            draw_text_fit(gfx, x, y + line * line_height, line_start, color, max_width);
        }
        else {
            const char *p = line_start;
            int draw_x = x;
            while (p < line_end) {
                uint32_t cp = utf8_next(&p);
                draw_x += draw_glyph(gfx, draw_x, y + line * line_height, cp, color);
            }
        }
        line_start = cursor;
        ++line;
        if (line_start == line_end && *line_start != '\0') {
            /* Defensive: never spin if a glyph is wider than the available width. */
            uint32_t cp = utf8_next(&line_start);
            (void)cp;
        }
    }
    return line;
}
