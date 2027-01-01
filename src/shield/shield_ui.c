/* SPDX-License-Identifier: AGPL-3.0-or-later */
#include "shield_ui.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "shield_gfx.h"
#include "shield_brand.h"
#include "shield_colors.h"

#if defined(SHIELD_UI_USE_LOCK)
#include "hardware/sync.h"
#include "pico/critical_section.h"
static critical_section_t ui_lock;
#define UI_LOCK()   critical_section_enter_blocking(&ui_lock)
#define UI_UNLOCK() critical_section_exit(&ui_lock)
#else
#define UI_LOCK()   ((void)0)
#define UI_UNLOCK() ((void)0)
#endif

#ifndef SHIELD_CANCEL_HOLD_MS
#define SHIELD_CANCEL_HOLD_MS 1200u
#endif

#define UI_BAND_H          16
#define BOOT_DURATION_MS   5000u
#define IDLE_PAGE_MS       9000u
#define IDLE_DIM_MS        30000u
#define IDLE_OFF_MS        60000u
#define RESULT_CONFIRM_MS  1600u
#define RESULT_FAIL_MS     2200u
#define USB_SETTLE_MS      10000u
#define REQUEST_ACTION_LEN 48u
#define REQUEST_TEXT_LEN   96u

#define C_BACKGROUND SHIELD_COLOR_BACKGROUND
#define C_PANEL      SHIELD_COLOR_PANEL
#define C_LINE       SHIELD_COLOR_LINE
#define C_ACCENT     SHIELD_COLOR_ACCENT
#define C_ACCENT_DIM SHIELD_COLOR_ACCENT_DIM
#define C_DANGER     SHIELD_COLOR_DANGER
#define C_DANGER_DARK SHIELD_COLOR_DANGER_DARK
#define C_TEXT       SHIELD_COLOR_TEXT
#define C_MUTED      SHIELD_COLOR_MUTED
#define C_SUCCESS    SHIELD_COLOR_SUCCESS

typedef enum {
    UI_MODE_IDLE = 0,
    UI_MODE_BOOT,
    UI_MODE_CONFIRM,
    UI_MODE_RESULT,
} ui_mode_t;

typedef enum {
    UI_PAGE_HOME = 0,
    UI_PAGE_STATUS,
    UI_PAGE_GUIDE,
    UI_PAGE_RADAR,
    UI_PAGE_COUNT,
} ui_page_t;

typedef struct {
    shield_ui_proto_t proto;
    char action[REQUEST_ACTION_LEN];
    char requester[REQUEST_TEXT_LEN];
    char credential[REQUEST_TEXT_LEN];
} ui_request_t;

typedef struct {
    ui_mode_t mode;
    ui_page_t page;
    uint32_t boot_ms;
    uint32_t boot_since;
    uint32_t idle_since;
    uint32_t next_page_ms;
    uint32_t confirm_started;
    uint32_t confirm_timeout;
    uint32_t result_until;
    uint32_t last_render_ms;
    uint32_t last_button_poll_ms;
    shield_ui_result_t result;
    bool force_redraw;
    bool idle_rendered;
    bool usb_mounted;
    bool button_down;
    bool has_request;
    uint8_t backlight;
    ui_request_t request;
    ui_request_t current;
    ui_request_t last;
    uint32_t fido_requests;
    uint32_t ccid_requests;
    uint32_t otp_requests;
    uint32_t confirmed;
    uint32_t canceled;
    uint32_t timeouts;
} ui_state_t;

static ui_state_t ui;
static ui_state_t render_state;
static uint16_t band_pixels[SHIELD_LCD_WIDTH * UI_BAND_H];

static void snapshot_locked(void) {
    render_state = ui;
}

static uint32_t mix_color(uint16_t from, uint16_t to, uint32_t amount, uint32_t total) {
    uint32_t ar = (from >> 11) & 0x1FU;
    uint32_t ag = (from >> 5) & 0x3FU;
    uint32_t ab = from & 0x1FU;
    uint32_t br = (to >> 11) & 0x1FU;
    uint32_t bg = (to >> 5) & 0x3FU;
    uint32_t bb = to & 0x1FU;
    uint32_t r = (ar * (total - amount) + br * amount + total / 2U) / total;
    uint32_t g = (ag * (total - amount) + bg * amount + total / 2U) / total;
    uint32_t b = (ab * (total - amount) + bb * amount + total / 2U) / total;
    return (r << 11) | (g << 5) | b;
}

static uint32_t clamp_u32(uint32_t value, uint32_t max) {
    return value > max ? max : value;
}

static void copy_clean(char *dst, size_t dst_size, const char *src, size_t src_len) {
    if (dst_size == 0) {
        return;
    }
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    size_t out = 0;
    size_t i = 0;
    while (i < src_len && out + 1 < dst_size) {
        unsigned char c = (unsigned char)src[i];
        if (c == '\n' || c == '\r' || c == '\t') {
            c = ' ';
        }
        else if (c < 0x20 || c == 0x7F) {
            ++i;
            continue;
        }
        size_t seq = 1;
        if (c >= 0xC2 && c <= 0xDF) {
            seq = 2;
        }
        else if (c >= 0xE0 && c <= 0xEF) {
            seq = 3;
        }
        else if (c >= 0xF0 && c <= 0xF4) {
            seq = 4;
        }
        else if (c >= 0x80) {
            dst[out++] = '?';
            ++i;
            continue;
        }
        if (i + seq > src_len) {
            dst[out++] = '?';
            ++i;
            continue;
        }
        bool valid = true;
        for (size_t j = 1; j < seq; ++j) {
            if (((unsigned char)src[i + j] & 0xC0) != 0x80) {
                valid = false;
                break;
            }
        }
        if (!valid) {
            dst[out++] = '?';
            ++i;
            continue;
        }
        if (out + seq >= dst_size) {
            break;
        }
        memcpy(dst + out, src + i, seq);
        out += seq;
        i += seq;
    }
    dst[out] = '\0';
}

