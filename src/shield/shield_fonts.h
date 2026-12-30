/* SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef SHIELD_FONTS_H
#define SHIELD_FONTS_H

#include <stddef.h>
#include <stdint.h>

#define SHIELD_GLYPH_ROWS 17
#define SHIELD_GLYPH_STRIDE 2

typedef struct {
    uint32_t codepoint;
    uint8_t advance;
    uint8_t bitmap[SHIELD_GLYPH_ROWS * SHIELD_GLYPH_STRIDE];
} shield_glyph_t;

extern const shield_glyph_t shield_font_glyphs[];
extern const size_t shield_font_glyph_count;

#endif
