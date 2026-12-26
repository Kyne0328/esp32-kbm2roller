#include "diagnostic_timeline.h"
#include <string.h>

bool diag_timeline_physical_neutral(const hid_input_state_t *p)
{
    if (!p || p->modifiers || p->consumer_usage || p->mouse_buttons ||
        p->mouse_dx || p->mouse_dy || p->mouse_wheel) return false;
    for (unsigned i = 0; i < HID_KEYS_MAX; ++i)
        if (p->keys[i]) return false;
    return true;
}
void diag_timeline_init(diag_timeline_t *t)
{
    if (t) memset(t, 0, sizeof(*t));
}
bool diag_timeline_begin_capture(diag_timeline_t *t, int64_t now)
{
    /* A pending neutral report must reach USB before another capture can
     * clear it, otherwise a previous replay could leave keys held. */
    if (!t || t->mode == DIAG_TIMELINE_PLAYING ||
        t->release_pending || now < 0) return false;
    diag_timeline_init(t);
    t->mode = DIAG_TIMELINE_CAPTURING;
    t->capture_start_us = now;
    return true;
}
static void push_event(diag_timeline_t *t, const hid_input_state_t *state,
                       uint32_t offset)
{
    if (t->count >= DIAG_TIMELINE_CAPACITY) return;
    diag_timeline_event_t *next = &t->events[t->count++];
    next->offset_us = offset;
    next->state = *state;
    /* Presence doesn't influence replay ownership or state transitions. */
    next->state.keyboard_connected = true;
    next->state.mouse_connected = true;
}
void diag_timeline_stop_capture(diag_timeline_t *t, int64_t now)
{
    if (!t || t->mode != DIAG_TIMELINE_CAPTURING) return;
    if (t->count) {
        hid_input_state_t neutral = {0};
        uint32_t offset = t->events[t->count - 1].offset_us + 1000u;
        if (now > t->capture_start_us) {
            uint64_t latest = (uint64_t)(now - t->capture_start_us);
            if (latest < DIAG_TIMELINE_MAX_US && latest > offset)
                offset = (uint32_t)latest;
        }
        if (offset > DIAG_TIMELINE_MAX_US) offset = DIAG_TIMELINE_MAX_US;
        if (t->count == DIAG_TIMELINE_CAPACITY)
            --t->count; /* reserve one explicit final release */
        push_event(t, &neutral, offset);
    }
    t->mode = t->count > 1 ? DIAG_TIMELINE_READY : DIAG_TIMELINE_EMPTY;
}
void diag_timeline_record(diag_timeline_t *t, const hid_input_state_t *physical,
                          int64_t now)
{
    if (!t || !physical || t->mode != DIAG_TIMELINE_CAPTURING) return;
    if (now < t->capture_start_us ||
        (uint64_t)(now - t->capture_start_us) >= DIAG_TIMELINE_MAX_US ||
        t->count >= DIAG_TIMELINE_CAPACITY - 1) {
        diag_timeline_stop_capture(t, now);
        return;
    }
    const bool change = !t->have_last ||
        physical->modifiers != t->last_physical.modifiers ||
        memcmp(physical->keys, t->last_physical.keys, HID_KEYS_MAX) != 0 ||
        physical->consumer_usage != t->last_physical.consumer_usage ||
        physical->mouse_buttons != t->last_physical.mouse_buttons;
    if (change || physical->mouse_dx || physical->mouse_dy || physical->mouse_wheel)
        push_event(t, physical, (uint32_t)(now - t->capture_start_us));
    t->last_physical = *physical;
    t->have_last = true;
}
bool diag_timeline_begin_replay(diag_timeline_t *t, int64_t now,
                                bool physical_neutral)
{
    if (!t || t->mode != DIAG_TIMELINE_READY || t->count < 2 ||
        t->release_pending || !physical_neutral || now < 0) return false;
    t->mode = DIAG_TIMELINE_PLAYING;
    t->cursor = 0;
    t->replay_start_us = now;
    memset(&t->output, 0, sizeof(t->output));
    t->release_pending = false;
    return true;
}
void diag_timeline_cancel(diag_timeline_t *t, bool clear)
{
    if (!t) return;
    if (t->mode == DIAG_TIMELINE_PLAYING)
        t->release_pending = true;
    if (clear) {
        t->count = 0;
        t->mode = DIAG_TIMELINE_EMPTY;
    } else {
        t->mode = t->count > 1 ? DIAG_TIMELINE_READY : DIAG_TIMELINE_EMPTY;
    }
    ++t->cancelled;
}
bool diag_timeline_step(diag_timeline_t *t, int64_t now, bool physical_activity,
                        bool usb_ready, hid_input_state_t *out)
{
    if (!t || !out) return false;
    if (t->release_pending) {
        memset(out, 0, sizeof(*out));
        t->release_pending = false;
        return true;
    }
    if (t->mode != DIAG_TIMELINE_PLAYING) return false;
    if (!usb_ready || physical_activity || now < t->replay_start_us ||
        (uint64_t)(now - t->replay_start_us) > DIAG_TIMELINE_MAX_US + 1000000u) {
        diag_timeline_cancel(t, false);
        memset(out, 0, sizeof(*out));
        t->release_pending = false;
        return true;
    }
    if (t->cursor == t->count) {
        diag_timeline_cancel(t, false);
        memset(out, 0, sizeof(*out));
        t->release_pending = false;
        return true;
    }
    const diag_timeline_event_t *event = &t->events[t->cursor];
    if ((uint64_t)(now - t->replay_start_us) >= event->offset_us) {
        t->output = event->state;
        ++t->cursor;
        *out = t->output;
        return true;
    }
    /* Holding a state must never re-send its relative mouse motion. */
    *out = t->output;
    out->mouse_dx = out->mouse_dy = out->mouse_wheel = 0;
    return true;
}