static void copy_cstr_clean(char *dst, size_t dst_size, const char *src) {
    copy_clean(dst, dst_size, src, src == NULL ? 0 : strlen(src));
}

static void request_default(ui_request_t *request) {
    memset(request, 0, sizeof(*request));
    request->proto = SHIELD_UI_PROTO_SYSTEM;
    copy_cstr_clean(request->action, sizeof(request->action), "安全确认");
    copy_cstr_clean(request->requester, sizeof(request->requester), "已连接的客户端");
    copy_cstr_clean(request->credential, sizeof(request->credential), "受保护操作");
}

static const char *proto_label(shield_ui_proto_t proto) {
    switch (proto) {
        case SHIELD_UI_PROTO_FIDO2:
            return "FIDO2";
        case SHIELD_UI_PROTO_U2F:
            return "U2F";
        case SHIELD_UI_PROTO_OPENPGP:
            return "OpenPGP";
        case SHIELD_UI_PROTO_PIV:
            return "PIV";
        case SHIELD_UI_PROTO_OTP:
            return "OTP";
        default:
            return "SYS";
    }
}

static uint16_t proto_color(shield_ui_proto_t proto) {
    switch (proto) {
        case SHIELD_UI_PROTO_FIDO2:
        case SHIELD_UI_PROTO_U2F:
        case SHIELD_UI_PROTO_OPENPGP:
        case SHIELD_UI_PROTO_PIV:
            return C_DANGER;
        case SHIELD_UI_PROTO_OTP:
            return C_ACCENT;
        default:
            return C_MUTED;
    }
}

static bool proto_is_fido(shield_ui_proto_t proto) {
    return proto == SHIELD_UI_PROTO_FIDO2 || proto == SHIELD_UI_PROTO_U2F;
}

static bool proto_is_ccid(shield_ui_proto_t proto) {
    return proto == SHIELD_UI_PROTO_OPENPGP || proto == SHIELD_UI_PROTO_PIV;
}

static void enter_idle_locked(uint32_t now) {
    ui.mode = UI_MODE_IDLE;
    ui.page = UI_PAGE_HOME;
    ui.idle_since = now;
    ui.next_page_ms = now + IDLE_PAGE_MS;
    ui.force_redraw = true;
    ui.idle_rendered = false;
    /* Avoid treating a button that is still held at the end of a result as a
       fresh wake/confirmation edge. */
    ui.button_down = true;
}

static void start_confirm_locked(uint32_t now, uint32_t timeout_ms) {
    if (ui.has_request) {
        ui.current = ui.request;
    }
    else {
        request_default(&ui.current);
    }
    ui.has_request = false;
    ui.mode = UI_MODE_CONFIRM;
    ui.confirm_started = now;
    ui.confirm_timeout = timeout_ms == 0 ? 15000u : timeout_ms;
    ui.backlight = 100;
    ui.force_redraw = true;
    if (proto_is_fido(ui.current.proto)) {
        ++ui.fido_requests;
    }
    else if (proto_is_ccid(ui.current.proto)) {
        ++ui.ccid_requests;
    }
    else if (ui.current.proto == SHIELD_UI_PROTO_OTP) {
        ++ui.otp_requests;
    }
}

static void start_result_locked(uint32_t now, shield_ui_result_t result) {
    ui.last = ui.current;
    ui.result = result;
    ui.mode = UI_MODE_RESULT;
    ui.result_until = now + (result == SHIELD_UI_RESULT_CONFIRMED ? RESULT_CONFIRM_MS : RESULT_FAIL_MS);
    ui.force_redraw = true;
    ui.backlight = 100;
    ui.button_down = true;
    if (result == SHIELD_UI_RESULT_CONFIRMED) {
        ++ui.confirmed;
    }
    else if (result == SHIELD_UI_RESULT_CANCELED) {
        ++ui.canceled;
    }
    else {
        ++ui.timeouts;
    }
}

static uint32_t frame_interval(const ui_state_t *state) {
    switch (state->mode) {
        case UI_MODE_BOOT:
            return 70u;
        case UI_MODE_CONFIRM:
            return 80u;
        case UI_MODE_RESULT:
            return 250u;
        default:
            switch (state->page) {
                case UI_PAGE_STATUS:
                case UI_PAGE_GUIDE:
                    return 1000u;
                default:
                    return 90u;
            }
    }
}

/* ------------------------------------------------------------------------- */
/* Drawing helpers                                                           */
/* ------------------------------------------------------------------------- */

