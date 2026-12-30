/* SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef SHIELD_UI_H
#define SHIELD_UI_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    SHIELD_UI_PROTO_FIDO2 = 0,
    SHIELD_UI_PROTO_U2F,
    SHIELD_UI_PROTO_OPENPGP,
    SHIELD_UI_PROTO_PIV,
    SHIELD_UI_PROTO_OTP,
    SHIELD_UI_PROTO_SYSTEM,
} shield_ui_proto_t;

typedef enum {
    SHIELD_UI_RESULT_CONFIRMED = 0,
    SHIELD_UI_RESULT_CANCELED,
    SHIELD_UI_RESULT_TIMEOUT,
} shield_ui_result_t;

void shield_ui_init(void);
void shield_ui_boot_begin(void);
bool shield_ui_boot_active(void);
void shield_ui_task(void);
void shield_ui_force_redraw(void);

void shield_ui_prepare_request(shield_ui_proto_t proto, const char *action,
                               const char *requester, size_t requester_len,
                               const char *credential, size_t credential_len);
void shield_ui_prepare_request_str(shield_ui_proto_t proto, const char *action,
                                   const char *requester, const char *credential);
void shield_ui_prepare_u2f_request(shield_ui_proto_t proto, const char *action,
                                   const uint8_t app_id[32], const char *credential);

void shield_ui_confirm_begin(uint32_t timeout_ms);
void shield_ui_confirm_end(shield_ui_result_t result);

/*
 * Platform backends, implemented by shield_hw.c on the badge and by the host
 * preview programme on a workstation.  These are intentionally tiny so that
 * the UI and its timings can be rendered and inspected without flashing.
 */
uint32_t shield_ui_backend_now_ms(void);
bool shield_ui_backend_button_pressed(void);
bool shield_ui_backend_usb_mounted(void);
void shield_ui_backend_present(int y, int h, const uint16_t *pixels);
void shield_ui_backend_backlight(uint8_t percent);

#endif
