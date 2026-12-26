#pragma once
#include <stddef.h>
#include <stdint.h>
typedef enum {
    HID_DESCRIPTOR_VALID = 0,
    HID_DESCRIPTOR_EMPTY,
    HID_DESCRIPTOR_TRUNCATED,
    HID_DESCRIPTOR_UNBALANCED_COLLECTION,
    HID_DESCRIPTOR_GLOBAL_STACK,
    HID_DESCRIPTOR_REPORT_SIZE,
    HID_DESCRIPTOR_REPORT_TOO_LARGE,
    HID_DESCRIPTOR_REPORT_ID
} hid_descriptor_status_t;
/* A syntactic compatibility gate, not a claim that a vendor device is proxied. */
hid_descriptor_status_t hid_descriptor_validate(const uint8_t *descriptor, size_t len,
                                                 uint16_t max_report_bytes);
const char *hid_descriptor_status_name(hid_descriptor_status_t status);
