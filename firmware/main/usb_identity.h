#pragma once
/* Conservative physical HID identity, sourced only from an attached device.
 * This does not emulate vendor USB interfaces, high-speed descriptors or
 * security peripherals. No arbitrary VID/PID override is accepted. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define USB_IDENTITY_NAME_SIZE 32u
#define USB_IDENTITY_WIRE_MAX 103u
#define USB_IDENTITY_SLOTS 2u

typedef struct {
    bool valid;
    uint8_t address;
    uint8_t iface;
    uint16_t vid;
    uint16_t pid;
    uint8_t sub_class, protocol;
    char manufacturer[USB_IDENTITY_NAME_SIZE];
    char product[USB_IDENTITY_NAME_SIZE];
    char serial[USB_IDENTITY_NAME_SIZE];
} usb_physical_identity_t;

/* The wire payload contains version, VID/PID and three length-prefixed
 * printable ASCII strings (a strict subset of USB strings). Source address
 * and interface come from the independently CRC-validated snapshot envelope. */
bool usb_identity_encode(const usb_physical_identity_t *id,
                         uint8_t out[USB_IDENTITY_WIRE_MAX], uint16_t *len);
bool usb_identity_decode(const uint8_t *bytes, size_t len,
                         usb_physical_identity_t *out);

/* Original identity is selectable only when EVERY exposed HID interface
 * belongs to the same connected physical USB device and metadata matches. */
bool usb_identity_select(const usb_physical_identity_t identities[USB_IDENTITY_SLOTS],
                         const bool present[USB_IDENTITY_SLOTS],
                         const uint8_t addresses[USB_IDENTITY_SLOTS],
                         const uint8_t ifaces[USB_IDENTITY_SLOTS],
                         usb_physical_identity_t *out);