static void draw_header(shield_gfx_t *gfx, const char *title, const char *right,
                        uint16_t right_color) {
    shield_gfx_fill_rect(gfx, 0, 0, SHIELD_LCD_WIDTH, 24, C_PANEL);
    shield_gfx_blit_emblem(gfx, &shield_emblem_24, 4, 0, C_ACCENT);
    shield_gfx_text(gfx, 34, 3, title, C_ACCENT, 150);
    if (right != NULL) {
        int width = shield_gfx_text_width(right);
        shield_gfx_text(gfx, SHIELD_LCD_WIDTH - 8 - width, 3, right, right_color, width);
    }
    shield_gfx_hline(gfx, 0, 23, SHIELD_LCD_WIDTH, C_LINE);
}

static void draw_center_fit(shield_gfx_t *gfx, int y, const char *text, uint16_t color,
                            int max_width) {
    int width = shield_gfx_text_width(text);
    if (width <= max_width) {
        shield_gfx_text(gfx, (SHIELD_LCD_WIDTH - width) / 2, y, text, color, width);
        return;
    }
    int x = (SHIELD_LCD_WIDTH - max_width) / 2;
    shield_gfx_text_wrapped(gfx, x, y, text, color, max_width, 16, 1);
}

static void draw_value_right(shield_gfx_t *gfx, int y, const char *text, uint16_t color) {
    int width = shield_gfx_text_width(text);
    shield_gfx_text(gfx, SHIELD_LCD_WIDTH - 10 - width, y, text, color, width);
}

static void draw_uptime(shield_gfx_t *gfx, uint32_t now, uint32_t boot_ms, int y) {
    uint32_t uptime = now - boot_ms;
    unsigned int minutes = (unsigned int)(uptime / 60000u);
    unsigned int seconds = (unsigned int)((uptime / 1000u) % 60u);
    char text[24];
    snprintf(text, sizeof(text), "值守 %02u:%02u", minutes, seconds);
    draw_value_right(gfx, y, text, C_MUTED);
}

static void draw_status_dot(shield_gfx_t *gfx, int x, int y, uint16_t color) {
    shield_gfx_fill_circle(gfx, x, y, 3, color);
}

static void draw_background(shield_gfx_t *gfx) {
    shield_gfx_fill_rect(gfx, 0, 0, SHIELD_LCD_WIDTH, SHIELD_LCD_HEIGHT, C_BACKGROUND);
}

static uint32_t hash32(uint32_t value) {
    value ^= value >> 16;
    value *= 0x7FEB352Du;
    value ^= value >> 15;
    value *= 0x846CA68Bu;
    value ^= value >> 16;
    return value;
}

static void draw_boot_stars(shield_gfx_t *gfx, uint32_t now) {
    for (uint32_t i = 0; i < 28; ++i) {
        int x = (int)(hash32(i * 97u + 11u) % SHIELD_LCD_WIDTH);
        int y = (int)(hash32(i * 193u + 37u) % SHIELD_LCD_HEIGHT);
        uint32_t phase = (now / 140u + i * 7u) % 17u;
        if (phase < 3u) {
            continue;
        }
        uint16_t color = (i % 5u) == 0 ? C_TEXT : C_ACCENT_DIM;
        shield_gfx_blend_pixel(gfx, x, y, color, (uint8_t)(40u + (phase >= 10u ? 110u : 30u)));
        if ((i % 9u) == 0u) {
            shield_gfx_blend_pixel(gfx, x + 1, y, color, 45);
            shield_gfx_blend_pixel(gfx, x, y + 1, color, 45);
        }
    }
}

static void draw_orbit(shield_gfx_t *gfx, int cx, int cy, int radius, uint32_t now,
                       uint16_t color, bool label_ring) {
    (void)label_ring;
    if (radius <= 8) {
        return;
    }
    shield_gfx_circle(gfx, cx, cy, radius, mix_color(C_BACKGROUND, color, 85, 255));
    shield_gfx_circle(gfx, cx, cy, radius > 3 ? radius - 3 : radius, mix_color(C_BACKGROUND, C_DANGER, 80, 255));

    uint32_t phase = (uint32_t)(((uint64_t)now * 341u) / 1000u);
    for (uint32_t comet = 0; comet < 3; ++comet) {
        int px = 0;
        int py = 0;
        int have_prev = 0;
        for (uint32_t step = 0; step < 21; ++step) {
            int x;
            int y;
            shield_gfx_polar(cx, cy, radius, (uint16_t)(phase + comet * 341u + step * 5u), &x, &y);
            if (step > 15 && step < 20) {
                uint8_t alpha = (uint8_t)(70u + (step - 15) * 35u);
                shield_gfx_blend_pixel(gfx, x, y, color, alpha);
            }
            if (have_prev) {
                shield_gfx_line(gfx, px, py, x, y, color);
            }
            px = x;
            py = y;
            have_prev = 1;
        }
    }
}

static void draw_confirm_top(shield_gfx_t *gfx, const ui_request_t *request) {
    shield_gfx_fill_rect(gfx, 0, 0, SHIELD_LCD_WIDTH, 24, C_PANEL);
    const char *label = proto_label(request->proto);
    int label_width = shield_gfx_text_width(label);
    uint16_t accent = proto_color(request->proto);
    shield_gfx_fill_rect(gfx, 5, 2, label_width + 10, 19, mix_color(C_PANEL, accent, 42, 255));
    shield_gfx_text(gfx, 10, 3, label, C_ACCENT, label_width);
    int divider = 5 + label_width + 15;
    shield_gfx_vline(gfx, divider, 4, 15, C_LINE);

    int action_x = divider + 6;
    int cancel_width = SHIELD_CANCEL_HOLD_MS > 0 ? shield_gfx_text_width("长按取消") : 0;
    int cancel_x = SHIELD_LCD_WIDTH - 8 - cancel_width;
    int action_max = cancel_x - 5 - action_x;
    if (action_max > 16) {
        shield_gfx_text(gfx, action_x, 3, request->action, C_TEXT, action_max);
    }
    if (SHIELD_CANCEL_HOLD_MS > 0) {
        shield_gfx_text(gfx, cancel_x, 3, "长按取消", C_ACCENT_DIM, cancel_width);
    }
}

