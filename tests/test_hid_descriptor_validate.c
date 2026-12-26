#include <assert.h>
#include <stdio.h>
#include "../firmware/main/hid_descriptor_validate.h"
int main(void)
{
    const uint8_t keyboard[] = {
        0x05, 0x01, 0x09, 0x06, 0xA1, 0x01,
        0x75, 0x08, 0x95, 0x06, 0x81, 0x00,
        0xC0
    };
    assert(hid_descriptor_validate(keyboard, sizeof(keyboard), 128) ==
           HID_DESCRIPTOR_VALID);
    assert(hid_descriptor_validate(keyboard, sizeof(keyboard)-1, 128) ==
           HID_DESCRIPTOR_UNBALANCED_COLLECTION);
    const uint8_t truncated[] = {0x05};
    assert(hid_descriptor_validate(truncated, sizeof(truncated), 128) ==
           HID_DESCRIPTOR_TRUNCATED);
    const uint8_t badpop[] = {0xB4, 0x75, 0x08, 0x95, 0x01, 0x81, 0x00};
    assert(hid_descriptor_validate(badpop, sizeof(badpop), 128) ==
           HID_DESCRIPTOR_GLOBAL_STACK);
    const uint8_t oversized[] = {0x75,0x08, 0x96,0x01,0x01, 0x81,0x00};
    assert(hid_descriptor_validate(oversized, sizeof(oversized), 128) ==
           HID_DESCRIPTOR_REPORT_TOO_LARGE);
    const uint8_t invalid_id[] = {0x85,0x00,0x75,0x08,0x95,0x01,0x81,0x00};
    assert(hid_descriptor_validate(invalid_id, sizeof(invalid_id), 128) ==
           HID_DESCRIPTOR_REPORT_ID);
    /* An HID device may have a full-sized 64-byte Input report AND a separate
     * 64-byte Output report using the same ID. Their sizes are independent. */
    const uint8_t bidirectional[] = {
        0xA1,0x01, 0x85,0x01,
        0x75,0x08, 0x95,0x3f, 0x81,0x02,
        0x75,0x08, 0x95,0x3f, 0x91,0x02,
        0x75,0x08, 0x95,0x3f, 0xB1,0x02,
        0xC0
    };
    assert(hid_descriptor_validate(bidirectional, sizeof(bidirectional), 64) ==
           HID_DESCRIPTOR_VALID);
    const uint8_t input_too_large[] = {
        0xA1,0x01, 0x85,0x01,
        0x75,0x08, 0x95,0x3f, 0x81,0x02,
        0x75,0x08, 0x95,0x01, 0x81,0x02,
        0xC0
    };
    assert(hid_descriptor_validate(input_too_large, sizeof(input_too_large), 64) ==
           HID_DESCRIPTOR_REPORT_TOO_LARGE);
    const uint8_t untagged_then_tagged[] = {
        0x75,0x08, 0x95,0x01, 0x81,0x02,
        0x85,0x01, 0x81,0x02
    };
    assert(hid_descriptor_validate(untagged_then_tagged,
                                   sizeof(untagged_then_tagged), 64) ==
           HID_DESCRIPTOR_REPORT_ID);
    const uint8_t noinput[] = {0x75,0x08,0x95,0x01,0x91,0x02};
    assert(hid_descriptor_validate(noinput, sizeof(noinput), 128) ==
           HID_DESCRIPTOR_EMPTY);
    puts("HID descriptor compatibility gate tests passed");
    return 0;
}
