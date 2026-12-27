#include "movement_actions.h"
#include <stdbool.h>
#include <string.h>

/* USB HID keyboard usages. Keep the physical source authoritative. */
enum {
    KEY_A = 0x04, KEY_B = 0x05, KEY_C = 0x06, KEY_D = 0x07,
    KEY_E = 0x08, KEY_F6 = 0x3F, KEY_N = 0x11, KEY_S = 0x16,
    KEY_W = 0x1A, KEY_SPACE = 0x2C, KEY_ESCAPE = 0x29,
    MOD_LEFT_CTRL = 0x01
};

static bool has_key(const hid_input_state_t *in, uint8_t key)
{
    for (unsigned i = 0; i < HID_KEYS_MAX; ++i)
        if (in->keys[i] == key) return true;
    return false;
}
static bool append_key(hid_input_state_t *out, uint8_t key)
{
    if (!key || has_key(out, key)) return true;
    for (unsigned i = 0; i < HID_KEYS_MAX; ++i) {
        if (!out->keys[i]) { out->keys[i] = key; return true; }
    }
    /* Never evict a physically held key to make room for a macro. */
    return false;
}
static bool is_wasd(uint8_t key)
{
    return key == KEY_W || key == KEY_A || key == KEY_S || key == KEY_D;
}
static void remove_key(hid_input_state_t *out, uint8_t key)
{
    for (unsigned i = 0; i < HID_KEYS_MAX; ++i)
        if (out->keys[i] == key) out->keys[i] = 0;
}
static void output_key(hid_input_state_t *out, uint8_t key)
{
    if (key >= 0xe0 && key <= 0xe7)
        out->modifiers |= (uint8_t)(1u << (key - 0xe0));
    else
        append_key(out, key);
}
static uint8_t physical_wasd(const hid_input_state_t *physical)
{
    return (has_key(physical, KEY_W) ? 1u : 0u) |
           (has_key(physical, KEY_A) ? 2u : 0u) |
           (has_key(physical, KEY_S) ? 4u : 0u) |
           (has_key(physical, KEY_D) ? 8u : 0u);
}
/* SOCD last-pressed is derived from PHYSICAL transitions only, never synthetic
 * frames. When opposite keys arrive together without an order, neutral wins. */
