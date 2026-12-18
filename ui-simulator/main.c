#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include "usage_payload.h"
#include "meter_account_selection.h"
#include <stdlib.h>
#include <string.h>

#define SDL_MAIN_HANDLED
#include <SDL2/SDL.h>

#include "lvgl.h"
#include "src/drivers/sdl/lv_sdl_mouse.h"
#include "src/drivers/sdl/lv_sdl_private.h"
#include "src/drivers/sdl/lv_sdl_window.h"
#include "meter_battery_model.h"
#include "meter_ui.h"
#include "meter_github.h"
#include "meter_widgets.h"
#include "usage_model.h"
#if CONFIG_METER_WIFI_STANDALONE
#include "meter_wifi_phone.h"
#include "meter_wifi_setup.h"
#endif

#if CONFIG_METER_OTA_ENABLED
#include "meter_ota.h"
#endif

#if CONFIG_METER_PHONE_SETTINGS
#include "meter_phone_server.h"
static bool settings_phone_active, settings_phone_forgotten;
static uint32_t settings_phone_started;
void meter_phone_begin(void)
{
    settings_phone_active = true;
    settings_phone_forgotten = false;
    settings_phone_started = SDL_GetTicks();
    puts("Phone fixture: begin");
}
void meter_phone_cancel(void)
{
    settings_phone_active = false;
    puts("Phone fixture: cancel");
}
void meter_phone_forget(void) { settings_phone_active = false; settings_phone_forgotten = true; }
void meter_phone_status(char url[160], char code[5], char message[96])
{
    const bool expired = SDL_GetTicks() - settings_phone_started >= 8000;
    snprintf(url, 160, "%s", settings_phone_active && !expired ?
             "http://192.0.2.1/phone" : "");
    snprintf(code, 5, "%s", settings_phone_active && !expired ? "1234" : "");
    snprintf(message, 96, "%s", settings_phone_forgotten ? "Saved phones forgotten." :
             expired ? "Expired. Go back and open again." : "Scan QR. Enter this PIN on your phone.");
}
#endif

#define SIMULATOR_WIDTH 480
#define SIMULATOR_HEIGHT 480
#define SCREENSHOT_SETTLE_MS 250
/* Ring animations run 600 ms; never wait for looping animations longer than this. */
#define SCREENSHOT_ANIMATION_LIMIT_MS 3000

int simulator_brightness = -1;
void meter_ui_simulator_set_page(uint8_t page);

typedef enum {
    ACTION_NONE = 0,
    ACTION_HEALTHY,
    ACTION_ATTENTION,
    ACTION_CRITICAL,
    ACTION_CACHED,
    ACTION_OFFLINE,
    ACTION_FIVE_HOUR,
    ACTION_MODEL_LOW,
    ACTION_BATTERY_LOW,
    ACTION_NO_SECONDARY,
    ACTION_FIVE_HOUR_ZERO,
    ACTION_WEEKLY_ZERO,
    ACTION_TOGGLE_CHARGING,
    ACTION_SYNCING,
    ACTION_FINDING,
    ACTION_PAIRING,
    ACTION_SETUP,
    ACTION_PRIMARY_EXPIRED,
    ACTION_EXTRA_EXPIRED,
    ACTION_LONG_LABELS,
    ACTION_PARALLEL,
    ACTION_PARALLEL_EDGE,
    ACTION_CLAUDE_ONLY,
    ACTION_PAGE_OVERVIEW,
    ACTION_PAGE_DETAILS,
} simulator_action_t;

typedef struct {
    usage_snapshot_t usage;
    meter_battery_snapshot_t battery;
} simulator_state_t;

static volatile simulator_action_t s_pending_action = ACTION_NONE;
static bool s_reset_fails;

static bool simulate_factory_reset(void)
{
    puts("Simulator: reset confirmed (no storage touched)");
    fflush(stdout);
    return !s_reset_fails;
}

#if CONFIG_METER_WIFI_STANDALONE
static unsigned wifi_fixture;
static bool phone_fixture_active, phone_fixture_screenshot;
static uint32_t phone_fixture_started;

bool meter_wifi_phone_request(void)
{
    if (phone_fixture_active) return false;
    phone_fixture_active = true;
    phone_fixture_started = SDL_GetTicks() - (phone_fixture_screenshot ? 1800U : 0U);
    return true;
}

void meter_wifi_phone_cancel(void)
{
    phone_fixture_active = false;
}

