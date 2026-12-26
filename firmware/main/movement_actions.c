#include "movement_actions.h"
#include <stdbool.h>
#include <string.h>

/* USB HID Keyboard usage IDs, not ASCII or platform virtual keys. */
enum {
    KEY_A = 0x04, KEY_D = 0x07, KEY_E = 0x08, KEY_S = 0x16,
    KEY_W = 0x1A, KEY_SPACE = 0x2C, KEY_ESCAPE = 0x29,
    KEY_F6 = 0x3F,
    MOD_LEFT_CTRL = 0x01
};
#define MASK_TAP    (1u << 0)
#define MASK_NEO    (1u << 1)
#define MASK_BUNNY  (1u << 2)
#define MASK_SUPER  (1u << 3)
#define MASK_MANTLE (1u << 4)

static bool has_key(const hid_input_state_t *in, uint8_t key)
{
    for (unsigned i = 0; i < HID_KEYS_MAX; ++i)
        if (in->keys[i] == key) return true;
    return false;
}
static bool append_key(hid_input_state_t *out, uint8_t key)
{
    if (has_key(out, key)) return true;
    for (unsigned i = 0; i < HID_KEYS_MAX; ++i) {
        if (out->keys[i] == 0) {
            out->keys[i] = key;
            return true;
        }
    }
    /* Never evict or release a physically held key to make room for an action. */
    return false;
}
static void deactivate(movement_actions_t *engine)
{
    engine->active = MOVEMENT_ACTION_NONE;
    engine->started_us = 0;
}
void movement_actions_reset(movement_actions_t *engine)
{
    if (!engine) return;
    deactivate(engine);
    engine->previous_mask = 0;
}
void movement_actions_init(movement_actions_t *engine)
{
    if (!engine) return;
    memset(engine, 0, sizeof(*engine));
    engine->enabled = true;
    for (unsigned i = 0; i < 5; ++i) engine->bindings[i] = KEY_F6 + i;
    engine->config = (movement_actions_config_t) {
        .tap_pulse_ms = 18, .tap_duration_ms = 240,
        .neo_step_ms = 46, .bunny_period_ms = 125, .bunny_down_ms = 24,
        .super_stagger_ms = 8, .super_hold_ms = 48,
        .mantle_jump_gap_ms = 12
    };
}
void movement_actions_set_config(movement_actions_t *engine,
                                 const movement_actions_config_t *config)
{
    if (!engine || !config) return;
    if (config->tap_pulse_ms < 2 || config->tap_duration_ms < 20 ||
        config->neo_step_ms < 5 || config->bunny_period_ms < 30 ||
        config->bunny_down_ms < 2 ||
        config->bunny_down_ms >= config->bunny_period_ms ||
        config->super_stagger_ms < 1 ||
        config->super_hold_ms <= config->super_stagger_ms ||
        config->mantle_jump_gap_ms < 2) return;
    engine->config = *config;
    deactivate(engine);
}
static int64_t elapsed_ms(const movement_actions_t *engine, int64_t now_us)
{
    if (now_us <= engine->started_us) return 0;
    return (now_us - engine->started_us) / 1000;
}
static void activate(movement_actions_t *engine, movement_action_kind_t kind,
                     int64_t now_us)
{
    engine->active = kind;
    engine->started_us = now_us;
    ++engine->activations[kind - 1];
}

