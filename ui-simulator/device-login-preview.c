#define SDL_MAIN_HANDLED
#include <SDL2/SDL.h>
#include "lvgl.h"
#include "meter_codex_login.h"

#include <stdio.h>
#include <string.h>

static meter_codex_login_t login;
static lv_obj_t *instructions, *uri, *code, *status, *button_text;

static uint64_t clock_s(void *ctx)
{
    (void)ctx;
    return SDL_GetTicks64() / 1000;
}

static bool fixture_begin(void *ctx, meter_codex_login_challenge_t *challenge)
{
    (void)ctx;
    strcpy(challenge->user_code, "DEMO-ONLY");
    challenge->device_code[0] = 1;
    challenge->device_code_size = 1;
    challenge->expires_in_s = 120;
    return true;
}

static meter_codex_login_poll_result_t fixture_poll(void *ctx, const uint8_t *device_code,
                                                   size_t size, meter_codex_login_session_t *session)
{
    (void)ctx;
    (void)device_code;
    (void)size;
    (void)session;
    return METER_CODEX_LOGIN_POLL_PENDING;
}

static bool fixture_no_storage(void *ctx, const uint8_t *session, size_t size)
{
    (void)ctx;
    (void)session;
    (void)size;
    return false;
}

static const meter_codex_login_ops_t ops = {
    .verification_uri = "https://login.example.invalid/device",
    .monotonic_s = clock_s,
    .begin = fixture_begin,
    .poll = fixture_poll,
    .persist = fixture_no_storage,
};

static lv_obj_t *label(lv_obj_t *parent, int y, const lv_font_t *font, uint32_t color, const char *text)
{
    lv_obj_t *obj = lv_label_create(parent);
    lv_obj_set_width(obj, 400);
    lv_obj_align(obj, LV_ALIGN_TOP_MID, 0, y);
    lv_obj_set_style_text_align(obj, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(obj, font, 0);
    lv_obj_set_style_text_color(obj, lv_color_hex(color), 0);
    lv_label_set_text(obj, text);
    return obj;
}

static void update(lv_timer_t *timer)
{
    (void)timer;
    static meter_codex_login_status_t last_status = METER_CODEX_LOGIN_UNAVAILABLE;
    static uint32_t last_remaining;
    meter_codex_login_step(&login, &ops);
    const meter_codex_login_view_t view = meter_codex_login_view(&login, &ops);
    if (view.status == last_status && view.remaining_s == last_remaining) return;
    last_status = view.status;
    last_remaining = view.remaining_s;
    const bool waiting = view.status == METER_CODEX_LOGIN_WAITING;
    lv_label_set_text(instructions, waiting ? "On your phone or computer:\nOpen the provider site and enter this code."
                                           : "See how a provider-issued code\nwould appear on this display.");
    lv_label_set_text(uri, waiting ? view.verification_uri : "");
    lv_label_set_text(code, waiting ? view.user_code : "");
    if (waiting) {
        lv_label_set_text_fmt(status, "Waiting for approval  |  %02u:%02u left",
                              (unsigned)view.remaining_s / 60, (unsigned)view.remaining_s % 60);
    } else {
        lv_label_set_text(status, view.status == METER_CODEX_LOGIN_CANCELLED ? "Preview cancelled"
                                : view.status == METER_CODEX_LOGIN_EXPIRED ? "Demo code expired"
                                : "Production login unavailable");
    }
    lv_label_set_text(button_text, waiting ? "Cancel" : "Start preview");
    lv_obj_center(button_text);
}

static void on_click(lv_event_t *event)
{
    (void)event;
    if (login.status == METER_CODEX_LOGIN_WAITING) meter_codex_login_cancel(&login);
    else meter_codex_login_start(&login);
    update(NULL);
}

int main(void)
{
    lv_init();
    lv_display_t *display = lv_sdl_window_create(480, 480);
    if (!display) return 1;
    SDL_SetWindowTitle(lv_sdl_window_get_window(display), "Codex Meter - SDL login preview");
    lv_sdl_mouse_create();
    lv_obj_t *screen = lv_screen_active();
    lv_obj_set_style_bg_color(screen, lv_color_hex(0x0b111b), 0);
    label(screen, 36, &lv_font_montserrat_16, 0xffcc72, "SDL PREVIEW  /  SYNTHETIC ONLY");
    label(screen, 68, &lv_font_montserrat_28, 0xf1f6ff, "Codex device login");
    instructions = label(screen, 124, &lv_font_montserrat_18, 0xc5d0e2, "");
    uri = label(screen, 194, &lv_font_montserrat_18, 0x95bfff, "");
    code = label(screen, 223, &lv_font_montserrat_48, 0xf1f6ff, "");
    status = label(screen, 301, &lv_font_montserrat_18, 0xc5d0e2, "");
    label(screen, 336, &lv_font_montserrat_16, 0xffcc72, "Demo only. Do not visit or enter the code.");
    lv_obj_t *button = lv_button_create(screen);
    lv_obj_set_size(button, 192, 52);
    lv_obj_align(button, LV_ALIGN_TOP_MID, 0, 374);
    lv_obj_set_style_bg_color(button, lv_color_hex(0x254567), 0);
    lv_obj_add_event_cb(button, on_click, LV_EVENT_CLICKED, NULL);
    button_text = lv_label_create(button);
    lv_obj_set_style_text_color(button_text, lv_color_hex(0xf1f6ff), 0);
    lv_obj_set_style_text_font(button_text, &lv_font_montserrat_18, 0);
    update(NULL);
    lv_timer_create(update, 100, NULL);
    for (;;) {
        lv_timer_handler();
        SDL_Delay(10);
    }
}
