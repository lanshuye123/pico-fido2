/* SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef SHIELD_EMBLEM_H
#define SHIELD_EMBLEM_H

#include <stdint.h>

typedef struct {
    const uint8_t *data;
    uint16_t width;
    uint16_t height;
    uint16_t stride;
} shield_mask_t;

extern const shield_mask_t shield_emblem_96;
extern const shield_mask_t shield_emblem_80;
extern const shield_mask_t shield_emblem_64;
extern const shield_mask_t shield_emblem_24;

#endif
