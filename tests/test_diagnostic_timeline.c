#include <assert.h>
#include <string.h>
#include "diagnostic_timeline.h"

static hid_input_state_t key(uint8_t usage)
{
    hid_input_state_t p = {0};
    p.keys[0] = usage;
    return p;
}
int main(void)
{
    diag_timeline_t t;
    diag_timeline_init(&t);
    hid_input_state_t p = key(4), out = {0};
    assert(!diag_timeline_begin_replay(&t, 0, true));
    assert(diag_timeline_begin_capture(&t, 100));
    diag_timeline_record(&t, &p, 100);
    p = key(0);
    diag_timeline_record(&t, &p, 180);
    diag_timeline_stop_capture(&t, 200);
    assert(t.mode == DIAG_TIMELINE_READY && t.count == 3);
    assert(!diag_timeline_begin_replay(&t, 1000, false));
    assert(diag_timeline_begin_replay(&t, 1000, true));
    assert(diag_timeline_step(&t, 1000, false, true, &out) && out.keys[0] == 4);
    assert(diag_timeline_step(&t, 1040, false, true, &out) && out.keys[0] == 4);
    assert(diag_timeline_step(&t, 1080, false, true, &out) && out.keys[0] == 0);
    assert(diag_timeline_step(&t, 2100, false, true, &out) && out.keys[0] == 0);
    assert(diag_timeline_step(&t, 3100, false, true, &out) && t.mode == DIAG_TIMELINE_READY);
    assert(!diag_timeline_step(&t, 4100, false, true, &out));

    diag_timeline_init(&t);
    assert(diag_timeline_begin_capture(&t, 0));
    p = key(0); p.mouse_dx = 7;
    diag_timeline_record(&t, &p, 0);
    p.mouse_dx = 0;
    diag_timeline_record(&t, &p, 100);
    diag_timeline_stop_capture(&t, 200);
    assert(diag_timeline_begin_replay(&t, 1000, true));
    assert(diag_timeline_step(&t, 1000, false, true, &out) && out.mouse_dx == 7);
    assert(diag_timeline_step(&t, 1030, false, true, &out) && out.mouse_dx == 0);
    assert(diag_timeline_step(&t, 1080, true, true, &out) && out.mouse_dx == 0);
    assert(t.mode == DIAG_TIMELINE_READY);

    diag_timeline_init(&t);
    assert(diag_timeline_begin_capture(&t, 0));
    p = key(4);
    for (uint32_t i = 0; i < DIAG_TIMELINE_CAPACITY; ++i) {
        p.keys[0] = (i & 1) ? 4 : 5;
        diag_timeline_record(&t, &p, i * 1000);
    }
    assert(t.mode == DIAG_TIMELINE_READY && t.count == DIAG_TIMELINE_CAPACITY);
    assert(diag_timeline_physical_neutral(&(hid_input_state_t){0}));
    assert(!diag_timeline_physical_neutral(&p));
    diag_timeline_cancel(&t, true);
    assert(t.mode == DIAG_TIMELINE_EMPTY && !t.count);
    /* An emergency cancel must release held state before a fresh recording
     * or replay is allowed. */
    diag_timeline_init(&t);
    assert(diag_timeline_begin_capture(&t, 0));
    p = key(4);
    diag_timeline_record(&t, &p, 0);
    diag_timeline_stop_capture(&t, 3000);
    assert(diag_timeline_begin_replay(&t, 4000, true));
    assert(diag_timeline_step(&t, 4000, false, true, &out));
    assert(out.keys[0] == 4);
    diag_timeline_cancel(&t, false);
    assert(!diag_timeline_begin_capture(&t, 5000));
    assert(!diag_timeline_begin_replay(&t, 5000, true));
    assert(diag_timeline_step(&t, 5000, false, true, &out));
    assert(out.keys[0] == 0);
    assert(diag_timeline_begin_capture(&t, 5100));
    return 0;
}
