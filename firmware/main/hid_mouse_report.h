#pragma once
/* Standards-compliant native HID relative mouse payload, signed 16-bit X/Y.
 * Report ID (2) is prepended by TinyUSB, not by this encoder. */
#include <limits.h>
#include <stdint.h>

typedef struct {
    int16_t dx;
    int16_t dy;
    int8_t wheel;
} hid_mouse_sent_t;

static inline int16_t hid_mouse_limit_axis(int32_t value)
{
    if (value > INT16_MAX) return INT16_MAX;
    if (value < INT16_MIN) return INT16_MIN;
    return (int16_t)value;
}

static inline int8_t hid_mouse_limit_wheel(int32_t value)
{
    if (value > INT8_MAX) return INT8_MAX;
    if (value < INT8_MIN) return INT8_MIN;
    return (int8_t)value;
}

/* Subtract this emitted motion from the backlog only after USB accepted the report. */
static inline hid_mouse_sent_t hid_mouse_encode16(uint8_t buttons, int32_t dx, int32_t dy,
                                                  int32_t wheel, uint8_t report[6])
{
    const hid_mouse_sent_t sent = {
        .dx = hid_mouse_limit_axis(dx),
        .dy = hid_mouse_limit_axis(dy),
        .wheel = hid_mouse_limit_wheel(wheel),
    };
    report[0] = buttons;
    report[1] = (uint8_t)sent.dx;
    report[2] = (uint8_t)((uint16_t)sent.dx >> 8);
    report[3] = (uint8_t)sent.dy;
    report[4] = (uint8_t)((uint16_t)sent.dy >> 8);
    report[5] = (uint8_t)sent.wheel;
    return sent;
}
