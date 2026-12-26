#include <assert.h>
#include <limits.h>
#include <stdint.h>
#include "native_mouse_scale.h"
int main(void)
{
    native_mouse_scale_t state = {0};
    int32_t x = 17, y = -13;
    native_mouse_scale_apply(&state, 100, 100, &x, &y);
    assert(x == 17 && y == -13 && !state.x_remainder && !state.y_remainder);
    native_mouse_scale_reset(&state);
    x = 1; y = -1;
    native_mouse_scale_apply(&state, 50, 200, &x, &y);
    assert(x == 0 && y == -2 && state.x_remainder == 50);
    x = 1; y = 0;
    native_mouse_scale_apply(&state, 50, 200, &x, &y);
    assert(x == 1 && y == 0 && !state.x_remainder);
    native_mouse_scale_reset(&state);
    x = -1; y = 0;
    native_mouse_scale_apply(&state, 25, 100, &x, &y);
    assert(x == 0 && state.x_remainder == -25);
    x = -3;
    native_mouse_scale_apply(&state, 25, 100, &x, &y);
    assert(x == -1 && state.x_remainder == 0);
    native_mouse_scale_reset(&state);
    x = INT32_MAX; y = INT32_MIN;
    native_mouse_scale_apply(&state, 400, 400, &x, &y);
    assert(x == INT32_MAX && y == INT32_MIN && !state.x_remainder && !state.y_remainder);
    native_mouse_scale_reset(&state);
    x = 5; y = 7;
    native_mouse_scale_apply(&state, 0, 999, &x, &y);
    assert(x == 5 && y == 7);
    return 0;
}
