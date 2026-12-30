/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "shield_hw.h"

#include <stdint.h>

#include "hardware/gpio.h"
#include "hardware/pwm.h"
#include "hardware/spi.h"
#include "pico/stdlib.h"
#include "pico/time.h"
#include "tusb.h"

#include "shield_gfx.h"
#include "shield_ui.h"

extern bool picok_board_button_read(void);

#ifndef WAVESHARE_LCD_SPI
#define WAVESHARE_LCD_SPI 1
#endif
#ifndef WAVESHARE_LCD_DC_PIN
#define WAVESHARE_LCD_DC_PIN 8
#endif
#ifndef WAVESHARE_LCD_CS_PIN
#define WAVESHARE_LCD_CS_PIN 9
#endif
#ifndef WAVESHARE_LCD_SCLK_PIN
#define WAVESHARE_LCD_SCLK_PIN 10
#endif
#ifndef WAVESHARE_LCD_TX_PIN
#define WAVESHARE_LCD_TX_PIN 11
#endif
#ifndef WAVESHARE_LCD_RST_PIN
#define WAVESHARE_LCD_RST_PIN 12
#endif
#ifndef WAVESHARE_LCD_BL_PIN
#define WAVESHARE_LCD_BL_PIN 25
#endif

#define LCD_SPI        (WAVESHARE_LCD_SPI == 0 ? spi0 : spi1)
#define LCD_SPI_HZ     (60u * 1000u * 1000u)
#define LCD_X_OFFSET   40u
/* MADCTL 0xB0 keeps MV=1 but clears MX, so the logical Y axis maps to the
   glass columns in ascending order: use the panel's base column offset 52.
   (The vendor's 0x70 has MX=1 and therefore uses the mirrored offset 53.) */
#define LCD_Y_OFFSET   52u
#define LCD_PWM_WRAP   255u

static uint lcd_bl_slice;
static uint lcd_bl_chan;
static uint16_t lcd_row[240];

static void lcd_cs(bool high) {
    gpio_put(WAVESHARE_LCD_CS_PIN, high ? 1 : 0);
}

static void lcd_dc(bool high) {
    gpio_put(WAVESHARE_LCD_DC_PIN, high ? 1 : 0);
}

static void lcd_command(uint8_t command) {
    lcd_cs(false);
    lcd_dc(false);
    spi_write_blocking(LCD_SPI, &command, 1);
    lcd_cs(true);
}

static void lcd_data(const uint8_t *data, size_t len) {
    lcd_cs(false);
    lcd_dc(true);
    spi_write_blocking(LCD_SPI, data, len);
    lcd_cs(true);
}

static void lcd_data8(uint8_t data) {
    lcd_data(&data, 1);
}

/* x1/y1 are exclusive, like the SHIELD_LCD_WIDTH/HEIGHT the callers pass. */
static void lcd_set_window(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1) {
    uint8_t data[4];
    x0 = (uint16_t)(x0 + LCD_X_OFFSET);
    y0 = (uint16_t)(y0 + LCD_Y_OFFSET);
    x1 = (uint16_t)(x1 - 1u + LCD_X_OFFSET);
    y1 = (uint16_t)(y1 - 1u + LCD_Y_OFFSET);

    lcd_command(0x2A);
    data[0] = (uint8_t)(x0 >> 8);
    data[1] = (uint8_t)x0;
    data[2] = (uint8_t)(x1 >> 8);
    data[3] = (uint8_t)x1;
    lcd_data(data, sizeof(data));
    lcd_command(0x2B);
    data[0] = (uint8_t)(y0 >> 8);
    data[1] = (uint8_t)y0;
    data[2] = (uint8_t)(y1 >> 8);
    data[3] = (uint8_t)y1;
    lcd_data(data, sizeof(data));
    lcd_command(0x2C);
}

static void lcd_init_registers(void) {
    static const uint8_t b2[] = {0x0C, 0x0C, 0x00, 0x33, 0x33};
    static const uint8_t e0[] = {0xD0, 0x04, 0x0D, 0x11, 0x13, 0x2B, 0x3F,
                                 0x54, 0x4C, 0x18, 0x0D, 0x0B, 0x1F, 0x23};
    static const uint8_t e1[] = {0xD0, 0x04, 0x0C, 0x11, 0x13, 0x2C, 0x3F,
                                 0x44, 0x51, 0x2F, 0x1F, 0x1F, 0x20, 0x23};

    gpio_put(WAVESHARE_LCD_RST_PIN, 1);
    sleep_ms(10);
    gpio_put(WAVESHARE_LCD_RST_PIN, 0);
    sleep_ms(10);
    gpio_put(WAVESHARE_LCD_RST_PIN, 1);
    sleep_ms(50);

    lcd_command(0x36);
    /* Landscape, RGB order.  0xB0 is the vendor's 0x70 with MY and MX
       both flipped, which turns the picture 180 degrees so that its top
       faces the front of the board.  LCD_Y_OFFSET changes with MX; see
       the definition above. */
    lcd_data8(0xB0);
    lcd_command(0x3A);
    lcd_data8(0x05);  // 16-bit RGB565
    lcd_command(0xB2);
    lcd_data(b2, sizeof(b2));
    lcd_command(0xB7);
    lcd_data8(0x35);
    lcd_command(0xBB);
    lcd_data8(0x19);
    lcd_command(0xC0);
    lcd_data8(0x2C);
    lcd_command(0xC2);
    lcd_data8(0x01);
    lcd_command(0xC3);
    lcd_data8(0x12);
    lcd_command(0xC4);
    lcd_data8(0x20);
    lcd_command(0xC6);
    lcd_data8(0x0F);
    lcd_command(0xD0);
    lcd_data8(0xA4);
    lcd_data8(0xA1);
    lcd_command(0xE0);
    lcd_data(e0, sizeof(e0));
    lcd_command(0xE1);
    lcd_data(e1, sizeof(e1));
    lcd_command(0x21);  // inversion on, matching the vendor example
    lcd_command(0x11);
    sleep_ms(120);
    lcd_command(0x29);
}

