#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "native_action_loader.h"

#ifdef __cplusplus
extern "C" {
#endif

#define BRIDGE_PROFILE_COUNT 3
#define BRIDGE_BINDING_COUNT 14
#define BRIDGE_PROFILE_VERSION 8
#define BRIDGE_ACTION_COUNT 13

/* Per-profile native-mode action controls, stored separately from profile v8. */
typedef struct {
    uint8_t enabled;   /* 0=off, 1=on */
    uint8_t bindings[BRIDGE_ACTION_COUNT]; /* HID key code, 0x80=Mouse4, 0x81=Mouse5 */
} bridge_action_bindings_t;

/* Per-profile independent movement-action timings; stored in separate NVS v1 blob.
 * Eight little-endian u16 fields fit an 18-byte BLE characteristic. */
typedef struct {
    uint16_t tap_pulse_ms;
    uint16_t tap_duration_ms;
    uint16_t neo_step_ms;
    uint16_t bunny_period_ms;
    uint16_t bunny_down_ms;
    uint16_t super_stagger_ms;
    uint16_t super_hold_ms;
    uint16_t mantle_jump_gap_ms;
} bridge_action_timing_t;

/* Expanded action timing is stored separately to preserve the original timing schema. */
typedef struct {
    uint16_t bridge_step_ms;
    uint16_t yuki_step_ms;
    uint16_t raf_step_ms;
    uint16_t loot_cadence_ms;
    uint16_t inspect_cadence_ms;
    uint16_t finisher_hold_ms;
    uint16_t armour_step_ms;
    uint16_t utility_press_ms;
} bridge_action_extra_timing_t;

typedef enum {
    BRIDGE_BIND_KEY = 1,
    BRIDGE_BIND_MODIFIER = 2,
    BRIDGE_BIND_MOUSE_BUTTON = 3,
} bridge_binding_kind_t;

typedef struct {
    uint8_t kind;
    uint8_t code;          /* HID keycode, modifier bit mask, or mouse button bit mask */
    uint8_t target_button; /* 0 disables, 1..12 selects the virtual controller control */
    uint8_t reserved;
} bridge_binding_t;

typedef struct {
    char name[12];

    bool wasd_smoothing;
    uint16_t wasd_attack_ms;
    uint16_t wasd_release_ms;
    uint8_t walk_percent;

    uint16_t mouse_scale_div;
    uint16_t mouse_smoothing_ms;
    uint8_t mouse_curve_strength; /* 0 linear .. 100 quadratic */
    uint8_t ads_percent;
    uint16_t ads_blend_ms;

    uint8_t wheel_up_button;   /* 0 disabled, 1..12 gamepad button */
    uint8_t wheel_down_button; /* 0 disabled, 1..12 gamepad button */
    uint16_t wheel_pulse_ms;

    bridge_binding_t bindings[BRIDGE_BINDING_COUNT];

    /* Protocol v2 motion tuning; appended to preserve the v3 layout prefix. */
    uint8_t wasd_model;            /* 0 = timed arc, 1 = spring / speed limit */
    uint16_t wasd_turn_ms;        /* rotation time for timed arc */
    uint8_t wasd_ease_percent;    /* 0 = linear, 100 = smoothstep */
    uint16_t wasd_rotation_dps;   /* spring-mode angular velocity cap */
    uint16_t wasd_spring_response_ms;
    uint16_t wasd_radial_speed_x100; /* units of full stick per second x100 */

    /* Protocol v3 angular variation. Angles are stored in hundredths of a degree. */
    uint16_t wasd_opening_variation_x100; /* 0..1600 = 0.00..16.00 degrees */
    uint16_t wasd_settle_ms;              /* opening variation decay */
    uint16_t wasd_held_drift_x100;        /* 0..250 = 0.00..2.50 degrees */
    uint16_t wasd_variation_pace_ms;      /* interval between held-drift goals */

    /* Protocol v4 radial variation. Percent drift is stored in hundredths of a percent. */
    uint8_t wasd_normal_min_percent;       /* normal held-radius lower clamp */
    uint8_t wasd_normal_max_percent;       /* normal held-radius target / upper clamp */
    uint8_t wasd_walk_min_percent;         /* walk baseline lower safety clamp */
    uint8_t wasd_walk_max_percent;         /* walk baseline upper safety clamp */
    uint16_t wasd_held_radius_drift_x100;  /* walk-only +/- percentage points x100 */
    uint16_t wasd_radius_variation_pace_ms;/* interval between held-radius goals */
} bridge_profile_t;

esp_err_t bridge_profiles_init(void);

/* Snapshot APIs are safe while the BLE configuration service updates profiles live. */
esp_err_t bridge_profile_get(uint8_t index, bridge_profile_t *out);
esp_err_t bridge_profile_get_active(bridge_profile_t *out);
uint8_t bridge_profile_active_index(void);

/* Runtime edits take effect immediately but are not persistent until bridge_profiles_save(). */
esp_err_t bridge_profile_set(uint8_t index, const bridge_profile_t *profile);
esp_err_t bridge_profile_reset(uint8_t index);
/* Persist ONLY the reset target; never persist other profiles' pending live edits. */
esp_err_t bridge_profile_reset_persist(uint8_t index);
esp_err_t bridge_profiles_reset_all(void);

/* Profile selection is persisted independently so switching profiles does not accidentally
 * save unsaved live tuning. */
esp_err_t bridge_profile_set_active(uint8_t index);
esp_err_t bridge_profile_cycle(void);

/* Persist all profile values and the selected profile to NVS. */
esp_err_t bridge_profiles_save(void);

/* Global native-HID backend preference; pending until Save to device. */
bool bridge_profile_native_proxy_enabled(void);
void bridge_profile_set_native_proxy_enabled(bool enabled);

/* Native relative-mouse axis percentages are separate from XInput translation. */
typedef struct { uint16_t x_percent, y_percent; } bridge_native_scale_t;
esp_err_t bridge_native_scale_get(uint8_t index, bridge_native_scale_t *out);
esp_err_t bridge_native_scale_get_active(bridge_native_scale_t *out);
esp_err_t bridge_native_scale_set(uint8_t index, const bridge_native_scale_t *value);

/* Per-profile binding updates are live; Save to device persists them to NVS. */
esp_err_t bridge_action_bindings_get(uint8_t index, bridge_action_bindings_t *out);
esp_err_t bridge_action_bindings_get_active(bridge_action_bindings_t *out);
esp_err_t bridge_action_bindings_set(uint8_t index, const bridge_action_bindings_t *bindings);

/* Live per-profile native action timing; saved only by bridge_profiles_save(). */
esp_err_t bridge_action_timing_get(uint8_t index, bridge_action_timing_t *out);
esp_err_t bridge_action_timing_get_active(bridge_action_timing_t *out);
esp_err_t bridge_action_timing_set(uint8_t index, const bridge_action_timing_t *timing);
esp_err_t bridge_action_extra_timing_get(uint8_t index, bridge_action_extra_timing_t *out);
esp_err_t bridge_action_extra_timing_get_active(bridge_action_extra_timing_t *out);
esp_err_t bridge_action_extra_timing_set(uint8_t index, const bridge_action_extra_timing_t *timing);

/* Independent native input policy: pulse timings, held strafer, SOCD. */
esp_err_t bridge_action_loader_get(uint8_t index, native_action_loader_t *out);
esp_err_t bridge_action_loader_get_active(native_action_loader_t *out);
esp_err_t bridge_action_loader_set(uint8_t index, const native_action_loader_t *settings);

#ifdef __cplusplus
}
#endif
