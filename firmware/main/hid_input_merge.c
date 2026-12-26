#include "hid_input_merge.h"
#include <string.h>
static bool contains_key(const uint8_t keys[HID_MERGE_KEYS], uint8_t key)
{
    for (size_t i = 0; i < HID_MERGE_KEYS; i++) if (keys[i] == key) return true;
    return false;
}
void hid_merge_sources(const hid_merge_source_t *sources, size_t count,
                       hid_merge_result_t *result)
{
    if (!result) return;
    memset(result, 0, sizeof(*result));
    if (!sources) return;
    size_t next = 0;
    for (size_t i = 0; i < count; i++) {
        const hid_merge_source_t *src = &sources[i];
        if (!src->active) continue;
        if (src->keyboard_present) {
            result->keyboard_present = true;
            result->modifiers |= src->modifiers;
            for (size_t k = 0; k < HID_MERGE_KEYS; k++) {
                const uint8_t key = src->keys[k];
                if (!key || (key >= 1 && key <= 3) || contains_key(result->keys, key))
                    continue;
                if (next < HID_MERGE_KEYS) result->keys[next++] = key;
                else result->key_limit_reached = true;
            }
        }
        if (src->mouse_present) {
            result->mouse_present = true;
            result->mouse_buttons |= src->mouse_buttons;
        }
    }
}