bool meter_wifi_phone_info(char *text, size_t capacity)
{
    const uint32_t elapsed = SDL_GetTicks() - phone_fixture_started;
    if (elapsed >= 8000U) phone_fixture_active = false;
    const char *instructions = "";
    if (phone_fixture_active) {
        if (elapsed >= 1800U) {
            if (capacity) snprintf(text, capacity, METER_WIFI_PHONE_INSTRUCTIONS,
                "PROV_SAMPLE", "0123456789abcdef01234567", "fedcba9876543210fedcba98");
            return true;
        }
        instructions = "Starting phone setup...";
    }
    if (capacity) snprintf(text, capacity, "%s", instructions);
    return phone_fixture_active;
}

const char *meter_wifi_setup_status(bool *can_edit)
{
    *can_edit = true;
    return wifi_fixture ? "Connection failed. Check the network name and password." :
                          "Not connected. Enter your 2.4 GHz Wi-Fi details.";
}

bool meter_wifi_setup_submit(const char *network, const char *password)
{
    if (!*network || strlen(password) < 8) return false;
    wifi_fixture = 1;
    return true;
}
#endif

#if CONFIG_METER_OTA_ENABLED
enum { OTA_IDLE, OTA_CHECKING, OTA_OFFERED, OTA_INSTALLING, OTA_FAILED };
static unsigned ota_fixture;
static uint32_t ota_fixture_deadline;
static meter_ota_progress_t ota_sample;
static bool ota_success;

bool meter_ota_take_success(void)
{
    bool show = ota_success;
    ota_success = false;
    return show;
}

meter_ota_progress_t meter_ota_progress(void)
{
    if (ota_fixture != OTA_INSTALLING) return (meter_ota_progress_t){0};
    return ota_sample;
}

static bool ota_preview(const char *state)
{
    ota_fixture = OTA_INSTALLING;
    ota_fixture_deadline = SDL_GetTicks() + 60000;
    ota_sample = (meter_ota_progress_t){.version="1.3.4", .total=2063136, .phase=METER_OTA_WRITING};
    if (!strcmp(state, "connecting")) ota_sample.phase = METER_OTA_CONNECTING;
    else if (!strcmp(state, "writing")) {
        ota_sample.written = 1320960;
        ota_sample.bytes_per_sec = 124000;
    } else if (!strcmp(state, "verifying") || !strcmp(state, "restarting")) {
        ota_sample.written = ota_sample.total;
        ota_sample.phase = !strcmp(state, "verifying") ? METER_OTA_VERIFYING : METER_OTA_RESTARTING;
    } else if (!strcmp(state, "success")) {
        ota_fixture = OTA_IDLE;
        ota_success = true;
    } else if (!strcmp(state, "failed")) ota_fixture = OTA_FAILED;
    else return false;
    return true;
}

void meter_ota_request(bool install)
{
    if (ota_fixture == OTA_CHECKING || ota_fixture == OTA_INSTALLING ||
        (install && ota_fixture != OTA_OFFERED)) return;
    if (install) ota_preview("writing");
    else ota_fixture = OTA_CHECKING;
    ota_fixture_deadline = SDL_GetTicks() + 1800;
}

const char *meter_ota_status(bool *can_install)
{
    static const char *const status[] = {
        "Fixture: check for a signed stable release.", "Fixture: checking for an update...",
        "Fixture: verified update available.", "Fixture: downloading and verifying...",
        "Fixture: update failed. Current firmware was kept.",
    };
    *can_install = ota_fixture == OTA_OFFERED;
    return status[ota_fixture];
}
#endif

static uint32_t simulator_now(void)
{
    return SDL_GetTicks();
}

static void set_usage_timestamps(simulator_state_t *state, uint32_t age_ms)
{
    const uint32_t now = simulator_now();
    if (state->usage.received_tick == 0) {
        state->usage.received_tick = now;
    }
    state->usage.freshness_tick = now - age_ms;
    state->usage.captured_at = (int64_t)now * 1000;
    state->battery.sampled_at_ms = now;
}

