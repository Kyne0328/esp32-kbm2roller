#include "bridge_profile.h"
#include "sdkconfig.h"
#if CONFIG_APP_USB_PROXY
#include "usb_pad.h"
#endif

#include <string.h>
#include <stddef.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "nvs.h"
#include "sdkconfig.h"

#define KEY_E     0x08
#define KEY_F     0x09
#define KEY_Q     0x14
#define KEY_R     0x15
#define KEY_ESC   0x29
#define KEY_TAB   0x2B
#define KEY_SPACE 0x2C

#define MOD_LCTRL  0x01
#define MOD_LSHIFT 0x02

static const char *TAG = "profile";
static const char *NVS_NS = "bridge_cfg";
static const char *NVS_PROFILES = "profiles_v8";
static const char *NVS_ACTIONS = "action_keys_2";
static const char *NVS_ACTIONS_V1 = "action_keys_1";
static const char *NVS_ACTION_EXTRA_TIMING = "action_ext_1";
static const char *NVS_ACTION_LOADER = "action_load_1";
static const char *NVS_ACTION_TIMING = "action_timing_1";
static const char *NVS_NATIVE_SCALE = "native_axes_1";
static const char *NVS_PROFILES_V7 = "profiles_v7";
static const char *NVS_PROFILES_V6 = "profiles_v6";
static const char *NVS_PROFILES_V5 = "profiles_v5";
static const char *NVS_PROFILES_V4 = "profiles_v4";
static const char *NVS_PROFILES_V3 = "profiles_v3";

typedef struct {
    uint32_t version;
    bridge_profile_t profiles[BRIDGE_PROFILE_COUNT];
} profile_store_t;

/* Exact persisted v3 layout, before the motion fields were appended. */
typedef struct {
    char name[12];
    bool wasd_smoothing;
    uint16_t wasd_attack_ms;
    uint16_t wasd_release_ms;
    uint8_t walk_percent;
    uint16_t mouse_scale_div;
    uint16_t mouse_smoothing_ms;
    uint8_t mouse_curve_strength;
    uint8_t ads_percent;
    uint16_t ads_blend_ms;
    uint8_t wheel_up_button;
    uint8_t wheel_down_button;
    uint16_t wheel_pulse_ms;
    bridge_binding_t bindings[BRIDGE_BINDING_COUNT];
} bridge_profile_v3_t;

typedef struct {
    uint32_t version;
    bridge_profile_v3_t profiles[BRIDGE_PROFILE_COUNT];
} profile_store_v3_t;

/* Exact persisted v4 layout, before the motion-variation fields were appended. */
typedef struct {
    char name[12];
    bool wasd_smoothing;
    uint16_t wasd_attack_ms;
    uint16_t wasd_release_ms;
    uint8_t walk_percent;
    uint16_t mouse_scale_div;
    uint16_t mouse_smoothing_ms;
    uint8_t mouse_curve_strength;
    uint8_t ads_percent;
    uint16_t ads_blend_ms;
    uint8_t wheel_up_button;
    uint8_t wheel_down_button;
    uint16_t wheel_pulse_ms;
    bridge_binding_t bindings[BRIDGE_BINDING_COUNT];
    uint8_t wasd_model;
    uint16_t wasd_turn_ms;
    uint8_t wasd_ease_percent;
    uint16_t wasd_rotation_dps;
    uint16_t wasd_spring_response_ms;
    uint16_t wasd_radial_speed_x100;
} bridge_profile_v4_t;

typedef struct {
    uint32_t version;
    bridge_profile_v4_t profiles[BRIDGE_PROFILE_COUNT];
} profile_store_v4_t;

/* Exact persisted v5 layout, before radial variation fields were appended. */
typedef struct {
    char name[12];
    bool wasd_smoothing;
    uint16_t wasd_attack_ms;
    uint16_t wasd_release_ms;
    uint8_t walk_percent;
    uint16_t mouse_scale_div;
    uint16_t mouse_smoothing_ms;
    uint8_t mouse_curve_strength;
    uint8_t ads_percent;
    uint16_t ads_blend_ms;
    uint8_t wheel_up_button;
    uint8_t wheel_down_button;
    uint16_t wheel_pulse_ms;
    bridge_binding_t bindings[BRIDGE_BINDING_COUNT];
    uint8_t wasd_model;
    uint16_t wasd_turn_ms;
    uint8_t wasd_ease_percent;
    uint16_t wasd_rotation_dps;
    uint16_t wasd_spring_response_ms;
    uint16_t wasd_radial_speed_x100;
    uint16_t wasd_opening_variation_x100;
    uint16_t wasd_settle_ms;
    uint16_t wasd_held_drift_x100;
    uint16_t wasd_variation_pace_ms;
} bridge_profile_v5_t;

typedef struct {
    uint32_t version;
    bridge_profile_v5_t profiles[BRIDGE_PROFILE_COUNT];
} profile_store_v5_t;

_Static_assert(offsetof(bridge_profile_t, wasd_model) >= sizeof(bridge_profile_v3_t),
               "v3 profile size must fit in current profile layout");
_Static_assert(offsetof(bridge_profile_t, wasd_opening_variation_x100) >=
                   sizeof(bridge_profile_v4_t),
               "v4 profile size must fit before variation fields");
_Static_assert(offsetof(bridge_profile_t, wasd_normal_min_percent) >=
                   sizeof(bridge_profile_v5_t),
               "v5 profile size must fit before radial variation fields");

static profile_store_t s_store;
typedef struct {
    uint8_t version;
    bridge_action_bindings_t profiles[BRIDGE_PROFILE_COUNT];
} action_store_t;
static action_store_t s_actions;
/* Exact older 5-action NVS record, retained for lossless user-binding migration. */
typedef struct {
    uint8_t version;
    struct { uint8_t enabled; uint8_t bindings[5]; } profiles[BRIDGE_PROFILE_COUNT];
} action_store_v1_t;
typedef struct {
    uint8_t version;
    bridge_action_extra_timing_t profiles[BRIDGE_PROFILE_COUNT];
} action_extra_timing_store_t;
static action_extra_timing_store_t s_extra_timings;
typedef struct {
    uint8_t version;
    native_action_loader_t profiles[BRIDGE_PROFILE_COUNT];
} action_loader_store_t;
static action_loader_store_t s_action_loader;
typedef struct {
    uint8_t version;
    bridge_action_timing_t profiles[BRIDGE_PROFILE_COUNT];
} action_timing_store_t;
static action_timing_store_t s_action_timings;
typedef struct {
    uint8_t version;
    bridge_native_scale_t profiles[BRIDGE_PROFILE_COUNT];
} native_scale_store_t;
static native_scale_store_t s_native_scales;
static uint8_t s_active;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;



#if CONFIG_APP_USB_PROXY
static bool s_native_proxy_enabled;
bool bridge_profile_native_proxy_enabled(void)
{
    taskENTER_CRITICAL(&s_mux);
    const bool enabled = s_native_proxy_enabled;
    taskEXIT_CRITICAL(&s_mux);
    return enabled;
}
void bridge_profile_set_native_proxy_enabled(bool enabled)
{
    taskENTER_CRITICAL(&s_mux);
    s_native_proxy_enabled = enabled;
    taskEXIT_CRITICAL(&s_mux);
}
#else
bool bridge_profile_native_proxy_enabled(void) { return false; }
void bridge_profile_set_native_proxy_enabled(bool enabled) { (void)enabled; }
#endif

