# Optional OTA partition layout and rollback

The existing 4 MiB **single-app** default remains unchanged. The optional
`firmware/partitions-ota-4mb.csv` has NVS, PHY, OTA metadata, and two
0x1D0000-byte slots. It is not automatically enabled on either ESP32.

Before using it: run
`python3 scripts/validate_ota_partition.py firmware/partitions-ota-4mb.csv --app <build>/hid_gamepad_bridge.bin`.
Use a **maintenance flash**, preserve NVS backup and UART ROM flashing access,
and configure `CONFIG_PARTITION_TABLE_CUSTOM=y`,
`CONFIG_PARTITION_TABLE_CUSTOM_FILENAME="partitions-ota-4mb.csv"`,
`CONFIG_PARTITION_TABLE_SINGLE_APP_LARGE=n`, and
`CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE=y`.

When rollback is enabled, firmware confirms pending images only after
boot and three 5-second heartbeats. This only confirms basic boot stability,
not compatibility with a keyboard, USB hub, or Windows.

**Still required for production:** an authenticated update transport,
interrupted-update stress tests, physical recovery validation, and image
signature/rollback policy. Do not flash this table to devices with saved data
without a full maintenance backup and migration plan.