static simulator_state_t healthy_state(void)
{
    simulator_state_t state;
    memset(&state, 0, sizeof(state));

    state.usage.valid = true;
    state.usage.link_state = METER_LINK_LIVE;
    state.usage.source = METER_SOURCE_BLE;
    state.usage.used = 27;
    state.usage.remaining = 73;
    state.usage.window_mins = 10080;
    state.usage.resets_in = 6 * 86400 + 3 * 3600;
    state.usage.extra_remaining = 100;
    state.usage.extra_resets_in = 6 * 86400 + 3 * 3600;
    state.usage.next_poll_in = 42;
    snprintf(state.usage.plan, sizeof(state.usage.plan), "Pro");
    snprintf(state.usage.extra_name, sizeof(state.usage.extra_name),
             "GPT-5.3 Codex Spark");
    state.usage.account_count = 2;
    state.usage.selected_account = 0;
    snprintf(state.usage.accounts[0].id,
             sizeof(state.usage.accounts[0].id), "personal");
    snprintf(state.usage.accounts[0].label,
             sizeof(state.usage.accounts[0].label), "personal.owner@example.com");
    snprintf(state.usage.accounts[1].id,
             sizeof(state.usage.accounts[1].id), "work");
    snprintf(state.usage.accounts[1].label,
             sizeof(state.usage.accounts[1].label), "work.account@example.org");

    state.battery.valid = true;
    state.battery.battery_present = true;
    state.battery.charging = true;
    state.battery.vbus_present = true;
    state.battery.percent = 84;
    state.battery.voltage_mv = 4100;
    set_usage_timestamps(&state, 0);
    return state;
}

static void set_account(usage_account_t *account, const char *id, const char *label, bool valid,
                        int remaining, int window_mins, int resets_in)
{
    memset(account, 0, sizeof(*account));
    account->valid = valid;
    account->link_state = METER_LINK_LIVE;
    account->remaining = valid ? remaining : -1;
    account->used = valid ? 100 - remaining : -1;
    account->window_mins = window_mins;
    account->resets_in = valid ? resets_in : -1;
    account->extra_remaining = -1;
    account->extra_resets_in = -1;
    snprintf(account->id, sizeof(account->id), "%s", id);
    snprintf(account->label, sizeof(account->label), "%s", label);
}

/* Codex (selected) plus Claude, as sent by a companion with both providers signed in. */
static void parallel_state(simulator_state_t *state, int codex, bool claude_valid, int claude)
{
    *state = healthy_state();
    state->usage.account_count = 2;
    state->usage.selected_account = 0;
    set_account(&state->usage.accounts[0], "default", "Codex", true, codex, 300, 2 * 3600 + 14 * 60);
    set_account(&state->usage.accounts[1], METER_CLAUDE_ID, "Claude Code", claude_valid, claude, 10080,
                3 * 86400 + 6 * 3600);
    state->usage.remaining = codex;
    state->usage.used = 100 - codex;
    state->usage.window_mins = 300;
    state->usage.resets_in = 2 * 3600 + 14 * 60;
    state->usage.extra_remaining = -1;
    state->usage.extra_resets_in = -1;
}