static bool native_scale_valid(const bridge_native_scale_t *v)
{
    return v && v->x_percent >= 25 && v->x_percent <= 400 &&
           v->y_percent >= 25 && v->y_percent <= 400;
}
esp_err_t bridge_native_scale_get(uint8_t index, bridge_native_scale_t *out)
{
    if (index >= BRIDGE_PROFILE_COUNT || !out) return ESP_ERR_INVALID_ARG;
    taskENTER_CRITICAL(&s_mux);
    *out = s_native_scales.profiles[index];
    taskEXIT_CRITICAL(&s_mux);
    return ESP_OK;
}
esp_err_t bridge_native_scale_get_active(bridge_native_scale_t *out)
{
    if (!out) return ESP_ERR_INVALID_ARG;
    taskENTER_CRITICAL(&s_mux);
    *out = s_native_scales.profiles[s_active];
    taskEXIT_CRITICAL(&s_mux);
    return ESP_OK;
}
esp_err_t bridge_native_scale_set(uint8_t index, const bridge_native_scale_t *v)
{
    if (index >= BRIDGE_PROFILE_COUNT || !native_scale_valid(v))
        return ESP_ERR_INVALID_ARG;
    taskENTER_CRITICAL(&s_mux);
    s_native_scales.profiles[index] = *v;
    taskEXIT_CRITICAL(&s_mux);
    return ESP_OK;
}

static bridge_action_bindings_t action_defaults(void)
{
    return (bridge_action_bindings_t){
        .enabled = 1,
        .bindings = {0x81, 0x80, 0x1D, 0x06, 0x1B, 0x14, 0x17, 0x19, 0x05, 0x08, 0x11, 0x09, 0x0A}
        /* Tap=Mouse5, Neo=Mouse4, Bunny=Z, Super=C, Mantle=X,
         * AD=Q, WS=T, Yuki=V, RAF=B, Loot=E, Inspect=N, Finisher=F, Armour=G */
    };
}
static bool action_binding_valid(uint8_t key)
{
    if (key == 0 || key == 0x80 || key == 0x81) return true;
    /* Skip WASD, Space and Escape: reserved for physical motion and cancel. */
    if (key == 0x04 || key == 0x07 || key == 0x16 ||
        key == 0x1A || key == 0x29 || key == 0x2C) return false;
    return key >= 0x04 && key <= 0x52;
}
static bool action_map_valid(const bridge_action_bindings_t *map)
{
    if (!map || map->enabled > 1) return false;
    for (unsigned i = 0; i < BRIDGE_ACTION_COUNT; ++i) {
        if (!action_binding_valid(map->bindings[i])) return false;
        if (!map->bindings[i]) continue;
        for (unsigned j = 0; j < i; ++j)
            if (map->bindings[i] == map->bindings[j]) return false;
    }
    return true;
}
static bool action_store_valid(const action_store_t *store)
{
    if (!store || store->version != 2) return false;
    for (unsigned i = 0; i < BRIDGE_PROFILE_COUNT; ++i)
        if (!action_map_valid(&store->profiles[i])) return false;
    return true;
}

/* Upgrade only the five persisted legacy actions. Newly introduced bindings
 * retain defaults unless a custom legacy binding conflicts with them. */
static void upgrade_legacy_action_store(action_store_t *next,
                                        const action_store_v1_t *legacy)
{
    if (!next || !legacy || legacy->version != 1) return;
    const uint8_t legacy_defaults[5] = {0x3F, 0x40, 0x41, 0x42, 0x43};
    for (unsigned i = 0; i < BRIDGE_PROFILE_COUNT; ++i) {
        bridge_action_bindings_t upgraded = action_defaults();
        upgraded.enabled = legacy->profiles[i].enabled;
        if (memcmp(legacy->profiles[i].bindings,
                   legacy_defaults, sizeof(legacy_defaults)) != 0) {
            memcpy(upgraded.bindings, legacy->profiles[i].bindings,
                   sizeof(legacy_defaults));
            for (unsigned j = 5; j < BRIDGE_ACTION_COUNT; ++j)
                for (unsigned k = 0; k < j; ++k)
                    if (upgraded.bindings[j] &&
                        upgraded.bindings[j] == upgraded.bindings[k])
                        upgraded.bindings[j] = 0;
        }
        if (action_map_valid(&upgraded)) next->profiles[i] = upgraded;
    }
}
esp_err_t bridge_action_bindings_get(uint8_t index, bridge_action_bindings_t *out)
{
    if (!out || index >= BRIDGE_PROFILE_COUNT) return ESP_ERR_INVALID_ARG;
    taskENTER_CRITICAL(&s_mux);
    *out = s_actions.profiles[index];
    taskEXIT_CRITICAL(&s_mux);
    return ESP_OK;
}
esp_err_t bridge_action_bindings_get_active(bridge_action_bindings_t *out)
{
    if (!out) return ESP_ERR_INVALID_ARG;
    taskENTER_CRITICAL(&s_mux);
    *out = s_actions.profiles[s_active];
    taskEXIT_CRITICAL(&s_mux);
    return ESP_OK;
}
esp_err_t bridge_action_bindings_set(uint8_t index, const bridge_action_bindings_t *bindings)
{
    if (index >= BRIDGE_PROFILE_COUNT || !action_map_valid(bindings))
        return ESP_ERR_INVALID_ARG;
    taskENTER_CRITICAL(&s_mux);
    s_actions.profiles[index] = *bindings;
    taskEXIT_CRITICAL(&s_mux);
    return ESP_OK;
}


