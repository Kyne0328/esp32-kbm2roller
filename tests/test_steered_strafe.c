/* Native, user-steered Strafer regression:
 * direction follows physical WASD; opposing keys retain the previous RESOLVED
 * direction, without restarting fresh-press cadence or cancelling the action. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include "../firmware/main/movement_actions.h"

enum { W=0x1a, A=0x04, S=0x16, D=0x07, SPACE=0x2c,
       E=0x08, ESC=0x29, F7=0x40, LCTRL=1 };
static bool has(const hid_input_state_t *in, uint8_t key)
{
    for (unsigned i = 0; i < HID_KEYS_MAX; ++i)
        if (in->keys[i] == key) return true;
    return false;
}
static hid_input_state_t step(movement_actions_t *e, hid_input_state_t physical,
                              int64_t ms)
{
    movement_actions_step(e, &physical, ms * 1000);
    return physical;
}
static void setup(movement_actions_t *e, uint8_t dirs, uint8_t socd, bool chord)
{
    movement_actions_init(e);
    native_action_loader_t v = e->loader;
    v.strafe_directions = dirs;
    v.strafe_chord = chord;
    v.socd_policy = socd;
    movement_actions_set_loader(e, &v);
}
int main(void)
{
    movement_actions_t e;
    hid_input_state_t p, o;

    /* Global neutral-on-conflict must not defeat the active strafe latch. */
    setup(&e, 8, 1, true);
    p = (hid_input_state_t){.keyboard_connected=true,
                            .keys={SPACE,A,E},.modifiers=LCTRL};
    o = step(&e,p,0);
    assert(e.active == MOVEMENT_ACTION_NEO_STRAFE && has(&o,A));
    assert(!has(&o,D) && !has(&o,W) && has(&o,E));
    assert(has(&o,SPACE) && (o.modifiers & LCTRL)); /* Chord passes through. */
    p.keys[3] = D;
    o = step(&e,p,12);
    assert(has(&o,A) && !has(&o,D) && has(&o,E));
    o = step(&e,p,40);
    assert(has(&o,A) && !has(&o,D));
    o = step(&e,p,42); /* Intentional 5ms key-up pulse, NOT a cancelled strafe. */
    assert(!has(&o,A) && !has(&o,D) && e.active == MOVEMENT_ACTION_NEO_STRAFE);
    o = step(&e,p,46); /* Opposing pair didn't reset cadence or switch A to D. */
    assert(has(&o,A) && !has(&o,D));
    p.keys[1] = 0; /* A released; D is the only horizontal request. */
    o = step(&e,p,47);
    assert(has(&o,D) && !has(&o,A));
    p.keys[1] = A; /* D+A keeps D until D is released. */
    o = step(&e,p,48);
    assert(has(&o,D) && !has(&o,A));
    p.keys[1] = 0; p.keys[3] = 0;
    o = step(&e,p,50);
    assert(!has(&o,A) && !has(&o,D) && e.active == MOVEMENT_ACTION_NEO_STRAFE);
    p.keys[1] = A; p.keys[3] = D; /* Both after neutral: previous D retained. */
    o = step(&e,p,52);
    assert(has(&o,D) && !has(&o,A));
    p.modifiers = 0;
    o = step(&e,p,54);
    assert(e.active == MOVEMENT_ACTION_NONE && !has(&o,A) && !has(&o,D));
    assert(has(&o,SPACE) && has(&o,E)); /* Generic neutral SOCD restored. */

    /* Eight-way diagonal combinations follow physical input and both axis
     * latches remain stable even with all four WASD keys simultaneously. */
    setup(&e,8,0,true);
    p = (hid_input_state_t){.keyboard_connected=true,.modifiers=LCTRL,
                            .keys={SPACE,W,A}};
    o = step(&e,p,0); assert(has(&o,W) && has(&o,A) && !has(&o,D));
    p.keys[3] = S;
    o = step(&e,p,9); assert(has(&o,W) && has(&o,A) && !has(&o,S));
    p.keys[4] = D;
    o = step(&e,p,12); assert(has(&o,W) && has(&o,A) && !has(&o,S) && !has(&o,D));
    p.keys[1] = 0;
    o = step(&e,p,13); assert(has(&o,S) && has(&o,A) && !has(&o,W));
    p.keys[2] = 0;
    o = step(&e,p,14); assert(has(&o,S) && has(&o,D) && !has(&o,A));
    p.keys[0] = 0;
    o = step(&e,p,15);
    assert(e.active == MOVEMENT_ACTION_NONE && has(&o,S) && has(&o,D));

    /* Both directions initially pressed with no history are neutral on that
     * axis; after an unambiguous choice they cannot cause a stop. */
    setup(&e,8,2,true);
    p = (hid_input_state_t){.keyboard_connected=true,.modifiers=LCTRL,
                            .keys={SPACE,A,D,W,S}};
    o = step(&e,p,0);
    assert(e.active==MOVEMENT_ACTION_NEO_STRAFE);
    assert(!has(&o,A) && !has(&o,D) && !has(&o,W) && !has(&o,S));
    p.keys[2] = 0; p.keys[4] = 0;
    o = step(&e,p,1); assert(has(&o,A) && has(&o,W));
    p.keys[2] = D; p.keys[4] = S;
    o = step(&e,p,2);
    assert(has(&o,A) && has(&o,W) && !has(&o,D) && !has(&o,S));

    /* Four-way mode picks the most recently requested cardinal axis. */
    setup(&e,4,0,true);
    p = (hid_input_state_t){.keyboard_connected=true,.modifiers=LCTRL,
                            .keys={SPACE,W}};
    o = step(&e,p,0); assert(has(&o,W) && !has(&o,A));
    p.keys[2] = A;
    o = step(&e,p,4); assert(has(&o,A) && !has(&o,W));
    o = step(&e,p,5); assert(has(&o,A) && !has(&o,W));
    p.keys[3] = D; /* A+D retains A despite a recent D press. */
    o = step(&e,p,6); assert(has(&o,A) && !has(&o,D));
    p.keys[2] = 0;
    o = step(&e,p,7); assert(has(&o,D) && !has(&o,W));
    p.keys[3] = 0;
    o = step(&e,p,8); assert(has(&o,W) && !has(&o,D));

    /* A conflicting opposite press must not steal the OTHER axis in
     * four-way mode: W is active, pressing D over A keeps W selected. */
    setup(&e,4,0,true);
    p = (hid_input_state_t){.keyboard_connected=true,.modifiers=LCTRL,
                             .keys={SPACE,A}};
    o = step(&e,p,0); assert(has(&o,A));
    p.keys[2] = W;
    o = step(&e,p,1); assert(has(&o,W) && !has(&o,A));
    p.keys[3] = D;  /* A+D conflict, last cardinal output remains W. */
    o = step(&e,p,2); assert(has(&o,W) && !has(&o,A) && !has(&o,D));

    /* Bound-key activation still works when the Ctrl+Space chord is off. */
    setup(&e,8,0,false);
    p = (hid_input_state_t){.keyboard_connected=true,.keys={F7,D}};
    o = step(&e,p,0); assert(has(&o,D) && !has(&o,F7));
    p.keys[0] = 0;
    o = step(&e,p,1); assert(e.active==MOVEMENT_ACTION_NONE && has(&o,D));

    /* Escape fails closed; physical input must be restored. */
    setup(&e,8,1,true);
    p = (hid_input_state_t){.keyboard_connected=true,.modifiers=LCTRL,
                            .keys={SPACE,A,ESC}};
    o = step(&e,p,0);
    assert(e.active == MOVEMENT_ACTION_NONE && has(&o,A) && has(&o,ESC));

    /* Global SOCD remains independent once the Strafer is inactive. */
    p.keys[1] = D; p.keys[2] = A; p.keys[3] = 0; p.modifiers = 0;
    o = step(&e,p,1); assert(!has(&o,A) && !has(&o,D));

    puts("steered strafe direction/cadence/conflict/cancel tests passed");
    return 0;
}
