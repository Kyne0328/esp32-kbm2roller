#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HID_PARSED_MAX_REPORTS 4
#define HID_PARSED_MAX_BUTTONS 8
#define HID_PARSED_MAX_KEYS 6
#define HID_PARSED_MAX_CONSUMER_KEYS 8

typedef struct {
    bool valid;
    uint16_t bit_offset;
    uint8_t bit_size;
    int32_t logical_min;
} hid_parsed_field_t;

typedef struct {
    bool valid;
    uint8_t report_id;
    hid_parsed_field_t modifiers[8];
    bool key_array_valid;
    bool bitmap_valid;
    uint16_t bitmap_offset;
    uint16_t bitmap_first_usage;
    uint16_t bitmap_count;
    uint16_t key_array_offset;
    uint8_t key_size;
    uint8_t key_count;
} hid_parsed_keyboard_t;

typedef struct {
    bool valid;
    uint8_t report_id;
    hid_parsed_field_t buttons[HID_PARSED_MAX_BUTTONS];
    hid_parsed_field_t x;
    hid_parsed_field_t y;
    hid_parsed_field_t wheel;
} hid_parsed_mouse_t;

typedef struct {
    bool valid;
    uint8_t report_id;
    hid_parsed_field_t array;
    hid_parsed_field_t bits[HID_PARSED_MAX_CONSUMER_KEYS];
    uint16_t usages[HID_PARSED_MAX_CONSUMER_KEYS];
    uint8_t bit_count;
} hid_parsed_consumer_t;

typedef struct {
    hid_parsed_keyboard_t keyboards[HID_PARSED_MAX_REPORTS];
    hid_parsed_mouse_t mice[HID_PARSED_MAX_REPORTS];
    hid_parsed_consumer_t consumers[HID_PARSED_MAX_REPORTS];
    uint8_t keyboard_count;
    uint8_t mouse_count;
    uint8_t consumer_count;
} hid_report_layout_t;

bool hid_report_layout_parse(const uint8_t *desc, size_t len, hid_report_layout_t *out);

/* Boot keyboard: reject short/error-rollover frames without changing held state. */
bool hid_report_decode_boot_keyboard(const uint8_t *report, size_t len,
                                     uint8_t *modifiers, uint8_t keys[HID_PARSED_MAX_KEYS]);

bool hid_report_decode_keyboard(const hid_report_layout_t *layout, const uint8_t *report,
                                size_t len, uint8_t *modifiers,
                                uint8_t keys[HID_PARSED_MAX_KEYS]);

bool hid_report_decode_mouse(const hid_report_layout_t *layout, const uint8_t *report,
                             size_t len, uint8_t *buttons, int32_t *dx, int32_t *dy,
                             int32_t *wheel);

/* Standard HID Consumer Control array or simple 1-bit-per-usage media keys. */
bool hid_report_decode_consumer(const hid_report_layout_t *layout, const uint8_t *report,
                                size_t len, uint16_t *usage);

#ifdef __cplusplus
}
#endif