static bridge_action_extra_timing_t action_extra_defaults(void)
{
    return (bridge_action_extra_timing_t){
        .bridge_step_ms = 35, .yuki_step_ms = 40, .raf_step_ms = 45,
        .loot_cadence_ms = 100, .inspect_cadence_ms = 100,
        .finisher_hold_ms = 500, .armour_step_ms = 70,
        .utility_press_ms = 20
    };
}
static bool action_extra_valid(const bridge_action_extra_timing_t *t)
{
    return t && t->bridge_step_ms >= 5 && t->bridge_step_ms <= 250 &&
           t->yuki_step_ms >= 5 && t->yuki_step_ms <= 250 &&
           t->raf_step_ms >= 5 && t->raf_step_ms <= 250 &&
           t->loot_cadence_ms >= 30 && t->loot_cadence_ms <= 500 &&
           t->inspect_cadence_ms >= 30 && t->inspect_cadence_ms <= 500 &&
           t->finisher_hold_ms >= 100 && t->finisher_hold_ms <= 1500 &&
           t->armour_step_ms >= 20 && t->armour_step_ms <= 400 &&
           t->utility_press_ms >= 2 && t->utility_press_ms <= 90 &&
           t->utility_press_ms < t->loot_cadence_ms &&
           t->utility_press_ms < t->inspect_cadence_ms;
}
static bool action_extra_store_valid(const action_extra_timing_store_t *s)
{
    if (!s || s->version != 1) return false;
    for (unsigned i = 0; i < BRIDGE_PROFILE_COUNT; ++i)
        if (!action_extra_valid(&s->profiles[i])) return false;
    return true;
}
esp_err_t bridge_action_extra_timing_get(uint8_t index, bridge_action_extra_timing_t *out)
{
    if (!out || index >= BRIDGE_PROFILE_COUNT) return ESP_ERR_INVALID_ARG;
    taskENTER_CRITICAL(&s_mux);
    *out = s_extra_timings.profiles[index];
    taskEXIT_CRITICAL(&s_mux);
    return ESP_OK;
}
esp_err_t bridge_action_extra_timing_get_active(bridge_action_extra_timing_t *out)
{
    if (!out) return ESP_ERR_INVALID_ARG;
    taskENTER_CRITICAL(&s_mux);
    *out = s_extra_timings.profiles[s_active];
    taskEXIT_CRITICAL(&s_mux);
    return ESP_OK;
}
esp_err_t bridge_action_extra_timing_set(uint8_t index, const bridge_action_extra_timing_t *t)
{
    if (index >= BRIDGE_PROFILE_COUNT || !action_extra_valid(t))
        return ESP_ERR_INVALID_ARG;
    taskENTER_CRITICAL(&s_mux);
    s_extra_timings.profiles[index] = *t;
    taskEXIT_CRITICAL(&s_mux);
    return ESP_OK;
}

static native_action_loader_t action_loader_defaults(void)
{
    return (native_action_loader_t){
        .fps_target = 140, .jump_key = 0x2c, .crouch_key = 0xe0,
        .jump_press_ms = 2, .crouch_press_ms = 2,
        .strafe_chord = 1, .strafe_directions = 8, .socd_policy = 0
    };
}
static bool action_loader_store_valid(const action_loader_store_t *store)
{
    if (!store || store->version != 1) return false;
    for (unsigned i = 0; i < BRIDGE_PROFILE_COUNT; ++i)
        if (!native_action_loader_valid(&store->profiles[i])) return false;
    return true;
}
esp_err_t bridge_action_loader_get(uint8_t index, native_action_loader_t *out)
{
    if (!out || index >= BRIDGE_PROFILE_COUNT) return ESP_ERR_INVALID_ARG;
    taskENTER_CRITICAL(&s_mux);
    *out = s_action_loader.profiles[index];
    taskEXIT_CRITICAL(&s_mux);
    return ESP_OK;
}
esp_err_t bridge_action_loader_get_active(native_action_loader_t *out)
{
    if (!out) return ESP_ERR_INVALID_ARG;
    taskENTER_CRITICAL(&s_mux);
    *out = s_action_loader.profiles[s_active];
    taskEXIT_CRITICAL(&s_mux);
    return ESP_OK;
}
esp_err_t bridge_action_loader_set(uint8_t index, const native_action_loader_t *settings)
{
    if (index >= BRIDGE_PROFILE_COUNT || !native_action_loader_valid(settings))
        return ESP_ERR_INVALID_ARG;
    taskENTER_CRITICAL(&s_mux);
    s_action_loader.profiles[index] = *settings;
    taskEXIT_CRITICAL(&s_mux);
    return ESP_OK;
}

static bridge_action_timing_t action_timing_defaults(void)
{
    bridge_action_timing_t t = {
        .tap_pulse_ms = 18, .tap_duration_ms = 240,
        .neo_step_ms = 46, .bunny_period_ms = 125, .bunny_down_ms = 24,
        .super_stagger_ms = 8, .super_hold_ms = 48,
        .mantle_jump_gap_ms = 12
    };
#if CONFIG_APP_NATIVE_MOVEMENT_ACTIONS
    t.tap_pulse_ms = CONFIG_APP_ACTION_TAP_PULSE_MS;
    t.tap_duration_ms = CONFIG_APP_ACTION_TAP_DURATION_MS;
    t.neo_step_ms = CONFIG_APP_ACTION_NEO_STEP_MS;
    t.bunny_period_ms = CONFIG_APP_ACTION_BUNNY_PERIOD_MS;
    t.bunny_down_ms = CONFIG_APP_ACTION_BUNNY_DOWN_MS;
    t.super_stagger_ms = CONFIG_APP_ACTION_SUPER_STAGGER_MS;
    t.super_hold_ms = CONFIG_APP_ACTION_SUPER_HOLD_MS;
    t.mantle_jump_gap_ms = CONFIG_APP_ACTION_MANTLE_GAP_MS;
#endif
    return t;
}
static bool action_timing_valid(const bridge_action_timing_t *t)
{
    return t &&
        t->tap_pulse_ms >= 2 && t->tap_pulse_ms <= 100 &&
        t->tap_duration_ms >= 50 && t->tap_duration_ms <= 500 &&
        t->neo_step_ms >= 5 && t->neo_step_ms <= 250 &&
        t->bunny_period_ms >= 40 && t->bunny_period_ms <= 500 &&
        t->bunny_down_ms >= 2 && t->bunny_down_ms <= 30 &&
        t->bunny_down_ms < t->bunny_period_ms &&
        t->super_stagger_ms >= 1 && t->super_stagger_ms <= 25 &&
        t->super_hold_ms >= 30 && t->super_hold_ms <= 120 &&
        t->super_hold_ms > t->super_stagger_ms &&
        t->mantle_jump_gap_ms >= 2 && t->mantle_jump_gap_ms <= 150;
}
static bool action_timing_store_valid(const action_timing_store_t *store)
{
    if (!store || store->version != 1) return false;
    for (unsigned i = 0; i < BRIDGE_PROFILE_COUNT; ++i)
        if (!action_timing_valid(&store->profiles[i])) return false;
    return true;
}
esp_err_t bridge_action_timing_get(uint8_t index, bridge_action_timing_t *out)
{
    if (!out || index >= BRIDGE_PROFILE_COUNT) return ESP_ERR_INVALID_ARG;
    taskENTER_CRITICAL(&s_mux);
    *out = s_action_timings.profiles[index];
    taskEXIT_CRITICAL(&s_mux);
    return ESP_OK;
}
esp_err_t bridge_action_timing_get_active(bridge_action_timing_t *out)
{
    if (!out) return ESP_ERR_INVALID_ARG;
    taskENTER_CRITICAL(&s_mux);
    *out = s_action_timings.profiles[s_active];
    taskEXIT_CRITICAL(&s_mux);
    return ESP_OK;
}
esp_err_t bridge_action_timing_set(uint8_t index, const bridge_action_timing_t *t)
{
    if (index >= BRIDGE_PROFILE_COUNT || !action_timing_valid(t))
        return ESP_ERR_INVALID_ARG;
    taskENTER_CRITICAL(&s_mux);
    s_action_timings.profiles[index] = *t;
    taskEXIT_CRITICAL(&s_mux);
    return ESP_OK;
}

#define BIND(kind_, code_, btn_) { .kind=(kind_), .code=(code_), .target_button=(btn_) }