void movement_actions_set_bindings(movement_actions_t *engine, bool enabled,
                                   const uint8_t bindings[5])
{
    if (!engine || !bindings) return;
    if (engine->enabled == enabled &&
        memcmp(engine->bindings, bindings, sizeof(engine->bindings)) == 0) return;
    /* A live edit cannot leave a previous action held or synthesize a release. */
    movement_actions_reset(engine);
    engine->enabled = enabled;
    memcpy(engine->bindings, bindings, sizeof(engine->bindings));
}
static uint8_t trigger_mask(const movement_actions_t *engine,
                            const hid_input_state_t *in)
{
    if (!engine->enabled) return 0;
    uint8_t mask = 0;
    for (unsigned i = 0; i < 5; ++i) {
        const uint8_t binding = engine->bindings[i];
        if (binding && binding < 0x80 && has_key(in, binding)) mask |= (uint8_t)(1u << i);
        if (binding == 0x80 && (in->mouse_buttons & 0x08)) mask |= (uint8_t)(1u << i);
        if (binding == 0x81 && (in->mouse_buttons & 0x10)) mask |= (uint8_t)(1u << i);
    }
    return mask;
}
static void consume_triggers(const movement_actions_t *engine, hid_input_state_t *out)
{
    if (!engine->enabled) return;
    for (unsigned i = 0; i < 5; ++i) {
        const uint8_t binding = engine->bindings[i];
        if (!binding) continue;
        if (binding == 0x80) { out->mouse_buttons &= (uint8_t)~0x08u; continue; }
        if (binding == 0x81) { out->mouse_buttons &= (uint8_t)~0x10u; continue; }
        for (unsigned k = 0; k < HID_KEYS_MAX; ++k)
            if (out->keys[k] == binding) out->keys[k] = 0;
    }
}
static bool is_held_action(movement_action_kind_t kind)
{
    return kind == MOVEMENT_ACTION_TAP_STRAFE ||
           kind == MOVEMENT_ACTION_NEO_STRAFE ||
           kind == MOVEMENT_ACTION_BUNNY_HOP;
}
void movement_actions_step(movement_actions_t *engine, hid_input_state_t *out,
                           int64_t now_us)
{
    if (!engine || !out) return;
    const uint8_t mask = trigger_mask(engine, out);
    const uint8_t rising = mask & (uint8_t)~engine->previous_mask;
    const bool escape = has_key(out, KEY_ESCAPE);
    consume_triggers(engine, out);
    engine->previous_mask = mask;

    if ((!out->keyboard_connected && !out->mouse_connected) || escape ||
        (mask && (mask & (uint8_t)(mask - 1)))) {
        deactivate(engine); /* Escape and simultaneous triggers fail closed. */
        return;
    }

    const movement_action_kind_t requested = mask == MASK_TAP ? MOVEMENT_ACTION_TAP_STRAFE :
        mask == MASK_NEO ? MOVEMENT_ACTION_NEO_STRAFE :
        mask == MASK_BUNNY ? MOVEMENT_ACTION_BUNNY_HOP :
        mask == MASK_SUPER ? MOVEMENT_ACTION_SUPERGLIDE :
        mask == MASK_MANTLE ? MOVEMENT_ACTION_MANTLE_JUMP : MOVEMENT_ACTION_NONE;

    if (is_held_action(engine->active) && requested != engine->active)
        deactivate(engine);
    if (!is_held_action(engine->active) &&
        engine->active != MOVEMENT_ACTION_NONE && mask &&
        requested != engine->active && rising)
        deactivate(engine);

    if (engine->active == MOVEMENT_ACTION_NONE) {
        /* Every activation requires a fresh physical key edge.
         * In particular, holding F6 past the configured duration must not
         * start an unintended second tap-strafe sequence. */
        if (requested != MOVEMENT_ACTION_NONE && (rising & mask))
            activate(engine, requested, now_us);
    }

    const int64_t t = elapsed_ms(engine, now_us);
    switch (engine->active) {
    case MOVEMENT_ACTION_TAP_STRAFE:
        /* Lurch requests need discrete W edges; keep A/D and mouse aim physical.
         * Never hide a physically held W to manufacture a release. */
        if (t >= engine->config.tap_duration_ms) {
            deactivate(engine);
        } else if ((has_key(out, KEY_A) || has_key(out, KEY_D)) &&
                   !has_key(out, KEY_W) &&
                   (t / engine->config.tap_pulse_ms) % 2 == 0) {
            append_key(out, KEY_W);
        }
        break;
    case MOVEMENT_ACTION_NEO_STRAFE: {
        /* Discrete eight-way steering sweep; no synthetic mouse/aim changes. */
        if (has_key(out, KEY_W) || has_key(out, KEY_A) ||
            has_key(out, KEY_S) || has_key(out, KEY_D))
            break; /* Never replace physical movement. */
        static const uint8_t phases[8][2] = {
            {KEY_W, 0}, {KEY_W, KEY_D}, {KEY_D, 0}, {KEY_D, KEY_S},
            {KEY_S, 0}, {KEY_S, KEY_A}, {KEY_A, 0}, {KEY_A, KEY_W}
        };
        const unsigned p = (unsigned)((t / engine->config.neo_step_ms) % 8);
        append_key(out, phases[p][0]);
        if (phases[p][1]) append_key(out, phases[p][1]);
        break;
    }
    case MOVEMENT_ACTION_BUNNY_HOP:
        if (t % engine->config.bunny_period_ms < engine->config.bunny_down_ms)
            append_key(out, KEY_SPACE);
        break;
    case MOVEMENT_ACTION_SUPERGLIDE:
        if (t >= engine->config.super_hold_ms) {
            deactivate(engine);
        } else {
            append_key(out, KEY_SPACE);
            if (t >= engine->config.super_stagger_ms)
                out->modifiers |= MOD_LEFT_CTRL;
        }
        break;
    case MOVEMENT_ACTION_MANTLE_JUMP: {
        /* Manual activation after starting the mantle: backward cancel,
         * interact, then two separated jump taps. No in-game state sensing. */
        const int64_t cancel_end = 30;
        const int64_t interact_end = cancel_end + 28;
        const int64_t first_end = interact_end + 28;
        const int64_t second_start = first_end + engine->config.mantle_jump_gap_ms;
        if (t < cancel_end) append_key(out, KEY_S);
        else if (t < interact_end) append_key(out, KEY_E);
        else if (t < first_end) append_key(out, KEY_SPACE);
        else if (t >= second_start && t < second_start + 28)
            append_key(out, KEY_SPACE);
        else if (t >= second_start + 28) deactivate(engine);
        break;
    }
    case MOVEMENT_ACTION_NONE:
    default:
        break;
    }
}