static void draw_request_text(shield_gfx_t *gfx, const ui_request_t *request) {
    shield_gfx_text(gfx, 10, 24, "请求方", C_MUTED, 80);
    const char *requester = request->requester[0] != '\0' ? request->requester : "-";
    shield_gfx_text_wrapped(gfx, 10, 40, requester, C_TEXT, 220, 16, 2);
    shield_gfx_text(gfx, 10, 73, "凭据", C_MUTED, 80);
    const char *credential = request->credential[0] != '\0' ? request->credential : "-";
    shield_gfx_text_wrapped(gfx, 10, 90, credential, C_ACCENT, 220, 16, 1);
}

static void draw_confirm(shield_gfx_t *gfx, const ui_state_t *state, uint32_t now) {
    draw_background(gfx);
    draw_confirm_top(gfx, &state->current);
    uint32_t elapsed = now - state->confirm_started;
    uint32_t remaining = state->confirm_timeout > elapsed ? state->confirm_timeout - elapsed : 0;
    uint32_t bar = state->confirm_timeout == 0 ? 0 : (uint32_t)((uint64_t)SHIELD_LCD_WIDTH * remaining / state->confirm_timeout);
    shield_gfx_fill_rect(gfx, 0, 21, SHIELD_LCD_WIDTH, 3, C_DANGER_DARK);
    shield_gfx_fill_rect(gfx, 0, 21, (int)bar, 3, C_ACCENT);
    shield_gfx_hline(gfx, 0, 24, SHIELD_LCD_WIDTH, C_LINE);

    draw_request_text(gfx, &state->current);

    uint32_t pulse = (now / 320u) & 1u;
    draw_center_fit(gfx, 110, "请按下按钮以确认", pulse ? C_TEXT : C_ACCENT, 224);
    shield_gfx_hline(gfx, 12, 130, SHIELD_LCD_WIDTH - 24, C_DANGER_DARK);
    shield_gfx_hline(gfx, 12, 131, SHIELD_LCD_WIDTH - 24, mix_color(C_BACKGROUND, C_DANGER, 90, 255));

    /* A restrained frame makes the attention state obvious even at a glance. */
    shield_gfx_rect(gfx, 0, 0, SHIELD_LCD_WIDTH, SHIELD_LCD_HEIGHT,
                    pulse ? C_ACCENT_DIM : C_DANGER_DARK);
}

static void draw_check(shield_gfx_t *gfx, int cx, int cy, uint16_t color) {
    shield_gfx_line(gfx, cx - 8, cy, cx - 3, cy + 5, color);
    shield_gfx_line(gfx, cx - 4, cy + 5, cx + 9, cy - 8, color);
    shield_gfx_line(gfx, cx - 8, cy + 1, cx - 3, cy + 6, color);
    shield_gfx_line(gfx, cx - 3, cy + 6, cx + 10, cy - 7, color);
}

static void draw_cross(shield_gfx_t *gfx, int cx, int cy, uint16_t color) {
    shield_gfx_line(gfx, cx - 8, cy - 8, cx + 8, cy + 8, color);
    shield_gfx_line(gfx, cx + 8, cy - 8, cx - 8, cy + 8, color);
    shield_gfx_line(gfx, cx - 8, cy - 7, cx + 8, cy + 9, color);
    shield_gfx_line(gfx, cx + 8, cy - 7, cx - 8, cy + 9, color);
}

static void draw_clock(shield_gfx_t *gfx, int cx, int cy, uint16_t color) {
    shield_gfx_circle(gfx, cx, cy, 10, color);
    shield_gfx_circle(gfx, cx, cy, 9, color);
    shield_gfx_line(gfx, cx, cy, cx, cy - 6, color);
    shield_gfx_line(gfx, cx, cy, cx + 6, cy + 2, color);
}