static bridge_profile_t make_profile(const char *name, bool wasd_smoothing,
                                     uint16_t attack_ms, uint16_t release_ms,
                                     uint8_t walk_percent, uint16_t mouse_scale_div,
                                     uint16_t mouse_smoothing_ms, uint8_t curve,
                                     uint8_t ads_percent)
{
    bridge_profile_t p = {
        .wasd_smoothing = wasd_smoothing,
        .wasd_attack_ms = attack_ms,
        .wasd_release_ms = release_ms,
        .walk_percent = walk_percent,
        .mouse_scale_div = mouse_scale_div,
        .mouse_smoothing_ms = mouse_smoothing_ms,
        .mouse_curve_strength = curve,
        .ads_percent = ads_percent,
        .ads_blend_ms = CONFIG_APP_MOUSE_ADS_BLEND_MS,
        .wheel_up_button = CONFIG_APP_WHEEL_UP_BUTTON,
        .wheel_down_button = CONFIG_APP_WHEEL_DOWN_BUTTON,
        .wheel_pulse_ms = CONFIG_APP_WHEEL_PULSE_MS,
        .wasd_model = wasd_smoothing ? 1 : 0,
        /* Timed-arc settings remain for backward compatibility and live A/B tests.
         * Smoothed defaults use the stateful spring/rate-limited model. */
        .wasd_turn_ms = 90,
        .wasd_ease_percent = 100,
        .wasd_rotation_dps = 540,
        .wasd_spring_response_ms = 90,
        .wasd_radial_speed_x100 = 1200,
        .wasd_opening_variation_x100 = CONFIG_APP_WASD_OPENING_VARIATION_X100,
        .wasd_settle_ms = CONFIG_APP_WASD_SETTLE_MS,
        .wasd_held_drift_x100 = CONFIG_APP_WASD_HELD_DRIFT_X100,
        .wasd_variation_pace_ms = CONFIG_APP_WASD_VARIATION_PACE_MS,
        .wasd_normal_min_percent = CONFIG_APP_WASD_NORMAL_MIN_PERCENT,
        .wasd_normal_max_percent = CONFIG_APP_WASD_NORMAL_MAX_PERCENT,
        .wasd_walk_min_percent = CONFIG_APP_WASD_WALK_MIN_PERCENT,
        .wasd_walk_max_percent = CONFIG_APP_WASD_WALK_MAX_PERCENT,
        .wasd_held_radius_drift_x100 = CONFIG_APP_WASD_HELD_RADIUS_DRIFT_X100,
        .wasd_radius_variation_pace_ms = CONFIG_APP_WASD_RADIUS_VARIATION_PACE_MS,
        .bindings = {
            BIND(BRIDGE_BIND_MOUSE_BUTTON, 0x01, CONFIG_APP_BIND_MOUSE1_BUTTON),
            BIND(BRIDGE_BIND_MOUSE_BUTTON, 0x02, CONFIG_APP_BIND_MOUSE2_BUTTON),
            BIND(BRIDGE_BIND_MOUSE_BUTTON, 0x04, CONFIG_APP_BIND_MOUSE3_BUTTON),
            BIND(BRIDGE_BIND_MOUSE_BUTTON, 0x08, CONFIG_APP_BIND_MOUSE4_BUTTON),
            BIND(BRIDGE_BIND_MOUSE_BUTTON, 0x10, CONFIG_APP_BIND_MOUSE5_BUTTON),
            BIND(BRIDGE_BIND_KEY, KEY_SPACE, CONFIG_APP_BIND_SPACE_BUTTON),
            BIND(BRIDGE_BIND_MODIFIER, MOD_LSHIFT, CONFIG_APP_BIND_LSHIFT_BUTTON),
            BIND(BRIDGE_BIND_MODIFIER, MOD_LCTRL, CONFIG_APP_BIND_LCTRL_BUTTON),
            BIND(BRIDGE_BIND_KEY, KEY_E, CONFIG_APP_BIND_E_BUTTON),
            BIND(BRIDGE_BIND_KEY, KEY_Q, CONFIG_APP_BIND_Q_BUTTON),
            BIND(BRIDGE_BIND_KEY, KEY_R, CONFIG_APP_BIND_R_BUTTON),
            BIND(BRIDGE_BIND_KEY, KEY_F, CONFIG_APP_BIND_F_BUTTON),
            BIND(BRIDGE_BIND_KEY, KEY_TAB, CONFIG_APP_BIND_TAB_BUTTON),
            BIND(BRIDGE_BIND_KEY, KEY_ESC, CONFIG_APP_BIND_ESC_BUTTON),
        },
    };
    strncpy(p.name, name, sizeof(p.name) - 1);
    p.name[sizeof(p.name) - 1] = '\0';
    return p;
}

static bridge_profile_t make_default_profile(uint8_t index)
{
    switch (index) {
    case 0:
        return make_profile("Raw", false, 0, 0,
                            CONFIG_APP_WASD_WALK_PERCENT,
                            CONFIG_APP_MOUSE_SCALE_DIV,
                            0, 0, 100);
    case 2:
        return make_profile("Precision", true,
                            CONFIG_APP_WASD_ATTACK_MS + 5,
                            CONFIG_APP_WASD_RELEASE_MS,
                            CONFIG_APP_WASD_WALK_PERCENT > 5
                                ? CONFIG_APP_WASD_WALK_PERCENT - 5
                                : CONFIG_APP_WASD_WALK_PERCENT,
                            CONFIG_APP_MOUSE_SCALE_DIV,
                            CONFIG_APP_MOUSE_SMOOTHING_MS + 30,
                            CONFIG_APP_MOUSE_CURVE_STRENGTH < 75
                                ? CONFIG_APP_MOUSE_CURVE_STRENGTH + 25
                                : 100,
                            CONFIG_APP_MOUSE_ADS_PERCENT > 10
                                ? CONFIG_APP_MOUSE_ADS_PERCENT - 10
                                : CONFIG_APP_MOUSE_ADS_PERCENT);
    case 1:
    default:
        return make_profile("FPS", true,
                            CONFIG_APP_WASD_ATTACK_MS,
                            CONFIG_APP_WASD_RELEASE_MS,
                            CONFIG_APP_WASD_WALK_PERCENT,
                            CONFIG_APP_MOUSE_SCALE_DIV,
                            CONFIG_APP_MOUSE_SMOOTHING_MS,
                            CONFIG_APP_MOUSE_CURVE_STRENGTH,
                            CONFIG_APP_MOUSE_ADS_PERCENT);
    }
}

static void load_defaults(void)
{
    profile_store_t defaults = {
        .version = BRIDGE_PROFILE_VERSION,
    };
    for (uint8_t i = 0; i < BRIDGE_PROFILE_COUNT; i++) {
        defaults.profiles[i] = make_default_profile(i);
    }

    taskENTER_CRITICAL(&s_mux);
    s_store = defaults;
    s_actions.version = 2;
    s_action_timings.version = 1;
    s_extra_timings.version = 1;
    s_action_loader.version = 1;
    s_native_scales.version = 1;
    for (uint8_t i = 0; i < BRIDGE_PROFILE_COUNT; ++i) {
        s_native_scales.profiles[i] = (bridge_native_scale_t){100, 100};
        s_actions.profiles[i] = action_defaults();
        s_action_timings.profiles[i] = action_timing_defaults();
        s_extra_timings.profiles[i] = action_extra_defaults();
        s_action_loader.profiles[i] = action_loader_defaults();
    }
    s_active = 1;
    taskEXIT_CRITICAL(&s_mux);
}