static void apply_socd(movement_actions_t *e, hid_input_state_t *out,
                       uint8_t physical_mask)
{
    const uint8_t rising = (uint8_t)(physical_mask & ~e->physical_wasd_mask);
    if ((rising & 10u) == 2u) e->last_horizontal = KEY_A;
    else if ((rising & 10u) == 8u) e->last_horizontal = KEY_D;
    else if ((rising & 10u) == 10u) e->last_horizontal = 0;
    if ((rising & 5u) == 1u) e->last_vertical = KEY_W;
    else if ((rising & 5u) == 4u) e->last_vertical = KEY_S;
    else if ((rising & 5u) == 5u) e->last_vertical = 0;

    e->physical_wasd_mask = physical_mask;
    if (!((physical_mask & 10u) == 10u)) {
        if (physical_mask & 2u) e->last_horizontal = KEY_A;
        else if (physical_mask & 8u) e->last_horizontal = KEY_D;
        else e->last_horizontal = 0;
    }
    if (!((physical_mask & 5u) == 5u)) {
        if (physical_mask & 1u) e->last_vertical = KEY_W;
        else if (physical_mask & 4u) e->last_vertical = KEY_S;
        else e->last_vertical = 0;
    }
    if (!e->enabled || !e->loader.socd_policy) return;
    if ((physical_mask & 10u) == 10u) {
        if (e->loader.socd_policy == 1 || !e->last_horizontal) {
            remove_key(out, KEY_A); remove_key(out, KEY_D);
        } else remove_key(out, e->last_horizontal == KEY_A ? KEY_D : KEY_A);
    }
    if ((physical_mask & 5u) == 5u) {
        if (e->loader.socd_policy == 1 || !e->last_vertical) {
            remove_key(out, KEY_W); remove_key(out, KEY_S);
        } else remove_key(out, e->last_vertical == KEY_W ? KEY_S : KEY_W);
    }
}
static void deactivate(movement_actions_t *e)
{
    e->active = MOVEMENT_ACTION_NONE;
    e->started_us = 0;
    e->strafe_horizontal = 0;
    e->strafe_vertical = 0;
    e->strafe_last_axis = 0;
    e->strafe_output_mask = 0;
    e->strafe_pulse_started_us = 0;
}
void movement_actions_reset(movement_actions_t *e)
{
    if (!e) return;
    deactivate(e);
    e->previous_mask = 0;
    e->physical_wasd_mask = 0;
    e->last_horizontal = 0;
    e->last_vertical = 0;
}
void movement_actions_init(movement_actions_t *e)
{
    if (!e) return;
    memset(e, 0, sizeof(*e));
    e->enabled = true;
    e->loader = (native_action_loader_t) {
        .fps_target = 0, .jump_key = KEY_SPACE, .crouch_key = 0xe0,
        .jump_press_ms = 2, .crouch_press_ms = 2,
        .strafe_chord = 0, .strafe_directions = 8, .socd_policy = 0
    };
    /* Device defaults are loaded per profile by bridge_profile.c.
     * Standalone engine defaults retain legacy F6-F10 for old host tests. */
    for (unsigned i = 0; i < 5; ++i) e->bindings[i] = KEY_F6 + i;
    e->config = (movement_actions_config_t) {
        .tap_pulse_ms = 18, .tap_duration_ms = 240,
        .neo_step_ms = 46, .bunny_period_ms = 125, .bunny_down_ms = 24,
        .super_stagger_ms = 8, .super_hold_ms = 48,
        .mantle_jump_gap_ms = 12,
        .bridge_step_ms = 35, .yuki_step_ms = 40, .raf_step_ms = 45,
        .loot_cadence_ms = 100, .inspect_cadence_ms = 100,
        .finisher_hold_ms = 500, .armour_step_ms = 70,
        .utility_press_ms = 20
    };
}
void movement_actions_set_config(movement_actions_t *e,
                                 const movement_actions_config_t *c)
{
    if (!e || !c || c->tap_pulse_ms < 2 || c->tap_duration_ms < 20 ||
        c->neo_step_ms < 5 || c->bunny_period_ms < 30 ||
        c->bunny_down_ms < 2 || c->bunny_down_ms >= c->bunny_period_ms ||
        c->super_stagger_ms < 1 || c->super_hold_ms <= c->super_stagger_ms ||
        c->mantle_jump_gap_ms < 2 ||
        c->bridge_step_ms < 5 || c->yuki_step_ms < 5 || c->raf_step_ms < 5 ||
        c->loot_cadence_ms < 30 || c->inspect_cadence_ms < 30 ||
        c->finisher_hold_ms < 100 || c->armour_step_ms < 20 ||
        c->utility_press_ms < 2 ||
        c->utility_press_ms >= c->loot_cadence_ms ||
        c->utility_press_ms >= c->inspect_cadence_ms) return;
    if (memcmp(&e->config, c, sizeof(*c)) == 0) return;
    e->config = *c;
    deactivate(e);
}
void movement_actions_set_loader(movement_actions_t *e,
                                 const native_action_loader_t *settings)
{
    if (!e || !native_action_loader_valid(settings)) return;
    const native_action_loader_t *old = &e->loader;
    if (old->fps_target == settings->fps_target &&
        old->jump_key == settings->jump_key &&
        old->crouch_key == settings->crouch_key &&
        old->jump_press_ms == settings->jump_press_ms &&
        old->crouch_press_ms == settings->crouch_press_ms &&
        old->strafe_chord == settings->strafe_chord &&
        old->strafe_directions == settings->strafe_directions &&
        old->socd_policy == settings->socd_policy) return;
    movement_actions_reset(e);
    e->loader = *settings;
}
static int64_t elapsed_ms(const movement_actions_t *e, int64_t now_us)
{
    return now_us <= e->started_us ? 0 : (now_us - e->started_us) / 1000;
}
static void activate(movement_actions_t *e, movement_action_kind_t kind, int64_t now_us)
{
    e->active = kind;
    e->started_us = now_us;
    ++e->activations[kind - 1];
}
void movement_actions_set_bindings(movement_actions_t *e, bool enabled,
                                   const uint8_t bindings[MOVEMENT_ACTION_COUNT])
{
    if (!e || !bindings) return;
    if (e->enabled == enabled &&
        memcmp(e->bindings, bindings, sizeof(e->bindings)) == 0) return;
    movement_actions_reset(e);
    e->enabled = enabled;
    memcpy(e->bindings, bindings, sizeof(e->bindings));
}
static uint16_t trigger_mask(const movement_actions_t *e, const hid_input_state_t *in)
{
    if (!e->enabled) return 0;
    uint16_t mask = 0;
    for (unsigned i = 0; i < MOVEMENT_ACTION_COUNT; ++i) {
        if (i == MOVEMENT_ACTION_NEO_STRAFE - 1 && e->loader.strafe_chord) {
            if ((in->modifiers & MOD_LEFT_CTRL) && has_key(in, KEY_SPACE))
                mask |= (uint16_t)(1u << i);
            continue;
        }
        const uint8_t key = e->bindings[i];
        if ((key && key < 0x80 && has_key(in, key)) ||
            (key == 0x80 && (in->mouse_buttons & 0x08)) ||
            (key == 0x81 && (in->mouse_buttons & 0x10)))
            mask |= (uint16_t)(1u << i);
    }
    return mask;
}
static void consume_triggers(const movement_actions_t *e, hid_input_state_t *out)
{
    if (!e->enabled) return;
    /* A strafe activation chord is physical control input. Preserve
     * LCtrl and Space on the outbound report so jumping still works. */
    for (unsigned i = 0; i < MOVEMENT_ACTION_COUNT; ++i) {
        if (i == MOVEMENT_ACTION_NEO_STRAFE - 1 && e->loader.strafe_chord) continue;
        const uint8_t key = e->bindings[i];
        if (!key) continue;
        if (key == 0x80) { out->mouse_buttons &= (uint8_t)~0x08u; continue; }
        if (key == 0x81) { out->mouse_buttons &= (uint8_t)~0x10u; continue; }
        for (unsigned k = 0; k < HID_KEYS_MAX; ++k)
            if (out->keys[k] == key) out->keys[k] = 0;
    }
}
static bool held_action(movement_action_kind_t kind)
{
    return kind == MOVEMENT_ACTION_TAP_STRAFE ||
           kind == MOVEMENT_ACTION_NEO_STRAFE ||
           kind == MOVEMENT_ACTION_BUNNY_HOP ||
           kind == MOVEMENT_ACTION_RAF ||
           kind == MOVEMENT_ACTION_TURBO_LOOT ||
           kind == MOVEMENT_ACTION_SPAM_INSPECT;
}
/* Operate on the outbound COPY only: replace WASD for the current phase,
 * preserve every unrelated physical key, and restore naturally on cancellation.
 * If the report cannot fit all synthetic keys, keep the original report. */
