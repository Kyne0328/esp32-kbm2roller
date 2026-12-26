#include <assert.h>
#include <stdio.h>
#include "../firmware/main/hid_mouse_report.h"
int main(void)
{
    uint8_t report[6] = {0};
    hid_mouse_sent_t sent = hid_mouse_encode16(0x11, 40000, -40000, -200, report);
    assert(sent.dx == INT16_MAX && sent.dy == INT16_MIN && sent.wheel == INT8_MIN);
    assert(report[0] == 0x11 && report[1] == 0xFF && report[2] == 0x7F);
    assert(report[3] == 0x00 && report[4] == 0x80 && report[5] == 0x80);
    const int32_t rest = 40000 - sent.dx;
    sent = hid_mouse_encode16(0, rest, 0, 0, report);
    assert(sent.dx == rest && report[1] == (uint8_t)rest);
    sent = hid_mouse_encode16(0, -1, -2, 1, report);
    assert(report[1] == 0xFF && report[2] == 0xFF);
    assert(report[3] == 0xFE && report[4] == 0xFF && report[5] == 1);
    puts("16-bit HID relative mouse codec tests passed");
    return 0;
}
