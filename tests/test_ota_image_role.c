#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../firmware/main/ota_image_role.h"
int main(void)
{
    ota_role_scanner_t r = {0};
    const char *needle = OTA_ROLE_PAD_MARKER;
    const unsigned n = (unsigned)strlen(needle);
    for (unsigned i = 0; i < n; i += 3) {
        unsigned chunk = n - i > 3 ? 3 : n - i;
        ota_role_scan(&r, (const uint8_t *)needle+i, chunk, needle);
    }
    assert(r.found);
    ota_role_scanner_t wrong = {0};
    ota_role_scan(&wrong, (const uint8_t *)needle, n, OTA_ROLE_INPUT_MARKER);
    assert(!wrong.found);
    ota_role_scanner_t crossed = {0};
    const char *text = "ESP32KK_OTA_PAD_ROLEXESP32KK_OTA_PAD_ROLE_V1";
    ota_role_scan(&crossed, (const uint8_t *)text, strlen(text),
                  OTA_ROLE_PAD_MARKER);
    assert(crossed.found);
    puts("OTA role marker streaming tests passed");
    return 0;
}
