/*
 * Host-side renderer for the LCD UI.
 *
 * It links the same shield_ui.c / shield_gfx.c / generated font and emblem
 * data as the RP2350 firmware, replacing only the hardware backend.  This
 * makes it possible to validate the animation, text layout and state
 * transitions without a board.  Output is a sequence of binary PPM frames.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "shield_gfx.h"
#include "shield_ui.h"

static uint32_t host_now_ms;
static bool host_button;
static uint8_t host_backlight;
static uint16_t host_framebuffer[SHIELD_LCD_WIDTH * SHIELD_LCD_HEIGHT];
static const char *host_out_dir;
static int host_frame_number;

static void host_write_frame(const char *name) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s.ppm", host_out_dir, name);
    FILE *file = fopen(path, "wb");
    if (file == NULL) {
        fprintf(stderr, "cannot open %s: %s\n", path, strerror(errno));
        exit(1);
    }
    fprintf(file, "P6\n%d %d\n255\n", SHIELD_LCD_WIDTH, SHIELD_LCD_HEIGHT);

    unsigned int brightness = host_backlight;
    if (brightness > 100u) {
        brightness = 100u;
    }
    for (int y = 0; y < SHIELD_LCD_HEIGHT; ++y) {
        for (int x = 0; x < SHIELD_LCD_WIDTH; ++x) {
            uint16_t pixel = host_framebuffer[y * SHIELD_LCD_WIDTH + x];
            unsigned int r = ((pixel >> 11) & 0x1Fu) * 255u / 31u;
            unsigned int g = ((pixel >> 5) & 0x3Fu) * 255u / 63u;
            unsigned int b = (pixel & 0x1Fu) * 255u / 31u;
            uint8_t rgb[3] = {
                (uint8_t)(r * brightness / 100u),
                (uint8_t)(g * brightness / 100u),
                (uint8_t)(b * brightness / 100u),
            };
            fwrite(rgb, 1, sizeof(rgb), file);
        }
    }
    fclose(file);
    ++host_frame_number;
}

static void host_write_boot_frame(uint32_t now) {
    char name[32];
    snprintf(name, sizeof(name), "boot_%03d", host_frame_number);
    (void)now;
    host_write_frame(name);
}

static void host_advance(uint32_t now) {
    host_now_ms = now;
    shield_ui_force_redraw();
    shield_ui_task();
}

uint32_t shield_ui_backend_now_ms(void) {
    return host_now_ms;
}

bool shield_ui_backend_button_pressed(void) {
    return host_button;
}

bool shield_ui_backend_usb_mounted(void) {
    return true;
}

void shield_ui_backend_backlight(uint8_t percent) {
    host_backlight = percent;
}

void shield_ui_backend_present(int y, int h, const uint16_t *pixels) {
    memcpy(&host_framebuffer[y * SHIELD_LCD_WIDTH], pixels,
           (size_t)h * SHIELD_LCD_WIDTH * sizeof(uint16_t));
}

int main(int argc, char **argv) {
    if (argc != 2) {
        fprintf(stderr, "usage: %s <output-directory>\n", argv[0]);
        return 2;
    }
    host_out_dir = argv[1];
    if (mkdir(host_out_dir, 0755) != 0 && errno != EEXIST) {
        fprintf(stderr, "cannot create %s: %s\n", host_out_dir, strerror(errno));
        return 1;
    }

    host_now_ms = 0;
    shield_ui_init();
    shield_ui_boot_begin();
    for (uint32_t now = 0; now < 5000u; now += 80u) {
        host_now_ms = now;
        shield_ui_force_redraw();
        shield_ui_task();
        host_write_boot_frame(now);
    }

    /* The boot animation ends at 5 s; this call enters the idle home screen. */
    host_advance(5000u);
    host_write_frame("01-idle-home");

    host_advance(6000u);
    shield_ui_prepare_request_str(SHIELD_UI_PROTO_FIDO2, "注册通行密钥",
                                  "accounts.example.com", "alice@example.com");
    shield_ui_confirm_begin(15000);
    host_write_frame("02-confirm-fido2");
    host_now_ms = 6800u;
    shield_ui_force_redraw();
    shield_ui_task();
    shield_ui_confirm_end(SHIELD_UI_RESULT_CONFIRMED);
    host_write_frame("03-result-confirmed");
    host_advance(8600u);

    host_advance(10000u);
    shield_ui_prepare_request_str(SHIELD_UI_PROTO_OPENPGP, "数字签名",
                                  "OpenPGP 主机", "签名密钥 (SIG)");
    shield_ui_confirm_begin(15000);
    host_write_frame("04-confirm-openpgp");
    host_now_ms = 10900u;
    shield_ui_force_redraw();
    shield_ui_task();
    shield_ui_confirm_end(SHIELD_UI_RESULT_CANCELED);
    host_write_frame("05-result-canceled");
    host_advance(15000u);

    host_advance(16000u);
    shield_ui_prepare_request_str(SHIELD_UI_PROTO_PIV, "PIV 身份认证",
                                  "PIV 主机", "PIV 私钥");
    shield_ui_confirm_begin(15000);
    host_now_ms = 30900u;
    shield_ui_force_redraw();
    shield_ui_task();
    shield_ui_confirm_end(SHIELD_UI_RESULT_TIMEOUT);
    host_write_frame("06-result-timeout");
    host_advance(34000u);

    /* Two more successful operations so the status page has useful numbers. */
    host_advance(35000u);
    shield_ui_prepare_request_str(SHIELD_UI_PROTO_FIDO2, "身份验证",
                                  "login.example.org", "常驻通行密钥");
    shield_ui_confirm_begin(15000);
    host_now_ms = 35500u;
    shield_ui_confirm_end(SHIELD_UI_RESULT_CONFIRMED);
    host_advance(38000u);

    host_advance(39000u);
    shield_ui_prepare_request_str(SHIELD_UI_PROTO_OPENPGP, "智能卡认证",
                                  "OpenPGP 主机", "认证密钥 (AUT)");
    shield_ui_confirm_begin(15000);
    host_now_ms = 39500u;
    shield_ui_confirm_end(SHIELD_UI_RESULT_CONFIRMED);
    host_advance(42000u);

    host_advance(43000u);
    shield_ui_prepare_request_str(SHIELD_UI_PROTO_OTP, "OTP 挑战应答",
                                  "OTP 客户端", "OTP 挑战密钥");
    shield_ui_confirm_begin(15000);
    host_now_ms = 43500u;
    shield_ui_confirm_end(SHIELD_UI_RESULT_CONFIRMED);
    host_advance(46000u);

    /* Each idle page lasts 9 s. */
    host_advance(55000u);
    host_write_frame("07-idle-status");
    host_advance(64000u);
    host_write_frame("08-idle-guide");
    host_advance(73000u);
    host_write_frame("09-idle-radar");

    printf("wrote %d frames to %s\n", host_frame_number, host_out_dir);
    return 0;
}
