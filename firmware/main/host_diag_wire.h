#pragma once
/* Metadata-only transport diagnostics, NOT HID event data or input commands. */
#include <limits.h>
#include <stdint.h>

typedef struct {
    uint8_t interfaces;
    uint16_t reports;
    uint16_t unhandled;
    uint16_t transfer_errors;
} host_diag_wire_t;

static inline uint16_t host_diag_limit(uint32_t value)
{
    return value > UINT16_MAX ? UINT16_MAX : (uint16_t)value;
}

static inline void host_diag_encode(uint8_t out[8], uint8_t interfaces,
                                    uint32_t reports, uint32_t unhandled,
                                    uint32_t errors)
{
    const uint16_t r = host_diag_limit(reports);
    const uint16_t u = host_diag_limit(unhandled);
    const uint16_t e = host_diag_limit(errors);
    out[0] = interfaces;
    out[1] = 0; /* Reserved for a future protocol version. */
    out[2] = (uint8_t)r; out[3] = (uint8_t)(r >> 8);
    out[4] = (uint8_t)u; out[5] = (uint8_t)(u >> 8);
    out[6] = (uint8_t)e; out[7] = (uint8_t)(e >> 8);
}

static inline host_diag_wire_t host_diag_decode(const uint8_t in[8])
{
    host_diag_wire_t data = {
        .interfaces = in[0],
        .reports = (uint16_t)in[2] | ((uint16_t)in[3] << 8),
        .unhandled = (uint16_t)in[4] | ((uint16_t)in[5] << 8),
        .transfer_errors = (uint16_t)in[6] | ((uint16_t)in[7] << 8),
    };
    return data;
}
