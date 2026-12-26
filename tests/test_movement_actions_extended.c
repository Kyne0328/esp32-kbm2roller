#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../firmware/main/movement_actions.h"
#define A 0x04
#define C 0x06
#define D 0x07
#define E 0x08
#define G 0x0a
#define N 0x11
#define S 0x16
#define W 0x1a
#define SPACE 0x2c
static bool has(const hid_input_state_t *s, uint8_t k) {
    for (unsigned i=0;i<HID_KEYS_MAX;i++) if(s->keys[i]==k) return true;
    return false;
}
static hid_input_state_t tick(movement_actions_t *e, hid_input_state_t p, int ms) {
    movement_actions_step(e,&p,(int64_t)ms*1000);
    return p;
}
int main(void) {
    movement_actions_t e;
    movement_actions_init(&e);
    const uint8_t binds[MOVEMENT_ACTION_COUNT] = {
        0x81,0x80,0x1d,C,0x1b,0x14,0x17,0x19,0x05,E,N,0x09,G
    };
    movement_actions_set_bindings(&e,true,binds);
    hid_input_state_t p={.keyboard_connected=true,.mouse_connected=true,.keys={C}};
    hid_input_state_t o=tick(&e,p,0);
    assert(has(&o,SPACE) && !has(&o,C));
    p.keys[0]=0;
    o=tick(&e,p,9);
    assert(o.modifiers & 1);
    o=tick(&e,p,60);
    assert(e.active==MOVEMENT_ACTION_NONE);
    /* Tap still needs physical A/D even with Mouse5 as trigger. */
    movement_actions_init(&e);
    movement_actions_set_bindings(&e,true,binds);
    p=(hid_input_state_t){.keyboard_connected=true,.mouse_connected=true,.mouse_buttons=0x10};
    o=tick(&e,p,0); assert(!has(&o,W));
    p.keys[0]=A;
    o=tick(&e,p,1); assert(has(&o,W) && has(&o,A));
    /* A->D bridge emits distinct intermediates, and ends once. */
    movement_actions_init(&e);
    movement_actions_set_bindings(&e,true,binds);
    p=(hid_input_state_t){.keyboard_connected=true,.keys={0x14}};
    o=tick(&e,p,0); assert(has(&o,A) && !has(&o,0x14));
    o=tick(&e,p,70); assert(has(&o,W));
    o=tick(&e,p,176); assert(e.active==MOVEMENT_ACTION_NONE);
    /* Turbo interact repeats E edges, not a permanently held key. */
    movement_actions_init(&e);
    movement_actions_set_bindings(&e,true,binds);
    p=(hid_input_state_t){.keyboard_connected=true,.keys={E}};
    o=tick(&e,p,0); assert(has(&o,E));
    o=tick(&e,p,30); assert(!has(&o,E));
    o=tick(&e,p,100); assert(has(&o,E));
    p.keys[0]=0;
    o=tick(&e,p,130); assert(!has(&o,E));
    /* Inspect is distinct and does not synthesize movement. */
    movement_actions_init(&e);
    movement_actions_set_bindings(&e,true,binds);
    p=(hid_input_state_t){.keyboard_connected=true,.keys={N}};
    o=tick(&e,p,0); assert(has(&o,N));
    o=tick(&e,p,50); assert(!has(&o,N));
    /* Contextual armour helper requires an actual mouse. */
    movement_actions_init(&e);
    movement_actions_set_bindings(&e,true,binds);
    p=(hid_input_state_t){.keyboard_connected=true,.mouse_connected=true,.keys={G}};
    o=tick(&e,p,0); assert(has(&o,E) && !has(&o,G));
    p.keys[0]=0;
    o=tick(&e,p,75); assert(o.mouse_buttons & 1u);
    o=tick(&e,p,150); assert(e.active==MOVEMENT_ACTION_NONE);
    /* Simultaneous actions fail closed. */
    movement_actions_init(&e);
    movement_actions_set_bindings(&e,true,binds);
    p=(hid_input_state_t){.keyboard_connected=true,.keys={C,E}};
    o=tick(&e,p,0);
    assert(e.active==MOVEMENT_ACTION_NONE && !has(&o,SPACE) && !has(&o,E));
    puts("extended movement actions passed");
    return 0;
}
