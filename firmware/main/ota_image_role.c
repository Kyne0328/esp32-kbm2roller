#include "ota_image_role.h"
#include <string.h>
void ota_role_scan(ota_role_scanner_t *state, const uint8_t *bytes,
                   size_t length, const char *marker)
{
    if (!state || !bytes || !marker || state->found) return;
    const size_t n = strlen(marker);
    if (!n || n > OTA_ROLE_MAX_MARKER) return;
    uint8_t prefix[OTA_ROLE_MAX_MARKER] = {0};
    for (size_t i = 1, j = 0; i < n; ++i) {
        while (j && marker[i] != marker[j]) j = prefix[j-1];
        if (marker[i] == marker[j]) ++j;
        prefix[i] = (uint8_t)j;
    }
    size_t matched = state->matched < n ? state->matched : 0;
    for (size_t i = 0; i < length; ++i) {
        while (matched && bytes[i] != (uint8_t)marker[matched])
            matched = prefix[matched - 1];
        if (bytes[i] == (uint8_t)marker[matched]) ++matched;
        if (matched == n) {
            state->found = true;
            matched = prefix[matched - 1];
            break;
        }
    }
    state->matched = (uint8_t)matched;
}
