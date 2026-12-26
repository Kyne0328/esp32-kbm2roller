set(srcs "app_main.c")
# The GPIO and UART drivers are named EXPLICITLY rather than pulled in through the "driver"
# meta-component. On IDF 5.x "driver" still re-exported them, but IDF 6.x dropped that: a
# build there fails with "chip_link.c includes driver/uart.h, provided by esp_driver_uart".
# Both component names exist since 5.3, which is this project's floor (idf_component.yml).
set(reqs esp_hid nvs_flash esp_timer esp_driver_gpio esp_driver_uart)

# The BLE stack is only linked when a BLE role is on, so a USB-only build does not pay for
# NimBLE (~60 kB of heap and a lot of flash).
if(CONFIG_APP_ENABLE_HID_HOST OR CONFIG_APP_ENABLE_GAMEPAD OR CONFIG_APP_ROLE_FAKE_KEYBOARD OR
   CONFIG_APP_BLE_CONFIG)
    list(APPEND srcs "ble_stack.c")
    list(APPEND reqs bt)
endif()

if(CONFIG_APP_BLE_CONFIG)
    list(APPEND srcs "ble_config.c")
endif()
if(CONFIG_APP_OTA_DELIVERY OR CONFIG_APP_OTA_LINK_RX)
    list(APPEND srcs "ota_ble.c" "ota_image_role.c")
endif()

if(CONFIG_APP_ENABLE_HID_HOST)
    list(APPEND srcs "ble_hid_host.c")
endif()

if(CONFIG_APP_ENABLE_GAMEPAD)
    list(APPEND srcs "ble_gamepad.c")
endif()

# The shared input accumulator is the state source whenever ble_hid_host is not - i.e. in
# every USB build. ble_hid_host keeps its own copy for historical reasons.
if(NOT CONFIG_APP_ENABLE_HID_HOST)
    list(APPEND srcs "input_state.c" "hid_transition_queue.c")
endif()

if(CONFIG_APP_USB_PAD)
    list(APPEND srcs "usb_pad.c" "xinput_report.c" "input_trace.c" "input_trace_esp.c"
                      "native_mouse_scale.c")
    if(CONFIG_APP_USB_PASSTHROUGH)
        list(APPEND srcs "diagnostic_timeline.c" "diagnostic_timeline_esp.c")
    endif()
    if(CONFIG_APP_USB_PROXY)
        list(APPEND srcs "hid_descriptor_validate.c" "link_proxy_get.c")
    endif()
    # The shared input_state component already includes the native transition FIFO.
    list(APPEND reqs espressif__esp_tinyusb)
endif()

# The physical identity codec is shared by the HID input host and USB output pad.
if(CONFIG_APP_USB_PROXY)
    list(APPEND srcs "usb_identity.c")
endif()

if(CONFIG_APP_USB_HID_HOST)
    list(APPEND srcs "usb_hid_host.c" "hid_report_parser.c" "hid_input_merge.c"
                     "hid_descriptor_validate.c")
    list(APPEND reqs espressif__usb_host_hid usb)
endif()

# The glue between input and pad. The profile store is also used directly by the BLE
# configuration service, so it has a lifetime independent of the mapper task.
set(app_needs_profiles OFF)
if(NOT CONFIG_APP_GAMEPAD_SELFTEST)
    if(CONFIG_APP_USB_PAD OR
       (CONFIG_APP_ENABLE_GAMEPAD AND
        (CONFIG_APP_ENABLE_HID_HOST OR CONFIG_APP_USB_HID_HOST)))
        list(APPEND srcs "input_mapper.c" "input_curve.c" "input_spring.c"
                         "input_variation.c" "input_right_stick.c")
        if(CONFIG_APP_USB_PAD AND CONFIG_APP_USB_PASSTHROUGH AND CONFIG_APP_NATIVE_MOVEMENT_ACTIONS)
            list(APPEND srcs "movement_actions.c")
        endif()
        set(app_needs_profiles ON)
    endif()
endif()
if(CONFIG_APP_BLE_CONFIG)
    set(app_needs_profiles ON)
endif()
if(app_needs_profiles)
    list(APPEND srcs "bridge_profile.c")
endif()

if(CONFIG_APP_ROLE_FAKE_KEYBOARD)
    list(APPEND srcs "fake_keyboard.c")
endif()

# Inter-chip UART link: used by both the BLE split (ESP Thread BR board) and the USB split.
if(NOT CONFIG_APP_LINK_DISABLED)
    list(APPEND srcs "chip_link.c" "link_motion_backlog.c")
    if(CONFIG_APP_LINK_BACKCHANNEL)
        list(APPEND srcs "link_management.c")
    endif()
    if(CONFIG_APP_USB_PROXY)
        list(APPEND srcs "link_proxy_transport.c")
    endif()
endif()

idf_component_register(
    SRCS ${srcs}
    INCLUDE_DIRS "."
    REQUIRES ${reqs}
    PRIV_REQUIRES spi_flash esp_app_format app_update mbedtls
)