static void draw_result(shield_gfx_t *gfx, const ui_state_t *state) {
    draw_background(gfx);
    uint16_t accent;
    const char *title;
    const char *hint;
    if (state->result == SHIELD_UI_RESULT_CONFIRMED) {
        accent = C_SUCCESS;
        title = "已确认";
        hint = "凭据已授权本次请求";
    }
    else if (state->result == SHIELD_UI_RESULT_CANCELED) {
        accent = C_DANGER;
        title = "已取消";
        hint = "未授权任何凭据";
    }
    else {
        accent = C_DANGER;
        title = "已超时";
        hint = "等待确认超时";
    }

    shield_gfx_fill_rect(gfx, 0, 0, SHIELD_LCD_WIDTH, SHIELD_LCD_HEIGHT, C_BACKGROUND);
    shield_gfx_fill_rect(gfx, 0, 0, SHIELD_LCD_WIDTH, 4, accent);

    char summary[80];
    snprintf(summary, sizeof(summary), "%s · %s", proto_label(state->last.proto), state->last.action);
    draw_center_fit(gfx, 10, summary, C_MUTED, 224);

    shield_gfx_fill_circle(gfx, 120, 47, 18, mix_color(C_BACKGROUND, accent, 26, 255));
    shield_gfx_circle(gfx, 120, 47, 20, accent);
    shield_gfx_circle(gfx, 120, 47, 19, accent);
    if (state->result == SHIELD_UI_RESULT_CONFIRMED) {
        draw_check(gfx, 120, 47, accent);
    }
    else if (state->result == SHIELD_UI_RESULT_CANCELED) {
        draw_cross(gfx, 120, 47, accent);
    }
    else {
        draw_clock(gfx, 120, 47, accent);
    }

    draw_center_fit(gfx, 70, title, accent, 224);
    draw_center_fit(gfx, 89, state->last.requester, C_TEXT, 224);
    draw_center_fit(gfx, 108, hint, C_MUTED, 224);
    shield_gfx_hline(gfx, 20, 131, SHIELD_LCD_WIDTH - 40, C_LINE);
}

static void draw_home(shield_gfx_t *gfx, const ui_state_t *state, uint32_t now) {
    draw_background(gfx);
    draw_header(gfx, shield_brand_product, state->usb_mounted ? "USB 在线" : "等待主机",
                state->usb_mounted ? C_SUCCESS : C_MUTED);

    int cx = 120;
    int cy = 58;
    uint32_t phase = (now / 8u) & 0x3FFu;
    /* Faint halo and a couple of slowly orbiting points; the emblem stays the
       focal point. */
    shield_gfx_circle(gfx, cx, cy, 33, mix_color(C_BACKGROUND, C_ACCENT_DIM, 110, 255));
    shield_gfx_circle(gfx, cx, cy, 34, mix_color(C_BACKGROUND, C_DANGER, 75, 255));
    for (unsigned int i = 0; i < 2; ++i) {
        int x;
        int y;
        shield_gfx_polar(cx, cy, 34, (uint16_t)(phase + (i == 0 ? 0 : 512)), &x, &y);
        shield_gfx_fill_circle(gfx, x, y, 1, i == 0 ? C_ACCENT : C_DANGER);
    }
    shield_gfx_blit_emblem(gfx, &shield_emblem_64, 88, 26, C_ACCENT);

    int scan_y = 28 + (int)((now / 35u) % 60u);
    shield_gfx_blend_pixel(gfx, 88 + (int)((now / 17u) % 64u), scan_y, C_TEXT, 70);

    draw_center_fit(gfx, 91, shield_brand_organization, C_ACCENT, 224);
    shield_gfx_hline(gfx, 0, 109, SHIELD_LCD_WIDTH, C_LINE);
    draw_status_dot(gfx, 12, 119, state->usb_mounted ? C_SUCCESS : C_ACCENT_DIM);
    shield_gfx_text(gfx, 22, 111, state->usb_mounted ? "等待安全请求" : "等待主机连接", C_MUTED, 130);
    draw_uptime(gfx, now, state->boot_ms, 111);
}

static void draw_status_row(shield_gfx_t *gfx, int y, const char *label, uint32_t value,
                            uint16_t value_color) {
    char text[16];
    snprintf(text, sizeof(text), "%lu", (unsigned long)value);
    shield_gfx_text(gfx, 14, y, label, C_TEXT, 150);
    draw_value_right(gfx, y, text, value_color);
    shield_gfx_hline(gfx, 14, y + 17, SHIELD_LCD_WIDTH - 28, mix_color(C_BACKGROUND, C_LINE, 150, 255));
}

static void draw_status_page(shield_gfx_t *gfx, const ui_state_t *state) {
    draw_background(gfx);
    draw_header(gfx, "运行状态", state->usb_mounted ? "USB 在线" : "等待主机",
                state->usb_mounted ? C_SUCCESS : C_MUTED);
    draw_status_row(gfx, 26, "FIDO 请求", state->fido_requests, C_ACCENT);
    draw_status_row(gfx, 43, "CCID 请求", state->ccid_requests, C_ACCENT);
    draw_status_row(gfx, 60, "OTP 请求", state->otp_requests, C_ACCENT);
    draw_status_row(gfx, 77, "已确认", state->confirmed, C_SUCCESS);
    draw_status_row(gfx, 94, "已取消", state->canceled, C_MUTED);
    draw_status_row(gfx, 111, "已超时", state->timeouts, C_DANGER);
}

static void draw_guide_page(shield_gfx_t *gfx, uint32_t now) {
    draw_background(gfx);
    draw_header(gfx, "操作指引", "BOOTSEL", C_MUTED);
    char lines[5][64];
    copy_cstr_clean(lines[0], sizeof(lines[0]), "短按 BOOTSEL 确认");
#if SHIELD_CANCEL_HOLD_MS > 0
    snprintf(lines[1], sizeof(lines[1]), "长按 %lu.%lu 秒取消",
             (unsigned long)(SHIELD_CANCEL_HOLD_MS / 1000u),
             (unsigned long)((SHIELD_CANCEL_HOLD_MS % 1000u) / 100u));
#else
    copy_cstr_clean(lines[1], sizeof(lines[1]), "长按 1.2 秒取消");
#endif
    snprintf(lines[2], sizeof(lines[2]), "空闲 %lu 秒调暗", (unsigned long)(IDLE_DIM_MS / 1000u));
    snprintf(lines[3], sizeof(lines[3]), "空闲 %lu 秒熄屏", (unsigned long)(IDLE_OFF_MS / 1000u));
    copy_cstr_clean(lines[4], sizeof(lines[4]), "按 BOOTSEL 唤醒");

    for (int i = 0; i < 5; ++i) {
        int y = 26 + i * 16;
        shield_gfx_fill_circle(gfx, 13, y + 9, 2, i == 1 ? C_DANGER : C_ACCENT);
        shield_gfx_text(gfx, 24, y, lines[i], C_TEXT, 204);
    }
    shield_gfx_hline(gfx, 0, 110, SHIELD_LCD_WIDTH, C_LINE);
    uint32_t glow = (now / 500u) & 1u;
    draw_center_fit(gfx, 113, "FIDO2 · CCID 二次确认", glow ? C_ACCENT : C_ACCENT_DIM, 224);
}

