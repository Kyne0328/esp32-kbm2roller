#include <assert.h>
#include <stdio.h>
#include "../firmware/main/hid_input_merge.h"
int main(void)
{
    hid_merge_source_t inputs[3] = {0};
    hid_merge_result_t out;
    inputs[0].active = inputs[0].keyboard_present = inputs[0].mouse_present = true;
    inputs[0].keys[0] = 4; inputs[0].keys[1] = 5;
    inputs[0].modifiers = 2; inputs[0].mouse_buttons = 1;
    inputs[1].active = inputs[1].keyboard_present = inputs[1].mouse_present = true;
    inputs[1].keys[0] = 4; inputs[1].keys[1] = 7;
    inputs[1].mouse_buttons = 2;
    hid_merge_sources(inputs, 3, &out);
    assert(out.modifiers == 2 && out.mouse_buttons == 3);
    assert(out.keys[0] == 4 && out.keys[1] == 5 && out.keys[2] == 7);
    inputs[0].active = false;
    hid_merge_sources(inputs, 3, &out);
    assert(out.keys[0] == 4 && out.keys[1] == 7 && out.mouse_buttons == 2);
    inputs[2].active = inputs[2].keyboard_present = true;
    for (int i = 0; i < HID_MERGE_KEYS; i++) inputs[2].keys[i] = (uint8_t)(16 + i);
    hid_merge_sources(inputs, 3, &out);
    assert(out.key_limit_reached && out.keys[0] == 4);
    inputs[1].active = inputs[2].active = false;
    hid_merge_sources(inputs, 3, &out);
    assert(!out.keyboard_present && !out.mouse_present && !out.keys[0]);
    puts("physical HID source merge tests passed");
    return 0;
}