static void apply_action(simulator_action_t action, simulator_state_t *state)
{
    if (!state) {
        return;
    }

    switch (action) {
    case ACTION_HEALTHY:
        *state = healthy_state();
        break;
    case ACTION_ATTENTION:
        *state = healthy_state();
        state->usage.used = 80;
        state->usage.remaining = 20;
        state->usage.resets_in = 3 * 3600 + 18 * 60;
        state->usage.extra_remaining = 32;
        state->usage.extra_resets_in = 1 * 3600 + 40 * 60;
        break;
    case ACTION_CRITICAL:
        *state = healthy_state();
        state->usage.used = 92;
        state->usage.remaining = 8;
        state->usage.resets_in = 48 * 60;
        state->usage.extra_remaining = 12;
        state->usage.extra_resets_in = 35 * 60;
        break;
    case ACTION_CACHED:
        state->usage.link_state = METER_LINK_STALE;
        set_usage_timestamps(state, 75 * 1000U);
        break;
    case ACTION_OFFLINE:
        state->usage.link_state = METER_LINK_OFFLINE;
        set_usage_timestamps(state, 185 * 1000U);
        break;
    case ACTION_FIVE_HOUR:
        *state = healthy_state();
        state->usage.used = 42;
        state->usage.remaining = 58;
        state->usage.window_mins = 300;
        state->usage.resets_in = 2 * 3600 + 11 * 60;
        break;
    case ACTION_MODEL_LOW:
        *state = healthy_state();
        state->usage.extra_remaining = 7;
        state->usage.extra_resets_in = 36 * 60;
        break;
    case ACTION_BATTERY_LOW:
        *state = healthy_state();
        state->battery.charging = false;
        state->battery.vbus_present = false;
        state->battery.percent = 9;
        set_usage_timestamps(state, 0);
        break;
    case ACTION_NO_SECONDARY:
        *state = healthy_state();
        state->usage.extra_remaining = -1;
        state->usage.extra_resets_in = -1;
        snprintf(state->usage.extra_name, sizeof(state->usage.extra_name),
                 "No separate model limit");
        break;
    case ACTION_FIVE_HOUR_ZERO:
        *state = healthy_state();
        state->usage.used = 100;
        state->usage.remaining = 0;
        state->usage.window_mins = 300;
        state->usage.resets_in = 32 * 60;
        break;
    case ACTION_WEEKLY_ZERO:
        *state = healthy_state();
        state->usage.used = 100;
        state->usage.remaining = 0;
        state->usage.window_mins = 10080;
        state->usage.resets_in = 19 * 3600 + 24 * 60;
        break;
    case ACTION_TOGGLE_CHARGING:
        state->battery.charging = !state->battery.charging;
        state->battery.vbus_present = state->battery.charging;
        state->battery.sampled_at_ms = simulator_now();
        break;
    case ACTION_SYNCING:
        *state = healthy_state();
        state->usage.valid = false;
        state->usage.link_state = METER_LINK_CONNECTING;
        break;
    case ACTION_FINDING:
        *state = healthy_state();
        state->usage.valid = false;
        state->usage.link_state = METER_LINK_DISCOVERING;
        break;
    case ACTION_PAIRING:
        *state = healthy_state();
        state->usage.link_state = METER_LINK_AUTH_REQUIRED;
        break;
    case ACTION_SETUP:
        *state = healthy_state();
        state->usage.valid = false;
        state->usage.account_count = 0;
        state->usage.link_state = METER_LINK_SETUP;
        state->usage.source = METER_SOURCE_WIFI;
        snprintf(state->usage.setup_ssid, sizeof(state->usage.setup_ssid), "Codex-Meter-DEMO");
        snprintf(state->usage.setup_psk, sizeof(state->usage.setup_psk), "DEMO-123456");
        break;
    case ACTION_PRIMARY_EXPIRED:
        state->usage.resets_in = 0;
        state->usage.link_state = METER_LINK_STALE;
        set_usage_timestamps(state, 75 * 1000U);
        break;
    case ACTION_EXTRA_EXPIRED:
        state->usage.extra_resets_in = 0;
        state->usage.link_state = METER_LINK_STALE;
        set_usage_timestamps(state, 75 * 1000U);
        break;
    case ACTION_LONG_LABELS:
        memset(state->usage.accounts[0].label, 'W', sizeof(state->usage.accounts[0].label) - 1);
        break;
    case ACTION_PARALLEL:
        parallel_state(state, 68, true, 41);
        break;
    case ACTION_PARALLEL_EDGE:
        parallel_state(state, 100, false, 0);
        break;
    case ACTION_CLAUDE_ONLY:
        *state = healthy_state();
        state->usage.account_count = 1;
        state->usage.selected_account = 0;
        set_account(&state->usage.accounts[0], METER_CLAUDE_ID, "Claude Code", true, 75, 10080,
                    5 * 86400 + 15 * 3600);
        state->usage.remaining = 75;
        state->usage.used = 25;
        state->usage.window_mins = 10080;
        state->usage.resets_in = 5 * 86400 + 15 * 3600;
        state->usage.extra_remaining = -1;
        state->usage.extra_resets_in = -1;
        state->usage.plan[0] = '\0';
        break;
    case ACTION_PAGE_OVERVIEW:
        meter_ui_simulator_set_page(0);
        break;
    case ACTION_PAGE_DETAILS:
        meter_ui_simulator_set_page(1);
        break;
    case ACTION_NONE:
    default:
        break;
    }
}