static void lcd_fill(uint16_t color) {
    lcd_set_window(0, 0, SHIELD_LCD_WIDTH, SHIELD_LCD_HEIGHT);
    for (int x = 0; x < SHIELD_LCD_WIDTH; ++x) {
        lcd_row[x] = (uint16_t)((color << 8) | (color >> 8));
    }
    lcd_cs(false);
    lcd_dc(true);
    for (int y = 0; y < SHIELD_LCD_HEIGHT; ++y) {
        spi_write_blocking(LCD_SPI, (const uint8_t *)lcd_row, SHIELD_LCD_WIDTH * 2);
    }
    lcd_cs(true);
}

static void lcd_backlight_set(uint8_t percent) {
    if (percent > 100) {
        percent = 100;
    }
    uint level = (uint)percent * LCD_PWM_WRAP / 100u;
    pwm_set_chan_level(lcd_bl_slice, lcd_bl_chan, level);
}

void shield_hw_init(void) {
    /* Panel pins.  SPI1 SCK/MOSI are the board's LCD pins; GPIO8/9/12/25 are
       plain SIO for DC, CS, reset and the backlight transistor. */
    gpio_init(WAVESHARE_LCD_DC_PIN);
    gpio_set_dir(WAVESHARE_LCD_DC_PIN, GPIO_OUT);
    gpio_init(WAVESHARE_LCD_CS_PIN);
    gpio_set_dir(WAVESHARE_LCD_CS_PIN, GPIO_OUT);
    gpio_init(WAVESHARE_LCD_RST_PIN);
    gpio_set_dir(WAVESHARE_LCD_RST_PIN, GPIO_OUT);
    gpio_init(WAVESHARE_LCD_BL_PIN);
    gpio_set_dir(WAVESHARE_LCD_BL_PIN, GPIO_OUT);
    gpio_put(WAVESHARE_LCD_CS_PIN, 1);
    gpio_put(WAVESHARE_LCD_DC_PIN, 0);
    gpio_put(WAVESHARE_LCD_BL_PIN, 0);

    gpio_set_function(WAVESHARE_LCD_SCLK_PIN, GPIO_FUNC_SPI);
    gpio_set_function(WAVESHARE_LCD_TX_PIN, GPIO_FUNC_SPI);
    spi_init(LCD_SPI, LCD_SPI_HZ);
    spi_set_format(LCD_SPI, 8, SPI_CPOL_0, SPI_CPHA_0, SPI_MSB_FIRST);

    /* Backlight PWM.  The board wires LCD_BL to a transistor, active high. */
    gpio_set_function(WAVESHARE_LCD_BL_PIN, GPIO_FUNC_PWM);
    lcd_bl_slice = pwm_gpio_to_slice_num(WAVESHARE_LCD_BL_PIN);
    lcd_bl_chan = pwm_gpio_to_channel(WAVESHARE_LCD_BL_PIN);
    pwm_config config = pwm_get_default_config();
    pwm_config_set_wrap(&config, LCD_PWM_WRAP);
    pwm_config_set_clkdiv(&config, 100.0f);
    pwm_init(lcd_bl_slice, &config, true);
    lcd_backlight_set(0);

    lcd_init_registers();
    lcd_fill(0x0000);
    shield_ui_init();
}

void shield_hw_boot_animation(void) {
    shield_ui_boot_begin();
    while (shield_ui_boot_active()) {
        shield_ui_task();
        tight_loop_contents();
    }
}

uint32_t shield_ui_backend_now_ms(void) {
    return to_ms_since_boot(get_absolute_time());
}

bool shield_ui_backend_button_pressed(void) {
    return picok_board_button_read();
}

bool shield_ui_backend_usb_mounted(void) {
    return tud_mounted();
}

void shield_ui_backend_backlight(uint8_t percent) {
    lcd_backlight_set(percent);
}

void shield_ui_backend_present(int y, int h, const uint16_t *pixels) {
    lcd_set_window(0, (uint16_t)y, SHIELD_LCD_WIDTH, (uint16_t)(y + h));
    lcd_cs(false);
    lcd_dc(true);
    for (int row = 0; row < h; ++row) {
        const uint16_t *source = pixels + row * SHIELD_LCD_WIDTH;
        for (int x = 0; x < SHIELD_LCD_WIDTH; ++x) {
            /* ST7789 wants the RGB565 word most-significant byte first. */
            lcd_row[x] = (uint16_t)((source[x] >> 8) | (source[x] << 8));
        }
        spi_write_blocking(LCD_SPI, (const uint8_t *)lcd_row, SHIELD_LCD_WIDTH * 2);
    }
    lcd_cs(true);
}
