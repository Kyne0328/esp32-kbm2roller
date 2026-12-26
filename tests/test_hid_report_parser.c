#include <assert.h>
#include <stdint.h>
#include <stdio.h>

#include "../firmware/main/hid_report_parser.h"

static const uint8_t keyboard_desc[] = {
    0x05,0x01, 0x09,0x06, 0xA1,0x01,
    0x05,0x07, 0x19,0xE0, 0x29,0xE7, 0x15,0x00, 0x25,0x01,
    0x75,0x01, 0x95,0x08, 0x81,0x02,
    0x95,0x01, 0x75,0x08, 0x81,0x01,
    0x95,0x06, 0x75,0x08, 0x15,0x00, 0x25,0x65,
    0x05,0x07, 0x19,0x00, 0x29,0x65, 0x81,0x00,
    0xC0
};

static const uint8_t mouse_desc[] = {
    0x05,0x01, 0x09,0x02, 0xA1,0x01, 0x85,0x02,
    0x09,0x01, 0xA1,0x00,
    0x05,0x09, 0x19,0x01, 0x29,0x05, 0x15,0x00, 0x25,0x01,
    0x95,0x05, 0x75,0x01, 0x81,0x02,
    0x95,0x01, 0x75,0x03, 0x81,0x01,
    0x05,0x01, 0x09,0x30, 0x09,0x31, 0x09,0x38,
    0x15,0x81, 0x25,0x7F, 0x75,0x08, 0x95,0x03, 0x81,0x06,
    0xC0, 0xC0
};

int main(void)
{
    hid_report_layout_t layout;
    assert(hid_report_layout_parse(keyboard_desc, sizeof(keyboard_desc), &layout));
    assert(layout.keyboard_count == 1);

    const uint8_t kr[] = {0x03,0x00,0x04,0x05,0,0,0,0};
    uint8_t mods = 0, keys[6] = {0};
    assert(hid_report_decode_keyboard(&layout, kr, sizeof(kr), &mods, keys));
    assert(mods == 0x03);
    assert(keys[0] == 0x04 && keys[1] == 0x05);

    assert(hid_report_layout_parse(mouse_desc, sizeof(mouse_desc), &layout));
    assert(layout.mouse_count == 1);
    const uint8_t mr[] = {0x02,0x11,0x05,0xFD,0x01};
    uint8_t buttons = 0;
    int32_t dx = 0, dy = 0, wheel = 0;
    assert(hid_report_decode_mouse(&layout, mr, sizeof(mr), &buttons, &dx, &dy, &wheel));
    assert((buttons & 0x11) == 0x11);
    assert(dx == 5);
    assert(dy == -3);
    assert(wheel == 1);

    /* Invalid boot reports must not publish a key release or overwrite the caller. */
    const uint8_t boot_ok[] = {0x02, 0, 0x1a, 0x07, 0, 0, 0, 0};
    uint8_t boot_mods = 0, boot_keys[HID_PARSED_MAX_KEYS] = {0};
    assert(hid_report_decode_boot_keyboard(boot_ok, sizeof(boot_ok),
                                           &boot_mods, boot_keys));
    assert(boot_mods == 0x02 && boot_keys[0] == 0x1a && boot_keys[1] == 0x07);
    const uint8_t boot_rollover[] = {0x00, 0, 0x01, 0x1a, 0, 0, 0, 0};
    assert(!hid_report_decode_boot_keyboard(boot_rollover, sizeof(boot_rollover),
                                            &boot_mods, boot_keys));
    assert(!hid_report_decode_boot_keyboard(boot_ok, 4, &boot_mods, boot_keys));
    assert(boot_mods == 0x02 && boot_keys[0] == 0x1a && boot_keys[1] == 0x07);

    /* Report-mode keyboard must not zero existing keys on truncated/error frames. */
    assert(hid_report_layout_parse(keyboard_desc, sizeof(keyboard_desc), &layout));
    mods = 0x7f;
    keys[0] = 0x1a;
    assert(!hid_report_decode_keyboard(&layout, kr, 3, &mods, keys));
    assert(mods == 0x7f && keys[0] == 0x1a);
    const uint8_t kr_rollover[] = {0, 0, 0x01, 0x05, 0, 0, 0, 0};
    assert(!hid_report_decode_keyboard(&layout, kr_rollover,
                                       sizeof(kr_rollover), &mods, keys));
    assert(mods == 0x7f && keys[0] == 0x1a);

    /* A truncated mouse report is rejected without fabricating a release. */
    assert(hid_report_layout_parse(mouse_desc, sizeof(mouse_desc), &layout));
    buttons = 0x11;
    dx = 111;
    dy = 222;
    wheel = 333;
    assert(!hid_report_decode_mouse(&layout, mr, 3, &buttons, &dx, &dy, &wheel));
    assert(buttons == 0x11 && dx == 111 && dy == 222 && wheel == 333);

    const uint8_t nkro_desc[] = {
        0x05,0x01, 0x09,0x06, 0xA1,0x01, 0x85,0x07,
        0x05,0x07, 0x19,0xE0, 0x29,0xE7, 0x15,0x00, 0x25,0x01,
        0x75,0x01, 0x95,0x08, 0x81,0x02,
        0x05,0x07, 0x19,0x04, 0x29,0x0B, 0x15,0x00, 0x25,0x01,
        0x75,0x01, 0x95,0x08, 0x81,0x02, 0xC0
    };
    assert(hid_report_layout_parse(nkro_desc, sizeof(nkro_desc), &layout));
    assert(layout.keyboard_count == 1 && layout.keyboards[0].bitmap_valid);
    const uint8_t nkro[] = {7, 0x02, 0x11};
    assert(hid_report_decode_keyboard(&layout, nkro, sizeof(nkro), &mods, keys));
    assert(mods == 2 && keys[0] == 4 && keys[1] == 8);
    assert(!hid_report_decode_keyboard(&layout, nkro, 2, &mods, keys));
    assert(keys[0] == 4);
    const uint8_t overflow_keys[] = {7, 0, 0xff};
    assert(!hid_report_decode_keyboard(&layout, overflow_keys,
                                       sizeof(overflow_keys), &mods, keys));
    assert(keys[0] == 4);
    puts("hid_report_parser tests passed");
    return 0;
}