static int event_watch(void *context, SDL_Event *event)
{
    (void)context;
    if (event->type != SDL_KEYDOWN || event->key.repeat) {
        return 1;
    }

    switch (event->key.keysym.sym) {
    case SDLK_1:
        s_pending_action = ACTION_HEALTHY;
        break;
    case SDLK_2:
        s_pending_action = ACTION_ATTENTION;
        break;
    case SDLK_3:
        s_pending_action = ACTION_CRITICAL;
        break;
    case SDLK_4:
        s_pending_action = ACTION_OFFLINE;
        break;
    case SDLK_s:
        s_pending_action = ACTION_CACHED;
        break;
    case SDLK_5:
        s_pending_action = ACTION_FIVE_HOUR;
        break;
    case SDLK_6:
        s_pending_action = ACTION_MODEL_LOW;
        break;
    case SDLK_7:
        s_pending_action = ACTION_BATTERY_LOW;
        break;
    case SDLK_8:
        s_pending_action = ACTION_NO_SECONDARY;
        break;
    case SDLK_9:
        s_pending_action = ACTION_FIVE_HOUR_ZERO;
        break;
    case SDLK_0:
        s_pending_action = ACTION_WEEKLY_ZERO;
        break;
    case SDLK_c:
        s_pending_action = ACTION_TOGGLE_CHARGING;
        break;
    case SDLK_y:
        s_pending_action = ACTION_SYNCING;
        break;
    case SDLK_f:
        s_pending_action = ACTION_FINDING;
        break;
    case SDLK_p:
        s_pending_action = ACTION_PAIRING;
        break;
    case SDLK_LEFT:
        s_pending_action = ACTION_PAGE_OVERVIEW;
        break;
    case SDLK_RIGHT:
        s_pending_action = ACTION_PAGE_DETAILS;
        break;
    default:
        break;
    }
    return 1;
}

static simulator_action_t action_from_name(const char *name)
{
    if (!name || strcmp(name, "healthy") == 0) {
        return ACTION_HEALTHY;
    }
    if (strcmp(name, "attention") == 0) {
        return ACTION_ATTENTION;
    }
    if (strcmp(name, "critical") == 0) {
        return ACTION_CRITICAL;
    }
    if (strcmp(name, "cached") == 0) {
        return ACTION_CACHED;
    }
    if (strcmp(name, "offline") == 0) {
        return ACTION_OFFLINE;
    }
    if (strcmp(name, "five-hour") == 0) {
        return ACTION_FIVE_HOUR;
    }
    if (strcmp(name, "model-low") == 0) {
        return ACTION_MODEL_LOW;
    }
    if (strcmp(name, "battery-low") == 0) {
        return ACTION_BATTERY_LOW;
    }
    if (strcmp(name, "no-secondary") == 0) {
        return ACTION_NO_SECONDARY;
    }
    if (strcmp(name, "five-hour-zero") == 0) {
        return ACTION_FIVE_HOUR_ZERO;
    }
    if (strcmp(name, "weekly-zero") == 0) {
        return ACTION_WEEKLY_ZERO;
    }
    if (strcmp(name, "syncing") == 0) {
        return ACTION_SYNCING;
    }
    if (strcmp(name, "finding") == 0) {
        return ACTION_FINDING;
    }
    if (strcmp(name, "pairing") == 0) {
        return ACTION_PAIRING;
    }
    if (strcmp(name, "setup") == 0) {
        return ACTION_SETUP;
    }
    if (strcmp(name, "primary-expired") == 0) return ACTION_PRIMARY_EXPIRED;
    if (strcmp(name, "extra-expired") == 0) return ACTION_EXTRA_EXPIRED;
    if (strcmp(name, "long-labels") == 0) return ACTION_LONG_LABELS;
    if (strcmp(name, "parallel") == 0) return ACTION_PARALLEL;
    if (strcmp(name, "parallel-edge") == 0) return ACTION_PARALLEL_EDGE;
    if (strcmp(name, "claude") == 0) return ACTION_CLAUDE_ONLY;
    return ACTION_NONE;
}

static bool page_from_name(const char *name, uint8_t *page)
{
    if (!name || !page) {
        return false;
    }
    const char *github[] = {"github-pr", "github-reviews", "github-issues"};
    const char *keys = METER_WIDGET_KEYS;
    if (!strncmp(name, "widget-", 7) && name[7] && !name[8] && strchr(keys, name[7])) {
        *page = 110 + (strchr(keys, name[7]) - keys);
        return true;
    }
    for (unsigned i = 0; i < 3; ++i) {
        if (!strcmp(name, github[i])) { *page = 100 + i; return true; }
    }
    if (strcmp(name, "overview") == 0) {
        *page = 0;
        return true;
    }
    if (strcmp(name, "details") == 0) {
        *page = 1;
        return true;
    }
    static const char *const sections[] = {"settings", "wifi", "account", "display", "update", "system", "reset",
#if CONFIG_METER_WIFI_STANDALONE
                                          "wifi-phone",
#endif
#if CONFIG_METER_PHONE_SETTINGS
                                          "phone",
#endif
                                          "widgets",
    };
    for (uint8_t i = 0; i < sizeof(sections) / sizeof(sections[0]); ++i) {
        if (strcmp(name, sections[i]) == 0) {
            *page = i + 2;
            return true;
        }
    }
    return false;
}