static void migrate_v7_stateful_defaults(bridge_profile_t *p)
{
    if (!p || !p->wasd_smoothing) {
        return;
    }

    /* Upgrade only the exact old compiled defaults. A user who changed any of
     * the steering parameters keeps the explicit timed-arc choice. */
    if (p->wasd_model == 0 &&
        p->wasd_turn_ms == 90 &&
        p->wasd_ease_percent == 100 &&
        p->wasd_rotation_dps == 540 &&
        p->wasd_spring_response_ms == 90 &&
        p->wasd_radial_speed_x100 == 600) {
        p->wasd_model = 1;
        p->wasd_radial_speed_x100 = 1200;
    }

    /* Timer-driven held variation is no longer part of the default live model.
     * Keep non-default values because they may be intentional experiments. */
    if (p->wasd_held_drift_x100 == 80 && p->wasd_variation_pace_ms == 750) {
        p->wasd_held_drift_x100 = 0;
    }
    if (p->wasd_held_radius_drift_x100 == 200 &&
        p->wasd_radius_variation_pace_ms == 650) {
        p->wasd_held_radius_drift_x100 = 0;
    }
}

static void migrate_v6_measured_defaults(bridge_profile_t *p, uint8_t index)
{
    if (!p || !p->wasd_smoothing) {
        return;
    }

    const uint16_t old_attack_ms = index == 2 ? 25 : 20;
    if (p->wasd_attack_ms == old_attack_ms) {
        p->wasd_attack_ms = index == 2 ? 115 : 110;
    }
    if (p->wasd_opening_variation_x100 == 900) {
        p->wasd_opening_variation_x100 = 650;
    }
    if (p->wasd_settle_ms == 900) {
        p->wasd_settle_ms = 200;
    }
    if (p->wasd_normal_min_percent == 60 &&
        p->wasd_normal_max_percent == 100) {
        p->wasd_normal_min_percent = 100;
        p->wasd_normal_max_percent = 100;
    }
    if (p->wasd_walk_min_percent == 20 &&
        p->wasd_walk_max_percent == 45) {
        p->wasd_walk_min_percent = 20;
        p->wasd_walk_max_percent = 80;
    }
    if (p->wasd_held_radius_drift_x100 == 150) {
        p->wasd_held_radius_drift_x100 = 200;
    }
}

static bool profile_valid(const bridge_profile_t *p)
{
    if (!p ||
        p->wasd_attack_ms > 250 ||
        p->wasd_release_ms > 250 ||
        p->walk_percent < 1 || p->walk_percent > 100 ||
        p->mouse_scale_div < 1 || p->mouse_scale_div > 512 ||
        p->mouse_smoothing_ms > 500 ||
        p->mouse_curve_strength > 100 ||
        p->ads_percent < 1 || p->ads_percent > 100 ||
        p->ads_blend_ms > 250 ||
        p->wheel_up_button > 12 ||
        p->wheel_down_button > 12 ||
        p->wheel_pulse_ms < 1 || p->wheel_pulse_ms > 250 ||
        p->wasd_model > 1 ||
        p->wasd_turn_ms > 320 ||
        p->wasd_ease_percent > 100 ||
        p->wasd_rotation_dps < 90 || p->wasd_rotation_dps > 1440 ||
        p->wasd_spring_response_ms < 15 || p->wasd_spring_response_ms > 240 ||
        p->wasd_radial_speed_x100 < 100 || p->wasd_radial_speed_x100 > 1200 ||
        p->wasd_opening_variation_x100 > 1600 ||
        p->wasd_settle_ms < 200 || p->wasd_settle_ms > 2000 ||
        p->wasd_held_drift_x100 > 250 ||
        p->wasd_variation_pace_ms < 200 || p->wasd_variation_pace_ms > 1500 ||
        p->wasd_normal_min_percent < 1 || p->wasd_normal_min_percent > 100 ||
        p->wasd_normal_max_percent < p->wasd_normal_min_percent ||
        p->wasd_normal_max_percent > 100 ||
        p->wasd_walk_min_percent < 1 || p->wasd_walk_min_percent > 100 ||
        p->wasd_walk_max_percent < p->wasd_walk_min_percent ||
        p->wasd_walk_max_percent > 100 ||
        (p->wasd_smoothing &&
         (p->walk_percent < p->wasd_walk_min_percent ||
          p->walk_percent > p->wasd_walk_max_percent)) ||
        p->wasd_held_radius_drift_x100 > 1000 ||
        p->wasd_radius_variation_pace_ms < 200 ||
        p->wasd_radius_variation_pace_ms > 1500) {
        return false;
    }

    for (uint8_t i = 0; i < BRIDGE_BINDING_COUNT; i++) {
        if (p->bindings[i].target_button > 12) {
            return false;
        }
    }
    return true;
}

static bool store_valid(const profile_store_t *store)
{
    if (!store || store->version != BRIDGE_PROFILE_VERSION) {
        return false;
    }
    for (uint8_t i = 0; i < BRIDGE_PROFILE_COUNT; i++) {
        if (!profile_valid(&store->profiles[i])) {
            return false;
        }
    }
    return true;
}

static esp_err_t save_active_index(uint8_t active)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }
    err = nvs_set_u8(h, "active", active);
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return err;
}

esp_err_t bridge_profiles_save(void)
{
    profile_store_t snapshot;
    action_store_t action_snapshot;
    action_timing_store_t timing_snapshot;
    action_extra_timing_store_t extra_snapshot;
    action_loader_store_t loader_snapshot;
    native_scale_store_t native_snapshot;
    uint8_t active;
#if CONFIG_APP_USB_PROXY
    bool proxy_enabled;
#endif

    taskENTER_CRITICAL(&s_mux);
    snapshot = s_store;
    action_snapshot = s_actions;
    timing_snapshot = s_action_timings;
    extra_snapshot = s_extra_timings;
    loader_snapshot = s_action_loader;
    native_snapshot = s_native_scales;
    active = s_active;
#if CONFIG_APP_USB_PROXY
    proxy_enabled = s_native_proxy_enabled;
#endif
    taskEXIT_CRITICAL(&s_mux);

    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) {
        return err;
    }

    err = nvs_set_blob(h, NVS_PROFILES, &snapshot, sizeof(snapshot));
    if (err == ESP_OK) {
        err = nvs_set_blob(h, NVS_ACTIONS, &action_snapshot, sizeof(action_snapshot));
        if (err == ESP_OK) err = nvs_set_blob(h, NVS_ACTION_EXTRA_TIMING,
                                              &extra_snapshot, sizeof(extra_snapshot));
    }
    if (err == ESP_OK) {
        err = nvs_set_blob(h, NVS_ACTION_TIMING, &timing_snapshot,
                           sizeof(timing_snapshot));
    }
    if (err == ESP_OK)
        err = nvs_set_blob(h, NVS_ACTION_LOADER, &loader_snapshot, sizeof(loader_snapshot));
    if (err == ESP_OK)
        err = nvs_set_blob(h, NVS_NATIVE_SCALE, &native_snapshot, sizeof(native_snapshot));
