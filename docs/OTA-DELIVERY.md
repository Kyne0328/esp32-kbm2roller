# Physically authorized firmware OTA delivery (optional)

This update service is compiled only when `CONFIG_APP_OTA_DELIVERY=y` on the **s3pad** with dual OTA slots, an encrypted BLE config link, and an accessible physical confirmation button at `CONFIG_APP_OTA_CONFIRM_GPIO` (GPIO0 by default).

A real firmware image is transferred in sequential 16-byte chunks, written to the inactive OTA slot with ESP-IDF `esp_ota_begin/write/end`, SHA-256 verified over the exact transmitted image, bootloader image validated, and the next boot partition selected. The service never replaces the running partition. On abort/error/idle timeout it discards the incomplete image. After a successful transfer the operator must intentionally reboot or power-cycle the device to boot into the new slot. The existing postboot stability check confirms pending OTA images after three heartbeats, enabling rollback on boot failure.

**Physical authorization:** The user must hold the board's configured confirmation GPIO low when beginning a transfer. Merely having a BLE encryption session is insufficient: the current Just Works pairing does not independently authenticate the computer. For a production deployment, secure boot and signed-image enforcement should be enabled and proven in hardware. The uploader uses a SHA-256 digest for transfer integrity, not as a replacement for cryptographic firmware signing.

**Wire framing:** two GATT writable characteristics. Control is 20 bytes: version 1, operation 1 BEGIN + LE32 total image bytes; ops 2 and 3 +16-byte SHA-256 halves; op4 finalize; op5 abort; op6 requests a physical-authorized acknowledgment but does not automatically reboot. Data is LE32 absolute byte offset followed by 1..16 bytes. Status is a 20-byte read containing state, received size, errors, GPIO authorization, and target slot. All writes require encrypted BLE. The tool uses acknowledged writes and checked offsets.

Only **the pad ESP32** is updatable over this BLE service. The separate input-host board currently requires its ordinary supported serial flashing mechanism; this does not pretend to be a complete two-chip OTA deployment protocol. The optional OTA partition table is not installed by default.

## Updating the input-host ESP32-S3

The optional `s3inputota` build uses two OTA slots, a physically confirmed OTA receiver, and the reverse UART wire. The matching `s3padota2` build retains the pad BLE uploader and relays image chunks with per-chunk ACK over UART. In the Windows app select **Physical input host (two-wire OTA)**. Hold the **input board's** GPIO0 button when beginning; the input firmware independently checks that button. Each 16-byte BLE chunk is acknowledged by the remote writer before the desktop proceeds, and the input board validates SHA-256 and the ESP-IDF image before selecting its next boot slot. Restart that board deliberately when successful.

Both boards must first receive their optional dual-slot partition configuration using a wired maintenance flash. Upgrading from single-app to dual-slot cannot safely be done as an in-place OTA migration. Interrupted updates, UART retries and bootloader rollback require physical acceptance tests before production deployment.

## Image role enforcement

Both optional OTA builds embed a distinct role marker. The device writer scans all firmware bytes, including chunks that split the marker, and rejects images without the appropriate **pad** or **input-host** marker before updating the boot partition. The Windows uploader also checks the same marker and rejects cross-board images before transfer. This is an accidental cross-flash safeguard, not a cryptographic signature. Firmware signing/secure boot remains recommended for production.