static bool save_screenshot(lv_display_t *display, const char *path)
{
    SDL_Window *window = lv_sdl_window_get_window(display);
    SDL_Renderer *renderer = window ? SDL_GetRenderer(window) : NULL;
    if (!renderer) {
        fprintf(stderr, "Could not access SDL renderer: %s\n", SDL_GetError());
        return false;
    }

    SDL_Surface *surface = SDL_CreateRGBSurfaceWithFormat(
        0, SIMULATOR_WIDTH, SIMULATOR_HEIGHT, 32, SDL_PIXELFORMAT_ARGB8888);
    if (!surface) {
        fprintf(stderr, "Could not allocate screenshot surface: %s\n", SDL_GetError());
        return false;
    }

    bool success = SDL_RenderReadPixels(
                       renderer, NULL, SDL_PIXELFORMAT_ARGB8888,
                       surface->pixels, surface->pitch) == 0 &&
                   SDL_SaveBMP(surface, path) == 0;
    if (!success) {
        fprintf(stderr, "Could not save screenshot: %s\n", SDL_GetError());
    }
    SDL_FreeSurface(surface);
    return success;
}

static void render_fixture(simulator_state_t *state)
{
#if CONFIG_METER_WIFI_STANDALONE
    state->usage.valid = false;
    state->usage.account_count = 0;
    state->usage.link_state = METER_LINK_OFFLINE;
#endif
#if CONFIG_METER_OTA_ENABLED
    if (SDL_TICKS_PASSED(SDL_GetTicks(), ota_fixture_deadline)) {
        if (ota_fixture == OTA_CHECKING) ota_fixture = OTA_OFFERED;
        else if (ota_fixture == OTA_INSTALLING) ota_fixture = OTA_FAILED;
    }
#endif
    meter_ui_render(&state->usage, &state->battery);
}

static simulator_state_t *active_fixture;
static bool step_fixture_account(int direction)
{
    meter_account_selection_t selection = {0};
    return meter_account_selection_step(&selection, &active_fixture->usage, direction);
}

int main(int argc, char **argv)
{
    const char *scenario_name = "healthy";
    const char *page_name = "overview";
    const char *screenshot_path = NULL;
    bool protocol_fixture = false;
    bool settings_fixture = false;
    const char *account_id = "";
    FILE *interaction_script = NULL;
    unsigned interaction_at = 0;
    char interaction_op[16], interaction_arg[512];
    int interaction_x = 0, interaction_y = 0;
    for (int index = 1; index < argc; ++index) {
        if (strcmp(argv[index], "--scenario") == 0 && index + 1 < argc) {
            scenario_name = argv[++index];
        } else if (strcmp(argv[index], "--page") == 0 && index + 1 < argc) {
            page_name = argv[++index];
        } else if (strcmp(argv[index], "--screenshot") == 0 && index + 1 < argc) {
            screenshot_path = argv[++index];
        } else if (strcmp(argv[index], "--device-stdin") == 0) {
            protocol_fixture = true;
        } else if (strcmp(argv[index], "--account") == 0 && index + 1 < argc) {
            account_id = argv[++index];
        } else if (strcmp(argv[index], "--settings-stdin") == 0) {
            settings_fixture = true;
        } else if (strcmp(argv[index], "--interaction-script") == 0 && index + 1 < argc) {
            interaction_script = fopen(argv[++index], "r");
            if (!interaction_script) return EXIT_FAILURE;
        } else if (strcmp(argv[index], "--reset-fails") == 0) {
            s_reset_fails = true;
        } else {
            fprintf(stderr, "Unknown or incomplete argument: %s\n", argv[index]);
            return EXIT_FAILURE;
        }
    }

    simulator_action_t initial_action = action_from_name(scenario_name);
    if (initial_action == ACTION_NONE) {
        fprintf(stderr, "Unknown scenario: %s\n", scenario_name);
        return EXIT_FAILURE;
    }
    uint8_t initial_page;
    if (!page_from_name(page_name, &initial_page)) {
        fprintf(stderr, "Unknown page: %s\n", page_name);
        return EXIT_FAILURE;
    }

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) != 0) {
        fprintf(stderr, "Could not initialize SDL: %s\n", SDL_GetError());
        return EXIT_FAILURE;
    }
    lv_init();
    lv_display_t *display = lv_sdl_window_create(SIMULATOR_WIDTH, SIMULATOR_HEIGHT);
    if (!display) {
        fprintf(stderr, "Could not create LVGL SDL display\n");
        SDL_Quit();
        return EXIT_FAILURE;
    }
    SDL_Window *simulator_window = lv_sdl_window_get_window(display);
    if (simulator_window) {
        SDL_ShowWindow(simulator_window);
        SDL_RaiseWindow(simulator_window);
    }
    lv_sdl_window_set_title(display, "Codex Meter UI Simulator");
    lv_indev_t *mouse = lv_sdl_mouse_create();
    if (mouse) {
        lv_indev_set_display(mouse, display);
    }

    meter_ui_configure_reset(simulate_factory_reset, NULL);
    meter_ui_create(display);
    simulator_state_t state = healthy_state();
    active_fixture = &state;
    meter_ui_set_account_step(step_fixture_account);
    apply_action(initial_action, &state);
    if (protocol_fixture) {
        char json[4096];
        if (!fgets(json, sizeof(json), stdin) || !meter_usage_payload_parse(json, &state.usage)) return EXIT_FAILURE;
        meter_account_selection_t selection = {0};
        snprintf(selection.selected_id, sizeof(selection.selected_id), "%s", account_id);
        meter_link_state_t link = state.usage.link_state;
        meter_account_selection_reconcile(&selection, &state.usage);
        meter_account_selection_apply_transport_link(&state.usage, link);
        if (account_id[0] && strcmp(account_id, selection.selected_id)) return EXIT_FAILURE;
        state.usage.source = METER_SOURCE_WIFI;
    }
    render_fixture(&state);
