#include "usb_identity.h"
#include <string.h>

static bool usable_id(const usb_physical_identity_t *id)
{
    return id && id->vid != 0 && id->pid != 0 &&
           id->vid != UINT16_MAX && id->pid != UINT16_MAX;
}
static bool field_length(const char text[USB_IDENTITY_NAME_SIZE], uint8_t *length)
{
    unsigned i = 0;
    for (; i < USB_IDENTITY_NAME_SIZE; ++i) {
        const unsigned char c = (unsigned char)text[i];
        if (!c) {
            *length = (uint8_t)i;
            return true;
        }
        if (c < 0x20 || c > 0x7e) return false;
    }
    return false; /* Strings must fit and be NUL terminated. */
}
bool usb_identity_encode(const usb_physical_identity_t *id,
                         uint8_t out[USB_IDENTITY_WIRE_MAX], uint16_t *len)
{
    if (!usable_id(id) || !out || !len) return false;
    const char *fields[3] = {id->manufacturer, id->product, id->serial};
    uint8_t lengths[3] = {0};
    for (unsigned i = 0; i < 3; ++i)
        if (!field_length(fields[i], &lengths[i])) return false;
    size_t pos = 0;
    out[pos++] = 2;
    out[pos++] = (uint8_t)id->vid;
    out[pos++] = (uint8_t)(id->vid >> 8);
    out[pos++] = (uint8_t)id->pid;
    out[pos++] = (uint8_t)(id->pid >> 8);
    out[pos++] = id->sub_class;
    out[pos++] = id->protocol;
    for (unsigned i = 0; i < 3; ++i) {
        out[pos++] = lengths[i];
        memcpy(out + pos, fields[i], lengths[i]);
        pos += lengths[i];
    }
    *len = (uint16_t)pos;
    return pos <= USB_IDENTITY_WIRE_MAX;
}
bool usb_identity_decode(const uint8_t *data, size_t len,
                         usb_physical_identity_t *out)
{
    if (!data || !out || len < 10 || len > USB_IDENTITY_WIRE_MAX ||
        data[0] != 2) return false;
    usb_physical_identity_t temp = {0};
    temp.vid = (uint16_t)data[1] | (uint16_t)data[2] << 8;
    temp.pid = (uint16_t)data[3] | (uint16_t)data[4] << 8;
    temp.sub_class = data[5];
    temp.protocol = data[6];
    if (!usable_id(&temp)) return false;
    char *fields[3] = {temp.manufacturer, temp.product, temp.serial};
    size_t pos = 7;
    for (unsigned i = 0; i < 3; ++i) {
        if (pos >= len) return false;
        const unsigned n = data[pos++];
        if (n >= USB_IDENTITY_NAME_SIZE || n > len - pos) return false;
        for (unsigned j = 0; j < n; ++j)
            if (data[pos + j] < 0x20 || data[pos + j] > 0x7e) return false;
        memcpy(fields[i], data + pos, n);
        fields[i][n] = 0;
        pos += n;
    }
    if (pos != len) return false;
    temp.valid = true;
    *out = temp;
    return true;
}
bool usb_identity_select(const usb_physical_identity_t identities[USB_IDENTITY_SLOTS],
                         const bool present[USB_IDENTITY_SLOTS],
                         const uint8_t addresses[USB_IDENTITY_SLOTS],
                         const uint8_t ifaces[USB_IDENTITY_SLOTS],
                         usb_physical_identity_t *out)
{
    if (!identities || !present || !addresses || !ifaces || !out) return false;
    const usb_physical_identity_t *first = NULL;
    for (unsigned i = 0; i < USB_IDENTITY_SLOTS; ++i) {
        if (!present[i]) continue;
        const usb_physical_identity_t *cur = &identities[i];
        if (!cur->valid || !usable_id(cur) ||
            cur->address != addresses[i] || cur->iface != ifaces[i])
            return false;
        if (!first) {
            first = cur;
        } else if (cur->address != first->address ||
                   cur->vid != first->vid || cur->pid != first->pid ||
                   strcmp(cur->manufacturer, first->manufacturer) ||
                   strcmp(cur->product, first->product) ||
                   strcmp(cur->serial, first->serial)) {
            return false;
        }
    }
    if (!first) return false;
    *out = *first;
    return true;
}