static void append_phase(hid_input_state_t *out, const uint8_t *keys, unsigned count)
{
    hid_input_state_t backup = *out;
    for (unsigned i = 0; i < HID_KEYS_MAX; ++i)
        if (is_wasd(out->keys[i])) out->keys[i] = 0;
    for (unsigned k = 0; k < count; ++k) {
        if (keys[k] && !append_key(out, keys[k])) {
            *out = backup;
            return;
        }
    }
}

/* Direction is selected by physical WASD, never an automatic phase table.
 * If both opposing keys are held, maintain the last unambiguous choice.
 * A pair pressed simultaneously before any choice has no known direction. */
static uint8_t resolve_strafe_axis(uint8_t physical, uint8_t negative,
                                   uint8_t positive, uint8_t *last)
{
    const uint8_t pair = (uint8_t)(physical & (negative | positive));
    if (pair == negative) *last = negative;
    else if (pair == positive) *last = positive;
    if (pair == (uint8_t)(negative | positive))
        return (uint8_t)(*last & pair);
    return pair;
}
static void steer_strafe(movement_actions_t *e, hid_input_state_t *out,
                         uint8_t physical, uint8_t previous_physical,
                         int64_t now_us)
{
    /* The bits match physical_wasd(): W=1, A=2, S=4, D=8. */
    uint8_t vertical = resolve_strafe_axis(physical, 1u, 4u,
                                           &e->strafe_vertical);
    uint8_t horizontal = resolve_strafe_axis(physical, 2u, 8u,
                                             &e->strafe_horizontal);
    if (e->loader.strafe_directions == 4 && vertical && horizontal) {
        /* Four-way mode uses the most recently requested axis, not a
         * predefined rotation. Hold the previous axis on simultaneous ties. */
        const uint8_t rising = (uint8_t)(physical & ~previous_physical);
        /* Adding the opposite key to an already selected direction must
         * NOT steal focus from the currently steered cardinal axis. */
        const bool new_vertical = (rising & 5u) != 0 &&
                                  (physical & 5u) != 5u;
        const bool new_horizontal = (rising & 10u) != 0 &&
                                    (physical & 10u) != 10u;
        if (new_vertical && !new_horizontal) e->strafe_last_axis = 2;
        else if (new_horizontal && !new_vertical) e->strafe_last_axis = 1;
        else if (!e->strafe_last_axis) e->strafe_last_axis = 2;
        if (e->strafe_last_axis == 1) vertical = 0;
        else horizontal = 0;
    } else if (horizontal && !vertical) {
        e->strafe_last_axis = 1;
    } else if (vertical && !horizontal) {
        e->strafe_last_axis = 2;
    }
    const uint8_t selected = (uint8_t)(vertical | horizontal);
    if (selected != e->strafe_output_mask) {
        /* New direction: press immediately. Opposite-key overlap with
         * the previous choice does not change selection or reset cadence. */
        e->strafe_output_mask = selected;
        e->strafe_pulse_started_us = now_us;
    }

    /* Produce fresh key-down edges without forcing a directional square.
     * A short off interval (at least two 1ms mapper ticks) distinguishes
     * consecutive pulses. The selected direction stays latched through it. */
    const uint16_t cadence = e->config.neo_step_ms;
    uint16_t release_ms = (uint16_t)(cadence / 8u);
    if (release_ms < 2) release_ms = 2;
    if (release_ms > 8) release_ms = 8;
    const int64_t elapsed_us = now_us > e->strafe_pulse_started_us ?
                               now_us - e->strafe_pulse_started_us : 0;
    const bool pulse_on = selected &&
        elapsed_us % ((int64_t)cadence * 1000) <
        (int64_t)(cadence - release_ms) * 1000;
    uint8_t keys[2] = {0};
    if (pulse_on) {
        if (selected & 1u) keys[0] = KEY_W;
        else if (selected & 4u) keys[0] = KEY_S;
        if (selected & 2u) keys[1] = KEY_A;
        else if (selected & 8u) keys[1] = KEY_D;
    }
    /* Mask only WASD on the OUTPUT copy. Preserve every other physical key. */
    append_phase(out, keys, 2);
}
void movement_actions_step(movement_actions_t *e, hid_input_state_t *out, int64_t now_us)
{
    if (!e || !out) return;
    const uint16_t mask = trigger_mask(e, out);
    const uint16_t rising = (uint16_t)(mask & ~e->previous_mask);
    const bool escape = has_key(out, KEY_ESCAPE);
    const uint8_t physical_mask = physical_wasd(out);
    const uint8_t previous_physical_mask = e->physical_wasd_mask;
    apply_socd(e, out, physical_mask);
    consume_triggers(e, out);
    e->previous_mask = mask;
    if ((!out->keyboard_connected && !out->mouse_connected) ||
        escape || (mask && (mask & (uint16_t)(mask - 1)))) {
        deactivate(e);
        return;
    }

    movement_action_kind_t requested = MOVEMENT_ACTION_NONE;
    if (mask) {
        for (unsigned i = 0; i < MOVEMENT_ACTION_COUNT; ++i)
            if (mask == (uint16_t)(1u << i))
                requested = (movement_action_kind_t)(i + 1);
    }
    if (held_action(e->active) && requested != e->active) deactivate(e);
    if (!held_action(e->active) && e->active != MOVEMENT_ACTION_NONE &&
        mask && requested != e->active && rising) deactivate(e);
    if (e->active == MOVEMENT_ACTION_NONE && requested != MOVEMENT_ACTION_NONE &&
        rising && (rising & mask)) activate(e, requested, now_us);

    const int64_t t = elapsed_ms(e, now_us);
    switch (e->active) {
    case MOVEMENT_ACTION_TAP_STRAFE:
        /* The activation key is independent from physically held A/D. */
        if (t >= e->config.tap_duration_ms) deactivate(e);
        else if ((has_key(out, KEY_A) || has_key(out, KEY_D)) &&
                 !has_key(out, KEY_W) &&
                 (t / e->config.tap_pulse_ms) % 2 == 0)
            append_key(out, KEY_W);
        break;
    case MOVEMENT_ACTION_NEO_STRAFE:
        steer_strafe(e, out, physical_mask, previous_physical_mask, now_us);
        break;
    case MOVEMENT_ACTION_BUNNY_HOP:
        if (t % e->config.bunny_period_ms < e->config.bunny_down_ms)
            append_key(out, KEY_SPACE);
        break;
    case MOVEMENT_ACTION_SUPERGLIDE:
        if (e->loader.fps_target) {
            /* One nominal target frame after the jump RELEASE. The 1ms
             * mapper and USB endpoint schedule limit output accuracy; this
             * is NOT synchronized to a running game's rendered frames. */
            const int64_t us = now_us > e->started_us ? now_us - e->started_us : 0;
            const int64_t stagger_us =
                (1000000LL + e->loader.fps_target / 2) / e->loader.fps_target;
            const int64_t jump_end = (int64_t)e->loader.jump_press_ms * 1000;
            const int64_t crouch_start = jump_end + stagger_us;
            const int64_t crouch_end =
                crouch_start + (int64_t)e->loader.crouch_press_ms * 1000;
            if (us < jump_end) output_key(out, e->loader.jump_key);
            else if (us >= crouch_start && us < crouch_end)
                output_key(out, e->loader.crouch_key);
            else if (us >= crouch_end) deactivate(e);
        } else if (t >= e->config.super_hold_ms) deactivate(e);
        else {
            output_key(out, e->loader.jump_key);
            if (t >= e->config.super_stagger_ms) output_key(out, e->loader.crouch_key);
        }
        break;
    case MOVEMENT_ACTION_MANTLE_JUMP: {
        const int64_t cancel_end = 30, interact_end = 58, first_end = 86;
        const int64_t second_start = first_end + e->config.mantle_jump_gap_ms;
        if (t < cancel_end) append_key(out, KEY_S);
        else if (t < interact_end) append_key(out, KEY_E);
        else if (t < first_end) append_key(out, KEY_SPACE);
        else if (t >= second_start && t < second_start + 28) append_key(out, KEY_SPACE);
        else if (t >= second_start + 28) deactivate(e);
        break;
    }
    case MOVEMENT_ACTION_BRIDGE_AD:
    case MOVEMENT_ACTION_BRIDGE_WS: {
        /* A dedicated five-stage direction transition, alternating orientation
         * per activation; never overrides physically held WASD. */
        static const uint8_t ad[5][2] = {
            {KEY_A, 0}, {KEY_A, KEY_W}, {KEY_W, 0},
            {KEY_W, KEY_D}, {KEY_D, 0}
        };
        static const uint8_t ws[5][2] = {
            {KEY_W, 0}, {KEY_W, KEY_A}, {KEY_A, 0},
            {KEY_A, KEY_S}, {KEY_S, 0}
        };
        const unsigned step = (unsigned)(t / e->config.bridge_step_ms);
        if (step >= 5) { deactivate(e); break; }
        const unsigned i = (e->activations[e->active - 1] & 1u) ? step : (4u - step);
        append_phase(out, e->active == MOVEMENT_ACTION_BRIDGE_AD ? ad[i] : ws[i], 2);
        break;
    }
    case MOVEMENT_ACTION_YUKI: {
        /* Forward diagonal jump -> rear diagonal -> forward tap pulses.
         * This is a deterministic starting preset, not game-state sensing. */
        static const uint8_t phases[3][3] = {
            {KEY_W, KEY_A, KEY_SPACE}, {KEY_S, KEY_A, 0}, {KEY_W, 0, 0}
        };
        const unsigned step = (unsigned)(t / e->config.yuki_step_ms);
        if (step >= 3) { deactivate(e); break; }
        if (step == 2 && (t / e->config.utility_press_ms) % 2 != 0) break;
        append_phase(out, phases[step], 3);
        break;
    }
    case MOVEMENT_ACTION_RAF: {
        /* Repeated forward-biased left/right movement plus short jump taps. */
        static const uint8_t phases[4][2] = {
            {KEY_W, KEY_A}, {KEY_W, 0}, {KEY_W, KEY_D}, {KEY_W, 0}
        };
        const unsigned step = (unsigned)((t / e->config.raf_step_ms) % 4);
        append_phase(out, phases[step], 2);
        if (step == 0 && t % e->config.raf_step_ms < e->config.utility_press_ms)
            append_key(out, KEY_SPACE);
        break;
    }
    case MOVEMENT_ACTION_TURBO_LOOT:
        /* Repeated physical interact usage E while the bound key is held.
         * The user still chooses what the game is pointing at. */
        if (t % e->config.loot_cadence_ms < e->config.utility_press_ms)
            append_key(out, KEY_E);
        break;
    case MOVEMENT_ACTION_SPAM_INSPECT:
        if (t % e->config.inspect_cadence_ms < e->config.utility_press_ms)
            append_key(out, KEY_N);
        break;
    case MOVEMENT_ACTION_FINISHER:
        /* Manual, context-dependent hold: no automatic enemy detection. */
        if (t < e->config.finisher_hold_ms) append_key(out, KEY_E);
        else deactivate(e);
        break;
    case MOVEMENT_ACTION_ARMOUR_SWAP:
        /* Contextual menu aid only: the user must place the cursor on the
         * intended item. No screen read, item detection, or cursor teleport. */
        if (t < e->config.armour_step_ms) append_key(out, KEY_E);
        else if (t < 2 * (int64_t)e->config.armour_step_ms) {
            if (out->mouse_connected && !(out->mouse_buttons & 1u))
                out->mouse_buttons |= 1u;
        } else deactivate(e);
        break;
    case MOVEMENT_ACTION_NONE:
    default:
        break;
    }
}