#if CONFIG_METER_WIFI_STANDALONE
    phone_fixture_screenshot = screenshot_path != NULL;
#endif
    meter_ui_simulator_set_page(initial_page);
    lv_refr_now(display);
    if (settings_fixture) {
        char action[800], report[200];
        while (fgets(action, sizeof(action), stdin)) {
            action[strcspn(action, "\r\n")] = 0;
            if (!strncmp(action, "widgets-in ", 11)) {
                puts(meter_widgets_receive(action + 11) ? "accepted" : "invalid");
                fflush(stdout);
                continue;
            }
            if (!strncmp(action, "github-in ", 10)) {
                meter_github_t view;
                uint32_t seq;
                if (!meter_github_parse(action + 10, &seq, &view)) puts("invalid");
                else {
                    meter_github_receive(seq, &view);
                    const meter_github_t *g = meter_github_view();
                    printf("%s:%s:%s:%s:%s\n", g->state, g->login, g->item[0].count, g->item[1].count, g->item[2].count);
                }
                fflush(stdout);
                continue;
            }
            if (!strcmp(action, "github-out")) {
                meter_github_request(report, sizeof(report));
                puts(report);
                fflush(stdout);
                continue;
            }
            bool ok = !strcmp(action, "read") || meter_ui_remote_action(action);
            if (ok && (!strcmp(action, "next") || !strcmp(action, "previous"))) render_fixture(&state);
            meter_ui_remote_state(report, sizeof(report), "-", ok);
            puts(report);
            fflush(stdout);
        }
        SDL_Quit();
        return EXIT_SUCCESS;
    }
    SDL_AddEventWatch(event_watch, NULL);

    puts("Codex Meter UI Simulator (firmware UI)");
    puts("1 Healthy  2 Attention  3 Critical  4 Offline");
    puts("5 Five-hour primary  6 Model-low  7 Battery-low  8 No-model-limit");
    puts("9 Five-hour-zero  0 Weekly-zero");
    puts("S Cached  C Charging  Y Syncing  F Finding  P Pairing");
    puts("Tap the quota page or use Left/Right to change pages.");

    uint32_t screenshot_deadline = screenshot_path
                                       ? SDL_GetTicks() + SCREENSHOT_SETTLE_MS
                                       : 0;
    uint32_t next_render_ms = SDL_GetTicks() + 1000;
    bool interaction_pending = interaction_script && fscanf(interaction_script, "%u %15s %511s", &interaction_at, interaction_op, interaction_arg) == 3;
    const uint32_t interaction_start = SDL_GetTicks();
    while (true) {
        if (interaction_pending && SDL_GetTicks() - interaction_start >= interaction_at) {
            if (!strcmp(interaction_op, "down") || !strcmp(interaction_op, "move") || !strcmp(interaction_op, "up")) {
                if (sscanf(interaction_arg, "%d,%d", &interaction_x, &interaction_y) != 2) return EXIT_FAILURE;
                SDL_Event motion = {.type = SDL_MOUSEMOTION};
                motion.motion.windowID = SDL_GetWindowID(simulator_window);
                motion.motion.x = interaction_x;
                motion.motion.y = interaction_y;
                lv_sdl_mouse_handler(&motion);
                if (strcmp(interaction_op, "move")) {
                    SDL_Event button = {.type = !strcmp(interaction_op, "down") ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP};
                    button.button.windowID = motion.motion.windowID;
                    button.button.button = SDL_BUTTON_LEFT;
                    button.button.x = interaction_x;
                    button.button.y = interaction_y;
                    lv_sdl_mouse_handler(&button);
                }
            } else if (!strcmp(interaction_op, "shot")) {
                lv_refr_now(display);
                if (!save_screenshot(display, interaction_arg)) return EXIT_FAILURE;
            } else if (!strcmp(interaction_op, "key18")) {
                meter_ui_key_release(!strcmp(interaction_arg, "hold"), interaction_at);
                render_fixture(&state);
            } else if (!strcmp(interaction_op, "rotate-key")) {
                meter_ui_key_rotation((unsigned)atoi(interaction_arg));
#if CONFIG_METER_OTA_ENABLED
            } else if (!strcmp(interaction_op, "ota")) {
                const bool active = ota_fixture == OTA_INSTALLING;
                if (!ota_preview(interaction_arg)) return EXIT_FAILURE;
                if (!active && ota_fixture == OTA_INSTALLING) meter_ui_simulator_set_page(6);
                if (ota_success) meter_ui_simulator_set_page(0);
                render_fixture(&state);
#endif
            } else if (!strcmp(interaction_op, "connection")) {
                if (strcmp(interaction_arg, "up") && strcmp(interaction_arg, "down")) return EXIT_FAILURE;
                meter_ui_connection(!strcmp(interaction_arg, "up"));
            } else if (!strcmp(interaction_op, "automation")) {
                char automation[48];
                meter_ui_automation_state(automation, sizeof(automation));
                printf("Automation: %s %c %d %s\n", interaction_arg, meter_widget_active(),
                       simulator_brightness, automation);
            } else if (!strcmp(interaction_op, "remote")) {
                printf("Remote fixture: %s %d\n", interaction_arg, meter_ui_remote_action(interaction_arg));
            } else if (!strcmp(interaction_op, "page")) {
                meter_ui_simulator_set_page((uint8_t)atoi(interaction_arg));
            } else if (!strcmp(interaction_op, "end")) {
                fclose(interaction_script);
                SDL_Quit();
                return EXIT_SUCCESS;
            } else return EXIT_FAILURE;
            interaction_pending = fscanf(interaction_script, "%u %15s %511s", &interaction_at, interaction_op, interaction_arg) == 3;
        }
        meter_ui_key_tick(SDL_GetTicks() - interaction_start);
        uint32_t delay_ms = lv_timer_handler();
        simulator_action_t action = s_pending_action;
        if (action != ACTION_NONE) {
            s_pending_action = ACTION_NONE;
            apply_action(action, &state);
            if (action != ACTION_PAGE_OVERVIEW && action != ACTION_PAGE_DETAILS) {
                render_fixture(&state);
            }
            next_render_ms = SDL_GetTicks() + 1000;
        } else if (SDL_TICKS_PASSED(SDL_GetTicks(), next_render_ms)) {
            /* Keep countdown and link freshness in step with the firmware timer. */
            render_fixture(&state);
            next_render_ms = SDL_GetTicks() + 1000;
        }

        if (screenshot_path && SDL_TICKS_PASSED(SDL_GetTicks(), screenshot_deadline) &&
            (lv_anim_count_running() == 0 ||
             SDL_TICKS_PASSED(SDL_GetTicks(), screenshot_deadline + SCREENSHOT_ANIMATION_LIMIT_MS))) {
            lv_refr_now(display);
            return save_screenshot(display, screenshot_path)
                       ? EXIT_SUCCESS
                       : EXIT_FAILURE;
        }
        SDL_Delay(delay_ms > 0 && delay_ms < 16 ? delay_ms : 5);
    }
}
