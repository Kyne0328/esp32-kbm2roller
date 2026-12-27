#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../firmware/main/movement_actions.h"
#define F6 0x3f
#define F7 0x40
#define F8 0x41
#define F9 0x42
#define F10 0x43
#define W 0x1a
#define A 0x04
#define D 0x07
#define E 0x08
#define S 0x16
#define SPACE 0x2c
#define ESC 0x29

static bool has(const hid_input_state_t *s, uint8_t key)
{
    for (int i = 0; i < HID_KEYS_MAX; ++i)
        if (s->keys[i] == key) return true;
    return false;
}
static hid_input_state_t step(movement_actions_t *e,
                               hid_input_state_t physical, int ms)
{
    movement_actions_step(e, &physical, (int64_t)ms * 1000);
    return physical;
}
int main(void)
{
    movement_actions_t e;
    movement_actions_init(&e);
    hid_input_state_t p = {.keyboard_connected = true};
    p.keys[0] = A; p.keys[1] = F6;
    hid_input_state_t o = step(&e, p, 0);
    assert(has(&o, A) && has(&o, W) && !has(&o, F6));
    o = step(&e, p, 20);
    assert(has(&o, A) && !has(&o, W));
    o = step(&e, p, 36);
    assert(has(&o, W));
    o = step(&e, p, 240);
    assert(!has(&o, W) && e.active == MOVEMENT_ACTION_NONE);
    o = step(&e, p, 260);
    assert(!has(&o, W) && e.active == MOVEMENT_ACTION_NONE);
    p.keys[1] = 0;
    o = step(&e, p, 270);
    assert(e.active == MOVEMENT_ACTION_NONE && has(&o, A));

    movement_actions_init(&e);
    p = (hid_input_state_t){.keyboard_connected = true, .keys = {F7}};
    o = step(&e, p, 0);
    assert(e.active == MOVEMENT_ACTION_NEO_STRAFE && !has(&o, W) && !has(&o, F7));
    p.keys[1] = W;
    o = step(&e, p, 10);
    assert(has(&o, W) && !has(&o, D));
    o = step(&e, p, 52); /* 42ms into period: release window */
    assert(!has(&o, W) && !has(&o, D));
    o = step(&e, p, 56); /* 46ms: fresh press in the same direction */
    assert(has(&o, W) && !has(&o, D));
    p.keys[1] = D; /* physical change, not forced eight-phase rotation */
    o = step(&e, p, 58);
    assert(has(&o, D) && !has(&o, W));
    p.keys[0] = 0;
    o = step(&e, p, 100);
    assert(e.active == MOVEMENT_ACTION_NONE && has(&o, D));

    movement_actions_init(&e);
    p = (hid_input_state_t){.keyboard_connected = true, .keys = {F8, A}};
    o = step(&e, p, 0);
    assert(has(&o, A) && has(&o, SPACE));
    o = step(&e, p, 30);
    assert(has(&o, A) && !has(&o, SPACE));
    o = step(&e, p, 125);
    assert(has(&o, SPACE));
    p.keys[0] = 0;
    o = step(&e, p, 130);
    assert(!has(&o, SPACE) && has(&o, A));

    movement_actions_init(&e);
    p = (hid_input_state_t){.keyboard_connected = true, .keys = {F9}};
    o = step(&e, p, 0);
    assert(has(&o, SPACE) && (o.modifiers & 1u) == 0);
    p.keys[0] = 0; /* one-shot sequence completes even after release */
    o = step(&e, p, 9);
    assert(has(&o, SPACE) && (o.modifiers & 1u));
    o = step(&e, p, 49);
    assert(!has(&o, SPACE) && o.modifiers == 0);
    assert(e.active == MOVEMENT_ACTION_NONE);

    movement_actions_init(&e);
    p = (hid_input_state_t){.keyboard_connected = true, .keys = {F10}};
    o = step(&e, p, 0);
    assert(has(&o, S) && !has(&o, F10));
    p.keys[0] = 0;
    o = step(&e, p, 31);
    assert(has(&o, E) && !has(&o, S));
    o = step(&e, p, 60);
    assert(has(&o, SPACE));
    o = step(&e, p, 88);
    assert(!has(&o, SPACE));
    o = step(&e, p, 99);
    assert(has(&o, SPACE));
    o = step(&e, p, 130);
    assert(!has(&o, SPACE) && e.active == MOVEMENT_ACTION_NONE);

    /* Physical ownership: don't release a physical jump across synthetic offs. */
    movement_actions_init(&e);
    p = (hid_input_state_t){.keyboard_connected = true, .keys = {F8, SPACE, A}};
    o = step(&e, p, 0);
    assert(has(&o, SPACE) && has(&o, A));
    o = step(&e, p, 40);
    assert(has(&o, SPACE) && has(&o, A));

    /* Multiple hotkeys and Escape cancel without creating held output. */
    movement_actions_init(&e);
    p = (hid_input_state_t){.keyboard_connected = true, .keys = {F7, F8}};
    o = step(&e, p, 0);
    assert(e.active == MOVEMENT_ACTION_NONE && !has(&o, W) && !has(&o, SPACE));
    p.keys[0] = F8; p.keys[1] = ESC;
    o = step(&e, p, 15);
    assert(e.active == MOVEMENT_ACTION_NONE && has(&o, ESC) && !has(&o, SPACE));
    p.keyboard_connected = false;
    o = step(&e, p, 20);
    assert(e.active == MOVEMENT_ACTION_NONE);

    /* Repeated full keyboard remains intact; synthetic addition is best effort. */
    movement_actions_init(&e);
    p = (hid_input_state_t){.keyboard_connected = true,
                            .keys = {F8, A, D, S, E, 0x09}};
    o = step(&e, p, 0);
    assert(has(&o, A) && has(&o, D) && has(&o, S) && has(&o, E));
    assert(!has(&o, F8) && has(&o, SPACE));


    /* A single bound activation key is enough to arm Tap Strafe,
     * but the forward pulses require independently held lateral input. */
    movement_actions_init(&e);
    p = (hid_input_state_t){.keyboard_connected = true, .keys = {F6}};
    o = step(&e, p, 0);
    assert(!has(&o, W) && !has(&o, F6));
    p.keys[1] = A;
    o = step(&e, p, 8);
    assert(has(&o, W) && has(&o, A));
    o = step(&e, p, 20);
    assert(!has(&o, W) && has(&o, A));
    p.keys[1] = 0;
    o = step(&e, p, 36);
    assert(!has(&o, W));

    /* Rebind Tap to C; F6 becomes ordinary physical input again. */
    movement_actions_init(&e);
    uint8_t bindings[MOVEMENT_ACTION_COUNT] = {0x06, F7, F8, F9, F10};
    movement_actions_set_bindings(&e, true, bindings);
    p = (hid_input_state_t){.keyboard_connected = true, .keys = {F6}};
    o = step(&e, p, 0);
    assert(!has(&o, W) && has(&o, F6));
    p.keys[0] = 0x06;
    o = step(&e, p, 10);
    assert(!has(&o, W) && !has(&o, 0x06));
    p.keys[1] = D;
    o = step(&e, p, 12);
    assert(has(&o, W) && has(&o, D) && !has(&o, 0x06));
    movement_actions_set_bindings(&e, false, bindings);
    o = step(&e, p, 13);
    assert(has(&o, 0x06) && has(&o, D) && !has(&o, W));

    /* Side-button activation consumes only its own physical mouse bit. */
    movement_actions_init(&e);
    bindings[0] = 0x80; /* Mouse 4 */
    movement_actions_set_bindings(&e, true, bindings);
    p = (hid_input_state_t){.keyboard_connected = true, .mouse_connected = true,
                            .keys = {A},
                            .mouse_buttons = 0x09}; /* Mouse 1 + Mouse 4 */
    o = step(&e, p, 100);
    assert(has(&o, W) && has(&o, A) && o.mouse_buttons == 0x01);
    p.mouse_buttons = 0x01;
    o = step(&e, p, 120);
    assert(!has(&o, W) && has(&o, A) && o.mouse_buttons == 0x01);
    puts("native movement action tests passed");
    return 0;
}
