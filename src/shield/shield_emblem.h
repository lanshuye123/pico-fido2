/* SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef SHIELD_EMBLEM_H
#define SHIELD_EMBLEM_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    const uint8_t *data;      /* 1bpp mask bits or palette indices */
    const uint8_t *alpha;     /* 4bpp alpha plane, NULL when opaque or a mask */
    const uint16_t *palette;  /* RGB565 palette, NULL for a tinted 1bpp mask */
    uint16_t width;
    uint16_t height;
    uint16_t stride;          /* bytes per data row */
    uint16_t palette_size;
    uint8_t bits_per_pixel;   /* 1 for masks, 4 or 8 for indexed colour */
} shield_emblem_t;

extern const shield_emblem_t shield_emblem_96;
extern const shield_emblem_t shield_emblem_80;
extern const shield_emblem_t shield_emblem_64;
extern const shield_emblem_t shield_emblem_24;

#endif
