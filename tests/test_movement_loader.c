#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../firmware/main/movement_actions.h"

enum { A=0x04, C=0x06, D=0x07, E=0x08, S=0x16, W=0x1a,
       SPACE=0x2c, ESC=0x29, F7=0x40, F9=0x42, LCTRL=1 };
static bool has(const hid_input_state_t *s, uint8_t k)
{
    for (unsigned i=0;i<HID_KEYS_MAX;++i) if (s->keys[i]==k) return true;
    return false;
}
static hid_input_state_t at(movement_actions_t *m, hid_input_state_t p, int64_t us)
{
    movement_actions_step(m,&p,us);
    return p;
}
int main(void)
{
    movement_actions_t m;
    movement_actions_init(&m);
    native_action_loader_t v = m.loader;
    assert(native_action_loader_valid(&v));
    v.strafe_chord = 1;
    v.strafe_directions = 4;
    movement_actions_set_loader(&m,&v);
    hid_input_state_t p = {.keyboard_connected=true,.keys={W, SPACE},
                           .modifiers=LCTRL};
    hid_input_state_t o = at(&m,p,1000);
    assert(m.active==MOVEMENT_ACTION_NEO_STRAFE && has(&o,W));
    assert(has(&o,SPACE) && (o.modifiers & LCTRL));
    /* W stays selected across periods: no automatic directional loop. */
    o=at(&m,p,47000);
    assert(has(&o,W) && !has(&o,D));
    p.modifiers=0;
    o=at(&m,p,48000);
    assert(m.active==MOVEMENT_ACTION_NONE && has(&o,W) && has(&o,SPACE));
    p.modifiers=LCTRL; p.keys[1]=0;
    o=at(&m,p,49000);
    assert(m.active==MOVEMENT_ACTION_NONE && has(&o,W));
    /* No stale synthetic key on Escape. */
    p.keys[1]=SPACE; p.keys[2]=ESC;
    o=at(&m,p,50000);
    assert(m.active==MOVEMENT_ACTION_NONE && has(&o,ESC));

    /* 8-way diagonals are selected by physically held keys, not timed phases. */
    movement_actions_init(&m); v=m.loader; v.strafe_directions=8;
    movement_actions_set_loader(&m,&v);
    p=(hid_input_state_t){.keyboard_connected=true,.keys={F7,S}};
    o=at(&m,p,0); assert(has(&o,S) && !has(&o,W));
    p.keys[2]=D;
    o=at(&m,p,46000); assert(has(&o,S) && has(&o,D) && !has(&o,W));
    p.keys[0]=0;
    o=at(&m,p,47000); assert(has(&o,S) && has(&o,D));

    /* FPS-derived pulse + distinct release reports, with configurable C. */
    movement_actions_init(&m);
    v=m.loader; v.fps_target=140; v.jump_key=SPACE; v.crouch_key=C;
    v.jump_press_ms=2; v.crouch_press_ms=2;
    assert(native_action_loader_valid(&v));
    movement_actions_set_loader(&m,&v);
    p=(hid_input_state_t){.keyboard_connected=true,.keys={F9,W}};
    o=at(&m,p,0); assert(has(&o,SPACE) && has(&o,W) && !has(&o,C));
    p.keys[0]=0;
    o=at(&m,p,2000); assert(!has(&o,SPACE) && !has(&o,C));
    o=at(&m,p,7100); assert(!has(&o,C));
    o=at(&m,p,8000); assert(!has(&o,C) && !has(&o,SPACE));
    o=at(&m,p,10000); assert(has(&o,C) && !has(&o,SPACE));
    o=at(&m,p,12000); assert(!has(&o,C) && m.active==MOVEMENT_ACTION_NONE);

    /* Physical jump cannot be released by an action pulse. */
    movement_actions_init(&m); movement_actions_set_loader(&m,&v);
    p=(hid_input_state_t){.keyboard_connected=true,.keys={F9,SPACE}};
    o=at(&m,p,0); assert(has(&o,SPACE));
    p.keys[0]=SPACE; p.keys[1]=0;
    o=at(&m,p,10000); assert(has(&o,SPACE) && has(&o,C));

    /* Superglide trigger C and output C reuse is finite, not stuck. */
    movement_actions_init(&m); movement_actions_set_loader(&m,&v);
    uint8_t binds[MOVEMENT_ACTION_COUNT]={0};
    binds[MOVEMENT_ACTION_SUPERGLIDE-1]=C;
    movement_actions_set_bindings(&m,true,binds);
    p=(hid_input_state_t){.keyboard_connected=true,.keys={C}};
    o=at(&m,p,0); assert(has(&o,SPACE) && !has(&o,C));
    o=at(&m,p,10000); assert(has(&o,C) && !has(&o,SPACE));
    o=at(&m,p,12000); assert(!has(&o,C));
    p.keys[0]=0;
    o=at(&m,p,14000);
    assert(!has(&o,C));

    /* SOCD neutral, last-pressed, release restore; simultaneous tie neutral. */
    movement_actions_init(&m); v=m.loader; v.socd_policy=1;
    movement_actions_set_loader(&m,&v);
    p=(hid_input_state_t){.keyboard_connected=true,.keys={A,D,W,S,E}};
    o=at(&m,p,0); assert(!has(&o,A)&&!has(&o,D)&&!has(&o,W)&&!has(&o,S)&&has(&o,E));
    v.socd_policy=2;movement_actions_set_loader(&m,&v);
    o=at(&m,p,1000);assert(!has(&o,A)&&!has(&o,D));
    p.keys[1]=0; p.keys[3]=0;
    o=at(&m,p,2000);assert(has(&o,A)&&has(&o,W));
    p.keys[1]=D; p.keys[3]=S;
    o=at(&m,p,3000);assert(has(&o,D)&&has(&o,S)&&!has(&o,A)&&!has(&o,W));
    p.keys[1]=0; p.keys[3]=0;
    o=at(&m,p,4000);assert(has(&o,A)&&has(&o,W));
    /* Bad config cannot silently change a valid active profile. */
    v.fps_target=360; v.jump_press_ms=6;
    assert(!native_action_loader_valid(&v));
    puts("native action loader parity tests passed");
    return 0;
}
