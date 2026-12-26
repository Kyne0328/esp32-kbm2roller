#pragma once
/* Aggregate physically connected USB HID sources with independent held states. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define HID_MERGE_KEYS 6
typedef struct {
    bool active, keyboard_present, mouse_present;
    uint8_t modifiers, keys[HID_MERGE_KEYS], mouse_buttons;
} hid_merge_source_t;
typedef struct {
    bool keyboard_present, mouse_present, key_limit_reached;
    uint8_t modifiers, keys[HID_MERGE_KEYS], mouse_buttons;
} hid_merge_result_t;
void hid_merge_sources(const hid_merge_source_t *sources, size_t count,
                       hid_merge_result_t *result);
