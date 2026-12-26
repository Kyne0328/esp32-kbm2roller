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
static bool physical_movement(const hid_input_state_t *in)
{
    return has_key(in, KEY_W) || has_key(in, KEY_A) ||
           has_key(in, KEY_S) || has_key(in, KEY_D);
}
static void deactivate(movement_actions_t *e)
{
    e->active = MOVEMENT_ACTION_NONE;
    e->started_us = 0;
}
void movement_actions_reset(movement_actions_t *e)
{
    if (!e) return;
    deactivate(e);
    e->previous_mask = 0;
}
void movement_actions_init(movement_actions_t *e)
{
    if (!e) return;
    memset(e, 0, sizeof(*e));
    e->enabled = true;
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
    for (unsigned i = 0; i < MOVEMENT_ACTION_COUNT; ++i) {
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
static void append_phase(hid_input_state_t *out, const uint8_t *keys, unsigned count)
{
    if (physical_movement(out)) return;
    for (unsigned k = 0; k < count; ++k) if (keys[k]) append_key(out, keys[k]);
}
void movement_actions_step(movement_actions_t *e, hid_input_state_t *out, int64_t now_us)
{
    if (!e || !out) return;
    const uint16_t mask = trigger_mask(e, out);
    const uint16_t rising = (uint16_t)(mask & ~e->previous_mask);
    const bool escape = has_key(out, KEY_ESCAPE);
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
    case MOVEMENT_ACTION_NEO_STRAFE: {
        static const uint8_t phases[8][2] = {
            {KEY_W, 0}, {KEY_W, KEY_D}, {KEY_D, 0}, {KEY_D, KEY_S},
            {KEY_S, 0}, {KEY_S, KEY_A}, {KEY_A, 0}, {KEY_A, KEY_W}
        };
        const unsigned phase = (unsigned)((t / e->config.neo_step_ms) % 8);
        append_phase(out, phases[phase], 2);
        break;
    }
    case MOVEMENT_ACTION_BUNNY_HOP:
        if (t % e->config.bunny_period_ms < e->config.bunny_down_ms)
            append_key(out, KEY_SPACE);
        break;
    case MOVEMENT_ACTION_SUPERGLIDE:
        if (t >= e->config.super_hold_ms) deactivate(e);
        else {
            append_key(out, KEY_SPACE);
            if (t >= e->config.super_stagger_ms) out->modifiers |= MOD_LEFT_CTRL;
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
        if (!physical_movement(out)) {
            append_phase(out, phases[step], 2);
            if (step == 0 && t % e->config.raf_step_ms < e->config.utility_press_ms)
                append_key(out, KEY_SPACE);
        }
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
