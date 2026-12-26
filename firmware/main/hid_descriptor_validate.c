#include "hid_descriptor_validate.h"
#include <stdbool.h>
#include <stdint.h>

typedef struct { uint32_t bits; uint32_t count; uint8_t report_id; } globals_t;

hid_descriptor_status_t hid_descriptor_validate(const uint8_t *data, size_t len,
                                                 uint16_t max_report_bytes)
{
    if (!data || len == 0) return HID_DESCRIPTOR_EMPTY;
    if (len > 4096 || max_report_bytes == 0) return HID_DESCRIPTOR_REPORT_TOO_LARGE;
    globals_t g = {0};
    globals_t saved[8];
    unsigned stack_depth = 0, collection_depth = 0;
    /* HID Input, Output and Feature each have separate sizes for the same Report ID. */
    /* Only Full-Speed bounded reports are accepted by our callers.
     * Sixteen-bit counters halve the stack use in the USB-host callback
     * compared with a 3 x 256 x uint32 table. */
    uint16_t report_bits[3][256] = {{0}};
    bool used_untagged_report = false;
    bool any_input = false;
    bool uses_ids = false;
    for (size_t i = 0; i < len;) {
        uint8_t prefix = data[i++];
        if (prefix == 0xfe) {
            if (len - i < 2) return HID_DESCRIPTOR_TRUNCATED;
            const uint8_t count = data[i];
            i += 2;
            if (len - i < count) return HID_DESCRIPTOR_TRUNCATED;
            i += count;
            continue;
        }
        unsigned n = prefix & 3u;
        if (n == 3) n = 4;
        if (len - i < n) return HID_DESCRIPTOR_TRUNCATED;
        uint32_t value = 0;
        for (unsigned j = 0; j < n; ++j) value |= (uint32_t)data[i + j] << (8*j);
        i += n;
        const unsigned type = (prefix >> 2) & 3u;
        const unsigned tag = (prefix >> 4) & 15u;
        if (type == 1) {
            switch (tag) {
            case 7: g.bits = value; break;
            case 9: g.count = value; break;
            case 8:
                if (value == 0 || value > 255) return HID_DESCRIPTOR_REPORT_ID;
                g.report_id = (uint8_t)value;
                uses_ids = true;
                break;
            case 10:
                if (stack_depth == 8) return HID_DESCRIPTOR_GLOBAL_STACK;
                saved[stack_depth++] = g;
                break;
            case 11:
                if (stack_depth == 0) return HID_DESCRIPTOR_GLOBAL_STACK;
                g = saved[--stack_depth];
                break;
            default: break;
            }
        } else if (type == 0) {
            if (tag == 10) {
                if (++collection_depth > 32) return HID_DESCRIPTOR_UNBALANCED_COLLECTION;
            } else if (tag == 12) {
                if (collection_depth == 0) return HID_DESCRIPTOR_UNBALANCED_COLLECTION;
                --collection_depth;
            } else if (tag == 8 || tag == 9 || tag == 11) {
                /* Both Input and Feature/Output layouts must fit bounded buffers.
                 * A report ID is one additional byte on the wire. */
                if (!g.bits || !g.count || g.bits > 32 || g.count > 2048)
                    return HID_DESCRIPTOR_REPORT_SIZE;
                const uint64_t total = (uint64_t)g.bits * g.count;
                const unsigned report_kind = tag == 8 ? 0u : tag == 9 ? 1u : 2u;
                uint16_t *bits = &report_bits[report_kind][g.report_id];
                if (total > (uint64_t)(UINT16_MAX - *bits))
                    return HID_DESCRIPTOR_REPORT_TOO_LARGE;
                *bits += (uint16_t)total;
                if (g.report_id == 0) used_untagged_report = true;
                const uint32_t bytes = ((uint32_t)*bits + 7u) / 8u +
                                       (uses_ids ? 1u : 0u);
                if (bytes > max_report_bytes) return HID_DESCRIPTOR_REPORT_TOO_LARGE;
                if (tag == 8) any_input = true;
            }
        }
    }
    if (collection_depth || stack_depth) return HID_DESCRIPTOR_UNBALANCED_COLLECTION;
    if (uses_ids && used_untagged_report) return HID_DESCRIPTOR_REPORT_ID;
    return any_input ? HID_DESCRIPTOR_VALID : HID_DESCRIPTOR_EMPTY;
}
const char *hid_descriptor_status_name(hid_descriptor_status_t status)
{
    switch (status) {
    case HID_DESCRIPTOR_VALID: return "valid descriptor";
    case HID_DESCRIPTOR_EMPTY: return "no input report";
    case HID_DESCRIPTOR_TRUNCATED: return "truncated HID item";
    case HID_DESCRIPTOR_UNBALANCED_COLLECTION: return "unbalanced HID collection";
    case HID_DESCRIPTOR_GLOBAL_STACK: return "invalid HID global push/pop";
    case HID_DESCRIPTOR_REPORT_SIZE: return "unsupported report size/count";
    case HID_DESCRIPTOR_REPORT_TOO_LARGE: return "HID report exceeds endpoint buffer";
    case HID_DESCRIPTOR_REPORT_ID: return "invalid report ID";
    default: return "unknown descriptor error";
    }
}