#if CONFIG_APP_USB_PROXY
    if (err == ESP_OK)
        err = nvs_set_u8(h, "native_proxy", proxy_enabled ? 1 : 0);
#endif
    if (err == ESP_OK) {
        err = nvs_set_u8(h, "active", active);
    }
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return err;
}

esp_err_t bridge_profiles_init(void)
{
    load_defaults();

    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READONLY, &h);
    if (err == ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGI(TAG, "no saved runtime profiles; using firmware defaults");
        return bridge_profiles_save();
    }
    if (err != ESP_OK) {
        return err;
    }

    action_store_t saved_actions;
    size_t action_size = sizeof(saved_actions);
    if (nvs_get_blob(h, NVS_ACTIONS, &saved_actions, &action_size) == ESP_OK &&
        action_size == sizeof(saved_actions) && action_store_valid(&saved_actions)) {
        taskENTER_CRITICAL(&s_mux);
        s_actions = saved_actions;
        taskEXIT_CRITICAL(&s_mux);
    } else {
        action_store_v1_t old_actions;
        size_t old_size = sizeof(old_actions);
        if (nvs_get_blob(h, NVS_ACTIONS_V1, &old_actions, &old_size) == ESP_OK &&
            old_size == sizeof(old_actions) && old_actions.version == 1) {
            action_store_t upgraded = s_actions;
            upgrade_legacy_action_store(&upgraded, &old_actions);
            taskENTER_CRITICAL(&s_mux);
            s_actions = upgraded;
            taskEXIT_CRITICAL(&s_mux);
        }
    }
    action_extra_timing_store_t extra_saved;
    size_t extra_size = sizeof(extra_saved);
    if (nvs_get_blob(h, NVS_ACTION_EXTRA_TIMING, &extra_saved, &extra_size) == ESP_OK &&
        extra_size == sizeof(extra_saved) && action_extra_store_valid(&extra_saved)) {
        taskENTER_CRITICAL(&s_mux);
        s_extra_timings = extra_saved;
        taskEXIT_CRITICAL(&s_mux);
    }

    action_loader_store_t saved_loader;
    size_t loader_size = sizeof(saved_loader);
    if (nvs_get_blob(h, NVS_ACTION_LOADER, &saved_loader, &loader_size) == ESP_OK &&
        loader_size == sizeof(saved_loader) && action_loader_store_valid(&saved_loader)) {
        taskENTER_CRITICAL(&s_mux);
        s_action_loader = saved_loader;
        taskEXIT_CRITICAL(&s_mux);
    }

    action_timing_store_t saved_timings;
    size_t timing_size = sizeof(saved_timings);
    if (nvs_get_blob(h, NVS_ACTION_TIMING, &saved_timings, &timing_size) == ESP_OK &&
        timing_size == sizeof(saved_timings) && action_timing_store_valid(&saved_timings)) {
        taskENTER_CRITICAL(&s_mux);
        s_action_timings = saved_timings;
        taskEXIT_CRITICAL(&s_mux);
    }

native_scale_store_t saved_native;
    size_t native_size = sizeof(saved_native);
    if (nvs_get_blob(h, NVS_NATIVE_SCALE, &saved_native, &native_size) == ESP_OK &&
        native_size == sizeof(saved_native) && saved_native.version == 1) {
        bool valid = true;
        for (unsigned i = 0; i < BRIDGE_PROFILE_COUNT; ++i)
            valid = valid && native_scale_valid(&saved_native.profiles[i]);
        if (valid) {
            taskENTER_CRITICAL(&s_mux);
            s_native_scales = saved_native;
            taskEXIT_CRITICAL(&s_mux);
        }
    }

#if CONFIG_APP_USB_PROXY
    uint8_t enabled = 0;
    if (nvs_get_u8(h, "native_proxy", &enabled) == ESP_OK && enabled <= 1) {
        bridge_profile_set_native_proxy_enabled(enabled != 0);
        usb_pad_proxy_request(enabled != 0);
    }
