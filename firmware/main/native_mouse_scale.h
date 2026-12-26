#pragma once
#include <stdint.h>
/* A fractional count per axis avoids losing slow relative motion. */
typedef struct { int64_t x_remainder, y_remainder; } native_mouse_scale_t;
void native_mouse_scale_reset(native_mouse_scale_t *state);
void native_mouse_scale_apply(native_mouse_scale_t *state, uint16_t x_percent,
                              uint16_t y_percent, int32_t *dx, int32_t *dy);