static void draw_radar_page(shield_gfx_t *gfx, const ui_state_t *state, uint32_t now) {
    draw_background(gfx);
    draw_header(gfx, shield_brand_link_page_title, state->usb_mounted ? "静默" : "待机",
                state->usb_mounted ? C_SUCCESS : C_MUTED);

    int cx = 62;
    int cy = 79;
    shield_gfx_circle(gfx, cx, cy, 34, mix_color(C_BACKGROUND, C_ACCENT_DIM, 140, 255));
    shield_gfx_circle(gfx, cx, cy, 22, mix_color(C_BACKGROUND, C_ACCENT_DIM, 90, 255));
    shield_gfx_circle(gfx, cx, cy, 11, mix_color(C_BACKGROUND, C_LINE, 190, 255));
    shield_gfx_hline(gfx, cx - 34, cy, 68, mix_color(C_BACKGROUND, C_LINE, 180, 255));
    shield_gfx_vline(gfx, cx, cy - 34, 68, mix_color(C_BACKGROUND, C_LINE, 160, 255));

    uint32_t sweep = (uint32_t)(((uint64_t)now * 341u) / 1000u);
    for (unsigned int tail = 0; tail < 4; ++tail) {
        int x0;
        int y0;
        int x1;
        int y1;
        shield_gfx_polar(cx, cy, 30, (uint16_t)(sweep - tail * 34u), &x0, &y0);
        shield_gfx_polar(cx, cy, 16, (uint16_t)(sweep - tail * 34u - 4u), &x1, &y1);
        uint16_t color = tail == 0 ? C_ACCENT : mix_color(C_BACKGROUND, C_ACCENT_DIM, 170 - tail * 33u, 255);
        shield_gfx_line(gfx, cx, cy, x0, y0, color);
        shield_gfx_line(gfx, cx, cy, x1, y1, color);
    }
    int bx;
    int by;
    shield_gfx_polar(cx, cy, 34, (uint16_t)sweep, &bx, &by);
    shield_gfx_fill_circle(gfx, bx, by, 2, C_TEXT);

    uint32_t blink = (now / 450u) & 1u;
    int tx;
    int ty;
    shield_gfx_polar(cx, cy, 25, 196, &tx, &ty);
    shield_gfx_fill_circle(gfx, tx, ty, 2, blink ? C_DANGER : C_DANGER_DARK);
    shield_gfx_polar(cx, cy, 15, 302, &tx, &ty);
    shield_gfx_fill_circle(gfx, tx, ty, 2, blink ? C_ACCENT : C_ACCENT_DIM);

    shield_gfx_vline(gfx, 104, 32, 94, C_LINE);
    shield_gfx_text(gfx, 114, 30, "信道", C_MUTED, 100);
    shield_gfx_text(gfx, 114, 46, "CH-07", C_ACCENT, 110);
    shield_gfx_text(gfx, 114, 62, "未决", C_MUTED, 100);
    shield_gfx_text(gfx, 114, 78, "0", C_TEXT, 100);
    shield_gfx_text(gfx, 114, 94, "状态", C_MUTED, 100);
    shield_gfx_text(gfx, 114, 110, "静默值守", C_SUCCESS, 114);
}

