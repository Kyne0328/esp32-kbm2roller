#include "usb_identity.h"
#include <assert.h>
#include <string.h>

int main(void)
{
    usb_physical_identity_t a = {
        .valid = true, .address = 4, .iface = 0,
        .vid = 0x1234, .pid = 0x5678,
        .sub_class = 1, .protocol = 2,
        .manufacturer = "Attached Mouse Company",
        .product = "Mouse Model 2", .serial = "Real-Unit-002"
    };
    uint8_t packet[USB_IDENTITY_WIRE_MAX] = {0};
    uint16_t n = 0;
    assert(usb_identity_encode(&a, packet, &n));
    usb_physical_identity_t b = {0};
    assert(usb_identity_decode(packet, n, &b));
    assert(b.valid && b.vid == a.vid && b.pid == a.pid);
    assert(b.sub_class == a.sub_class && b.protocol == a.protocol);
    assert(!strcmp(b.manufacturer, a.manufacturer));
    assert(!strcmp(b.product, a.product));
    assert(!strcmp(b.serial, a.serial));

    usb_physical_identity_t ids[2] = {a, a};
    ids[1].iface = 1;
    bool present[2] = {true, true};
    uint8_t addrs[2] = {4, 4}, ifaces[2] = {0, 1};
    usb_physical_identity_t selected = {0};
    assert(usb_identity_select(ids, present, addrs, ifaces, &selected));
    assert(selected.pid == a.pid);
    addrs[1] = 5;
    assert(!usb_identity_select(ids, present, addrs, ifaces, &selected));
    addrs[1] = 4;
    ids[1].product[0] = 'X';
    assert(!usb_identity_select(ids, present, addrs, ifaces, &selected));
    present[1] = false;
    assert(usb_identity_select(ids, present, addrs, ifaces, &selected));
    present[0] = false;
    assert(!usb_identity_select(ids, present, addrs, ifaces, &selected));
    present[0] = true;
    ids[0].iface = 3;
    assert(!usb_identity_select(ids, present, addrs, ifaces, &selected));

    packet[0] = 1;
    assert(!usb_identity_decode(packet, n, &b));
    packet[0] = 2;
    assert(!usb_identity_decode(packet, n - 1, &b));
    packet[7] = 32;
    assert(!usb_identity_decode(packet, n, &b));
    a.product[0] = 1;
    assert(!usb_identity_encode(&a, packet, &n));
    a.product[0] = 'M';
    a.vid = 0;
    assert(!usb_identity_encode(&a, packet, &n));
    return 0;
}