#endif

    profile_store_t candidate;
    size_t size = sizeof(candidate);
    const esp_err_t read_result = nvs_get_blob(h, NVS_PROFILES, &candidate, &size);
    const bool store_loaded = read_result == ESP_OK &&
                              size == sizeof(candidate) && store_valid(&candidate);
    bool migrated = false;
    if (store_loaded) {
        taskENTER_CRITICAL(&s_mux);
        s_store = candidate;
        taskEXIT_CRITICAL(&s_mux);
        ESP_LOGI(TAG, "loaded runtime profiles from NVS");
    } else if (read_result == ESP_ERR_NVS_NOT_FOUND) {
        /* v8 keeps the v7 binary layout but changes only default behavior. */
        profile_store_t legacy_v7;
        size_t v7_size = sizeof(legacy_v7);
        if (nvs_get_blob(h, NVS_PROFILES_V7, &legacy_v7, &v7_size) == ESP_OK &&
            v7_size == sizeof(legacy_v7) && legacy_v7.version == 7) {
            legacy_v7.version = BRIDGE_PROFILE_VERSION;
            for (uint8_t i = 0; i < BRIDGE_PROFILE_COUNT; ++i) {
                migrate_v7_stateful_defaults(&legacy_v7.profiles[i]);
            }
            if (store_valid(&legacy_v7)) {
                taskENTER_CRITICAL(&s_mux);
                s_store = legacy_v7;
                taskEXIT_CRITICAL(&s_mux);
                migrated = true;
                ESP_LOGI(TAG, "migrated saved v7 profiles to v8 stateful defaults");
            }
        }

        /*
         * v7 keeps the v6 binary layout but changes radial semantics and adopts
         * measured defaults. Migrate known old default values while preserving
         * user-edited values.
         */
        profile_store_t legacy_v6;
        size_t v6_size = sizeof(legacy_v6);
        if (!migrated &&
            nvs_get_blob(h, NVS_PROFILES_V6, &legacy_v6, &v6_size) == ESP_OK &&
            v6_size == sizeof(legacy_v6) && legacy_v6.version == 6) {
            legacy_v6.version = BRIDGE_PROFILE_VERSION;
            for (uint8_t i = 0; i < BRIDGE_PROFILE_COUNT; ++i) {
                migrate_v6_measured_defaults(&legacy_v6.profiles[i], i);
                migrate_v7_stateful_defaults(&legacy_v6.profiles[i]);
            }
            if (store_valid(&legacy_v6)) {
                taskENTER_CRITICAL(&s_mux);
                s_store = legacy_v6;
                taskEXIT_CRITICAL(&s_mux);
                migrated = true;
                ESP_LOGI(TAG, "migrated saved v6 profiles to v8 measured defaults");
            }
        }

        profile_store_v5_t legacy_v5;
        size_t v5_size = sizeof(legacy_v5);
        if (!migrated &&
            nvs_get_blob(h, NVS_PROFILES_V5, &legacy_v5, &v5_size) == ESP_OK &&
            v5_size == sizeof(legacy_v5) && legacy_v5.version == 5) {
            profile_store_t restored;
            taskENTER_CRITICAL(&s_mux);
            restored = s_store; /* start from valid v8 defaults */
            taskEXIT_CRITICAL(&s_mux);
            for (uint8_t i = 0; i < BRIDGE_PROFILE_COUNT; ++i) {
                memcpy(&restored.profiles[i], &legacy_v5.profiles[i],
                       sizeof(bridge_profile_v5_t));
                migrate_v7_stateful_defaults(&restored.profiles[i]);
            }
            if (store_valid(&restored)) {
                taskENTER_CRITICAL(&s_mux);
                s_store = restored;
                taskEXIT_CRITICAL(&s_mux);
                migrated = true;
                ESP_LOGI(TAG, "migrated saved v5 profiles to v8 measured defaults");
            }
        }

        profile_store_v4_t legacy_v4;
        size_t v4_size = sizeof(legacy_v4);
        if (!migrated &&
            nvs_get_blob(h, NVS_PROFILES_V4, &legacy_v4, &v4_size) == ESP_OK &&
            v4_size == sizeof(legacy_v4) && legacy_v4.version == 4) {
            profile_store_t restored;
            taskENTER_CRITICAL(&s_mux);
            restored = s_store; /* start from valid v8 defaults */
            taskEXIT_CRITICAL(&s_mux);
            for (uint8_t i = 0; i < BRIDGE_PROFILE_COUNT; ++i) {
                memcpy(&restored.profiles[i], &legacy_v4.profiles[i],
                       sizeof(bridge_profile_v4_t));
                migrate_v7_stateful_defaults(&restored.profiles[i]);
            }
            if (store_valid(&restored)) {
                taskENTER_CRITICAL(&s_mux);
                s_store = restored;
                taskEXIT_CRITICAL(&s_mux);
                migrated = true;
                ESP_LOGI(TAG, "migrated saved v4 profiles to v8 defaults");
            }
        }

        if (!migrated) {
            profile_store_v3_t legacy_v3;
            size_t v3_size = sizeof(legacy_v3);
            if (nvs_get_blob(h, NVS_PROFILES_V3, &legacy_v3, &v3_size) == ESP_OK &&
                v3_size == sizeof(legacy_v3) && legacy_v3.version == 3) {
                profile_store_t restored;
                taskENTER_CRITICAL(&s_mux);
                restored = s_store; /* start from valid v8 defaults */
                taskEXIT_CRITICAL(&s_mux);
                for (uint8_t i = 0; i < BRIDGE_PROFILE_COUNT; ++i) {
                    memcpy(&restored.profiles[i], &legacy_v3.profiles[i],
                           sizeof(bridge_profile_v3_t));
                    migrate_v7_stateful_defaults(&restored.profiles[i]);
                }
                if (store_valid(&restored)) {
                    taskENTER_CRITICAL(&s_mux);
                    s_store = restored;
                    taskEXIT_CRITICAL(&s_mux);
                    migrated = true;
                    ESP_LOGI(TAG, "migrated saved v3 profiles to v8 defaults");
                }
            }
        }
    }

    if (!store_loaded && !migrated) {
        /* An incompatible or corrupted blob is left untouched. */
        ESP_LOGW(TAG, "saved profiles unavailable/incompatible (err=%s, size=%u); "
                      "using firmware defaults",
                 esp_err_to_name(read_result), (unsigned)size);
    }

    uint8_t active = 1;
    if ((store_loaded || migrated) &&
        nvs_get_u8(h, "active", &active) == ESP_OK &&
        active < BRIDGE_PROFILE_COUNT) {
        taskENTER_CRITICAL(&s_mux);
        s_active = active;
        taskEXIT_CRITICAL(&s_mux);
    }
    nvs_close(h);

    if (migrated) {
        /* Keep legacy keys for recovery; write an independent v8 blob. */
        const esp_err_t save_err = bridge_profiles_save();
        if (save_err != ESP_OK) {
            ESP_LOGW(TAG, "legacy profile migration loaded but v8 save failed: %s",
                     esp_err_to_name(save_err));
        }
    }

    bridge_profile_t profile;
    bridge_profile_get_active(&profile);
    ESP_LOGI(TAG, "active profile %u/%u: %s", (unsigned)(bridge_profile_active_index() + 1),
             (unsigned)BRIDGE_PROFILE_COUNT, profile.name);
    return ESP_OK;
}

esp_err_t bridge_profile_get(uint8_t index, bridge_profile_t *out)
{
    if (!out || index >= BRIDGE_PROFILE_COUNT) {
        return ESP_ERR_INVALID_ARG;
    }

    taskENTER_CRITICAL(&s_mux);
    *out = s_store.profiles[index];
    taskEXIT_CRITICAL(&s_mux);
    return ESP_OK;
}

esp_err_t bridge_profile_get_active(bridge_profile_t *out)
{
    if (!out) {
        return ESP_ERR_INVALID_ARG;
    }

    taskENTER_CRITICAL(&s_mux);
    *out = s_store.profiles[s_active];
    taskEXIT_CRITICAL(&s_mux);
    return ESP_OK;
}

uint8_t bridge_profile_active_index(void)
{
    uint8_t active;
    taskENTER_CRITICAL(&s_mux);
    active = s_active;
    taskEXIT_CRITICAL(&s_mux);
    return active;
}

esp_err_t bridge_profile_set(uint8_t index, const bridge_profile_t *profile)
{
    if (index >= BRIDGE_PROFILE_COUNT || !profile_valid(profile)) {
        return ESP_ERR_INVALID_ARG;
    }

    taskENTER_CRITICAL(&s_mux);
    /* Names and source binding identities are firmware-owned. BLE configuration changes only
     * tuning values and target controls, never the meaning/order of an input slot. */
    bridge_profile_t next = *profile;
    memcpy(next.name, s_store.profiles[index].name, sizeof(next.name));
    for (uint8_t i = 0; i < BRIDGE_BINDING_COUNT; i++) {
        next.bindings[i].kind = s_store.profiles[index].bindings[i].kind;
        next.bindings[i].code = s_store.profiles[index].bindings[i].code;
        next.bindings[i].reserved = 0;
    }
    s_store.profiles[index] = next;
    taskEXIT_CRITICAL(&s_mux);
    return ESP_OK;
}

esp_err_t bridge_profile_reset(uint8_t index)
{
    if (index >= BRIDGE_PROFILE_COUNT) {
        return ESP_ERR_INVALID_ARG;
    }

    bridge_profile_t profile = make_default_profile(index);
    taskENTER_CRITICAL(&s_mux);
    s_store.profiles[index] = profile;
    s_actions.profiles[index] = action_defaults();
    s_action_timings.profiles[index] = action_timing_defaults();
    s_extra_timings.profiles[index] = action_extra_defaults();
    s_action_loader.profiles[index] = action_loader_defaults();
    s_native_scales.profiles[index] = (bridge_native_scale_t){100, 100};
    taskEXIT_CRITICAL(&s_mux);
    return ESP_OK;
}

/*
 * Reset one profile without saving other profiles' live (possibly unsaved)
 * settings. Read the durable NVS baseline, overlay only the selected index,
 * then publish the committed reset into live RAM. Missing optional records
 * are reconstructed from firmware defaults, never the dirty RAM snapshot.
 */