static void draw_boot(shield_gfx_t *gfx, const ui_state_t *state, uint32_t now) {
    uint32_t t = now - state->boot_since;
    draw_background(gfx);
    draw_boot_stars(gfx, now);

    uint32_t size;
    int emblem_y;
    if (t < 1500u) {
        size = 96;
        emblem_y = 8;
    }
    else if (t < 1700u) {
        size = 80;
        emblem_y = 16;
    }
    else {
        size = 64;
        uint32_t settle = clamp_u32(t - 1700u, 400u);
        emblem_y = 22 - (int)(settle * 4u / 400u);
    }
    int emblem_x = (SHIELD_LCD_WIDTH - (int)size) / 2;
    int radius = (int)size / 2 + 6;
    int cx = SHIELD_LCD_WIDTH / 2;
    int cy = emblem_y + (int)size / 2;

    if (t > 250u) {
        draw_orbit(gfx, cx, cy, radius, now, C_ACCENT, false);
    }
    const shield_emblem_t *emblem = &shield_emblem_96;
    if (size == 80) {
        emblem = &shield_emblem_80;
    }
    else if (size == 64) {
        emblem = &shield_emblem_64;
    }
    shield_gfx_blit_emblem(gfx, emblem, emblem_x, emblem_y, C_ACCENT);

    if (t >= 2100u) {
        int title_w = shield_gfx_text_width(shield_brand_organization);
        if (title_w > 224) {
            title_w = 224;
        }
        int title_x = (SHIELD_LCD_WIDTH - title_w) / 2;
        uint32_t reveal = clamp_u32((t - 2100u) * (uint32_t)title_w / 900u, (uint32_t)title_w);
        shield_gfx_set_clip(gfx, 0, 0, title_x + (int)reveal, SHIELD_LCD_HEIGHT);
        shield_gfx_text(gfx, title_x, 88, shield_brand_organization, C_TEXT, title_w);
        shield_gfx_reset_clip(gfx);
        if (reveal < (uint32_t)title_w && ((t / 180u) & 1u) != 0u) {
            shield_gfx_fill_rect(gfx, title_x + (int)reveal, 91, 2, 14, C_ACCENT);
        }
    }
    if (t >= 3000u) {
        uint32_t amount = clamp_u32((t - 3000u) * 255u / 350u, 255u);
        uint16_t color = (uint16_t)mix_color(C_BACKGROUND, C_MUTED, amount, 255u);
        draw_center_fit(gfx, 108, shield_brand_tagline, color, 224);
    }
    if (t >= 3200u) {
        uint32_t width = (uint32_t)((uint64_t)(SHIELD_LCD_WIDTH - 40) * clamp_u32(t, BOOT_DURATION_MS) / BOOT_DURATION_MS);
        shield_gfx_fill_rect(gfx, 20, 129, SHIELD_LCD_WIDTH - 40, 3, C_DANGER_DARK);
        shield_gfx_fill_rect(gfx, 20, 129, (int)width, 3, C_ACCENT);
        if (t > 4500u) {
            shield_gfx_fill_rect(gfx, 20 + (int)width - 8, 129, 8, 3, C_TEXT);
        }
    }
}

static void draw_page(shield_gfx_t *gfx, const ui_state_t *state, uint32_t now) {
    switch (state->mode) {
        case UI_MODE_BOOT:
            draw_boot(gfx, state, now);
            break;
        case UI_MODE_CONFIRM:
            draw_confirm(gfx, state, now);
            break;
        case UI_MODE_RESULT:
            draw_result(gfx, state);
            break;
        default:
            switch (state->page) {
                case UI_PAGE_STATUS:
                    draw_status_page(gfx, state);
                    break;
                case UI_PAGE_GUIDE:
                    draw_guide_page(gfx, now);
                    break;
                case UI_PAGE_RADAR:
                    draw_radar_page(gfx, state, now);
                    break;
                case UI_PAGE_HOME:
                default:
                    draw_home(gfx, state, now);
                    break;
            }
            break;
    }
}

static void render_current(uint32_t now) {
    for (int y = 0; y < SHIELD_LCD_HEIGHT; y += UI_BAND_H) {
        int h = SHIELD_LCD_HEIGHT - y;
        if (h > UI_BAND_H) {
            h = UI_BAND_H;
        }
        shield_gfx_t gfx;
        shield_gfx_init(&gfx, band_pixels, SHIELD_LCD_WIDTH, y, h);
        draw_page(&gfx, &render_state, now);
        shield_ui_backend_present(y, h, band_pixels);
    }
}

static void render_now(uint32_t now) {
    UI_LOCK();
    snapshot_locked();
    UI_UNLOCK();
    render_current(now);
    UI_LOCK();
    ui.last_render_ms = now;
    ui.force_redraw = false;
    UI_UNLOCK();
}

/* ------------------------------------------------------------------------- */
/* Public API                                                                */
/* ------------------------------------------------------------------------- */

void shield_ui_init(void) {
#if defined(SHIELD_UI_USE_LOCK)
    critical_section_init(&ui_lock);
#endif
    memset(&ui, 0, sizeof(ui));
    memset(&render_state, 0, sizeof(render_state));
    uint32_t now = shield_ui_backend_now_ms();
    ui.mode = UI_MODE_IDLE;
    ui.page = UI_PAGE_HOME;
    ui.boot_ms = now;
    ui.idle_since = now;
    ui.next_page_ms = now + IDLE_PAGE_MS;
    ui.last_render_ms = now;
    ui.last_button_poll_ms = now;
    ui.force_redraw = true;
    ui.backlight = 0;
    ui.usb_mounted = false;
    ui.button_down = true;
    request_default(&ui.request);
}

void shield_ui_boot_begin(void) {
    uint32_t now = shield_ui_backend_now_ms();
    UI_LOCK();
    ui.mode = UI_MODE_BOOT;
    ui.boot_ms = now;
    ui.boot_since = now;
    ui.idle_since = now;
    ui.has_request = false;
    ui.backlight = 0;
    ui.force_redraw = true;
    UI_UNLOCK();
    shield_ui_backend_backlight(0);
}

bool shield_ui_boot_active(void) {
    UI_LOCK();
    bool active = ui.mode == UI_MODE_BOOT;
    UI_UNLOCK();
    return active;
}

void shield_ui_force_redraw(void) {
    UI_LOCK();
    ui.force_redraw = true;
    UI_UNLOCK();
}

