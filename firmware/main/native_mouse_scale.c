#include "native_mouse_scale.h"
#include <limits.h>
#include <stddef.h>

void native_mouse_scale_reset(native_mouse_scale_t *state)
{
    if (!state) return;
    state->x_remainder = state->y_remainder = 0;
}
static int32_t scale_axis(int32_t delta, uint16_t percent, int64_t *remainder)
{
    const int64_t total = (int64_t)delta * percent + *remainder;
    const int64_t scaled = total / 100;
    if (scaled > INT32_MAX) { *remainder = 0; return INT32_MAX; }
    if (scaled < INT32_MIN) { *remainder = 0; return INT32_MIN; }
    *remainder = total - scaled * 100;
    return (int32_t)scaled;
}
void native_mouse_scale_apply(native_mouse_scale_t *state, uint16_t x_percent,
                              uint16_t y_percent, int32_t *dx, int32_t *dy)
{
    if (!state || !dx || !dy) return;
    if (x_percent < 25 || x_percent > 400) x_percent = 100;
    if (y_percent < 25 || y_percent > 400) y_percent = 100;
    *dx = scale_axis(*dx, x_percent, &state->x_remainder);
    *dy = scale_axis(*dy, y_percent, &state->y_remainder);
}