esp_err_t bridge_profile_reset_persist(uint8_t index)
{
    if (index >= BRIDGE_PROFILE_COUNT) return ESP_ERR_INVALID_ARG;
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;

    profile_store_t persisted_profiles;
    size_t size = sizeof(persisted_profiles);
    err = nvs_get_blob(h, NVS_PROFILES, &persisted_profiles, &size);
    if (err != ESP_OK || size != sizeof(persisted_profiles) ||
        !store_valid(&persisted_profiles)) {
        nvs_close(h);
        return err == ESP_OK ? ESP_ERR_INVALID_STATE : err;
    }

    action_store_t persisted_actions = {.version = 2};
    action_timing_store_t persisted_timings = {.version = 1};
    action_extra_timing_store_t persisted_extra = {.version = 1};
    action_loader_store_t persisted_loader = {.version = 1};
    native_scale_store_t persisted_native = {.version = 1};
    for (unsigned i = 0; i < BRIDGE_PROFILE_COUNT; ++i) {
        persisted_actions.profiles[i] = action_defaults();
        persisted_timings.profiles[i] = action_timing_defaults();
        persisted_extra.profiles[i] = action_extra_defaults();
        persisted_loader.profiles[i] = action_loader_defaults();
        persisted_native.profiles[i] = (bridge_native_scale_t){100, 100};
    }

    action_store_t saved_actions;
    size = sizeof(saved_actions);
    err = nvs_get_blob(h, NVS_ACTIONS, &saved_actions, &size);
    if (err == ESP_OK) {
        if (size != sizeof(saved_actions) || !action_store_valid(&saved_actions))
            goto invalid_reset_store;
        persisted_actions = saved_actions;
    } else if (err == ESP_ERR_NVS_NOT_FOUND) {
        action_store_v1_t legacy;
        size_t legacy_size = sizeof(legacy);
        err = nvs_get_blob(h, NVS_ACTIONS_V1, &legacy, &legacy_size);
        if (err == ESP_OK) {
            if (legacy_size != sizeof(legacy) || legacy.version != 1)
                goto invalid_reset_store;
            upgrade_legacy_action_store(&persisted_actions, &legacy);
        } else if (err != ESP_ERR_NVS_NOT_FOUND) goto exit_reset;
    } else goto exit_reset;

    action_timing_store_t saved_timings;
    size = sizeof(saved_timings);
    err = nvs_get_blob(h, NVS_ACTION_TIMING, &saved_timings, &size);
    if (err == ESP_OK) {
        if (size != sizeof(saved_timings) || !action_timing_store_valid(&saved_timings))
            goto invalid_reset_store;
        persisted_timings = saved_timings;
    } else if (err != ESP_ERR_NVS_NOT_FOUND) goto exit_reset;

    action_extra_timing_store_t saved_extra;
    size = sizeof(saved_extra);
    err = nvs_get_blob(h, NVS_ACTION_EXTRA_TIMING, &saved_extra, &size);
    if (err == ESP_OK) {
        if (size != sizeof(saved_extra) || !action_extra_store_valid(&saved_extra))
            goto invalid_reset_store;
        persisted_extra = saved_extra;
    } else if (err != ESP_ERR_NVS_NOT_FOUND) goto exit_reset;

    action_loader_store_t saved_loader;
    size = sizeof(saved_loader);
    err = nvs_get_blob(h, NVS_ACTION_LOADER, &saved_loader, &size);
    if (err == ESP_OK) {
        if (size != sizeof(saved_loader) || !action_loader_store_valid(&saved_loader))
            goto invalid_reset_store;
        persisted_loader = saved_loader;
    } else if (err != ESP_ERR_NVS_NOT_FOUND) goto exit_reset;

    native_scale_store_t saved_native;
    size = sizeof(saved_native);
    err = nvs_get_blob(h, NVS_NATIVE_SCALE, &saved_native, &size);
    if (err == ESP_OK) {
        if (size != sizeof(saved_native) || saved_native.version != 1)
            goto invalid_reset_store;
        for (unsigned i = 0; i < BRIDGE_PROFILE_COUNT; ++i)
            if (!native_scale_valid(&saved_native.profiles[i]))
                goto invalid_reset_store;
        persisted_native = saved_native;
    } else if (err != ESP_ERR_NVS_NOT_FOUND) goto exit_reset;

    persisted_profiles.profiles[index] = make_default_profile(index);
    persisted_actions.profiles[index] = action_defaults();
    persisted_timings.profiles[index] = action_timing_defaults();
    persisted_extra.profiles[index] = action_extra_defaults();
    persisted_loader.profiles[index] = action_loader_defaults();
    persisted_native.profiles[index] = (bridge_native_scale_t){100, 100};

    err = nvs_set_blob(h, NVS_PROFILES, &persisted_profiles,
                       sizeof(persisted_profiles));
    if (err == ESP_OK)
        err = nvs_set_blob(h, NVS_ACTIONS, &persisted_actions,
                           sizeof(persisted_actions));
    if (err == ESP_OK)
        err = nvs_set_blob(h, NVS_ACTION_TIMING, &persisted_timings,
                           sizeof(persisted_timings));
    if (err == ESP_OK)
        err = nvs_set_blob(h, NVS_ACTION_EXTRA_TIMING, &persisted_extra,
                           sizeof(persisted_extra));
    if (err == ESP_OK)
        err = nvs_set_blob(h, NVS_ACTION_LOADER, &persisted_loader,
                           sizeof(persisted_loader));
    if (err == ESP_OK)
        err = nvs_set_blob(h, NVS_NATIVE_SCALE, &persisted_native,
                           sizeof(persisted_native));
    if (err == ESP_OK)
        err = nvs_commit(h);
    nvs_close(h);
    if (err != ESP_OK) return err;

    /* Only the selected profile changes in live RAM; pending edits to all
     * other profiles remain live and may still be explicitly saved later. */
    return bridge_profile_reset(index);

invalid_reset_store:
    err = ESP_ERR_INVALID_STATE;
exit_reset:
    nvs_close(h);
    return err;
}

esp_err_t bridge_profiles_reset_all(void)
{
    load_defaults();
    return ESP_OK;
}

esp_err_t bridge_profile_set_active(uint8_t index)
{
    if (index >= BRIDGE_PROFILE_COUNT) {
        return ESP_ERR_INVALID_ARG;
    }

    /* Never report activation failure after changing the live selection. */
    const esp_err_t err = save_active_index(index);
    if (err != ESP_OK) return err;
    taskENTER_CRITICAL(&s_mux);
    s_active = index;
    taskEXIT_CRITICAL(&s_mux);
    bridge_profile_t profile;
    bridge_profile_get(index, &profile);
    ESP_LOGI(TAG, "profile -> %u/%u: %s", (unsigned)(index + 1),
             (unsigned)BRIDGE_PROFILE_COUNT, profile.name);
    return err;
}

esp_err_t bridge_profile_cycle(void)
{
    return bridge_profile_set_active((uint8_t)((bridge_profile_active_index() + 1) %
                                               BRIDGE_PROFILE_COUNT));
}