void shield_ui_prepare_request(shield_ui_proto_t proto, const char *action,
                               const char *requester, size_t requester_len,
                               const char *credential, size_t credential_len) {
    UI_LOCK();
    ui.request.proto = proto;
    copy_cstr_clean(ui.request.action, sizeof(ui.request.action), action);
    copy_clean(ui.request.requester, sizeof(ui.request.requester), requester, requester_len);
    copy_clean(ui.request.credential, sizeof(ui.request.credential), credential, credential_len);
    ui.has_request = true;
    UI_UNLOCK();
}

void shield_ui_prepare_request_str(shield_ui_proto_t proto, const char *action,
                                   const char *requester, const char *credential) {
    shield_ui_prepare_request(proto, action, requester,
                              requester == NULL ? 0 : strlen(requester),
                              credential, credential == NULL ? 0 : strlen(credential));
}

void shield_ui_prepare_u2f_request(shield_ui_proto_t proto, const char *action,
                                   const uint8_t app_id[32], const char *credential) {
    char display[48];
    snprintf(display, sizeof(display), "应用 0x%02X%02X%02X%02X%02X%02X%02X%02X",
             app_id[0], app_id[1], app_id[2], app_id[3],
             app_id[4], app_id[5], app_id[6], app_id[7]);
    shield_ui_prepare_request_str(proto, action, display, credential);
}

void shield_ui_confirm_begin(uint32_t timeout_ms) {
    uint32_t now = shield_ui_backend_now_ms();
    UI_LOCK();
    start_confirm_locked(now, timeout_ms);
    UI_UNLOCK();
    shield_ui_backend_backlight(100);
    render_now(now);
}

void shield_ui_confirm_end(shield_ui_result_t result) {
    uint32_t now = shield_ui_backend_now_ms();
    UI_LOCK();
    if (ui.mode != UI_MODE_CONFIRM) {
        UI_UNLOCK();
        return;
    }
    start_result_locked(now, result);
    UI_UNLOCK();
    shield_ui_backend_backlight(100);
    render_now(now);
}

void shield_ui_task(void) {
    uint32_t now = shield_ui_backend_now_ms();
    bool raw_button = false;
    bool mode_is_idle;
    bool poll_button;

    UI_LOCK();
    mode_is_idle = ui.mode == UI_MODE_IDLE;
    poll_button = mode_is_idle && now - ui.last_button_poll_ms >= 50u;
    if (poll_button) {
        ui.last_button_poll_ms = now;
    }
    UI_UNLOCK();
    if (poll_button) {
        raw_button = shield_ui_backend_button_pressed();
    }
    bool usb_mounted = shield_ui_backend_usb_mounted();

    uint8_t desired_backlight;
    bool render_due;
    bool force;
    uint8_t previous_backlight;
    UI_LOCK();
    previous_backlight = ui.backlight;
    if (ui.usb_mounted != usb_mounted) {
        ui.usb_mounted = usb_mounted;
        ui.force_redraw = true;
    }

    switch (ui.mode) {
        case UI_MODE_BOOT: {
            uint32_t t = now - ui.boot_since;
            if (t >= BOOT_DURATION_MS) {
                enter_idle_locked(now);
                desired_backlight = 100;
            }
            else {
                desired_backlight = t >= 800u ? 100 : (uint8_t)(t * 100u / 800u);
            }
            break;
        }
        case UI_MODE_CONFIRM:
            desired_backlight = 100;
            /* wait_button() remains authoritative for ending the wait. */
            break;
        case UI_MODE_RESULT:
            if ((int32_t)(now - ui.result_until) >= 0) {
                enter_idle_locked(now);
                desired_backlight = 100;
            }
            else {
                desired_backlight = 100;
            }
            break;
        case UI_MODE_IDLE:
        default:
            if (raw_button && !ui.button_down) {
                ui.idle_since = now;
                ui.force_redraw = true;
            }
            ui.button_down = raw_button;
            if ((int32_t)(now - ui.next_page_ms) >= 0) {
                ui.page = (ui_page_t)((ui.page + 1) % UI_PAGE_COUNT);
                ui.next_page_ms = now + IDLE_PAGE_MS;
                ui.force_redraw = true;
            }
            {
                uint32_t idle = now - ui.idle_since;
                if (idle >= IDLE_OFF_MS) {
                    desired_backlight = 0;
                }
                else if (idle >= IDLE_DIM_MS) {
                    desired_backlight = 20;
                }
                else {
                    desired_backlight = 100;
                }
            }
            break;
    }

    if (ui.backlight != desired_backlight) {
        ui.backlight = desired_backlight;
    }
    force = ui.force_redraw;
    render_due = force || (desired_backlight > 0 && now - ui.last_render_ms >= frame_interval(&ui));
    /* Give the host a quiet enumeration window after the boot animation.
       Drawing the idle page on this device is slow enough (especially with
       a colour emblem) to starve tud_task() and lose the enumeration. */
    bool usb_settle = ui.mode == UI_MODE_IDLE && !ui.usb_mounted && ui.idle_rendered &&
                      now - ui.idle_since < USB_SETTLE_MS;
    bool will_render = desired_backlight > 0 && render_due && !usb_settle;
    if (will_render) {
        ui.force_redraw = false;
        ui.last_render_ms = now;
        if (ui.mode == UI_MODE_IDLE) {
            ui.idle_rendered = true;
        }
    }
    snapshot_locked();
    UI_UNLOCK();

    if (previous_backlight != desired_backlight) {
        shield_ui_backend_backlight(desired_backlight);
    }
    if (will_render) {
        render_current(now);
    }
}
