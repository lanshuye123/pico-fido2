/* SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef SHIELD_HW_H
#define SHIELD_HW_H

/* Bring up the ST7789 panel (SPI1 on the Waveshare RP2350-GEEK) and UI state. */
void shield_hw_init(void);

/* Draw the power-on animation.  Blocks until it is finished; USB is not brought
   up until afterwards, so the host cannot race the animation. */
void shield_hw_boot_animation(void);

#endif
