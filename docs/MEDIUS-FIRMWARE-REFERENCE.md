# Medius firmware v3.5.1 — static reference inventory

Inspection date: 2026-12-27. The user supplied four Medius images to guide
ESP32-KK reliability and compatibility engineering. These third-party binaries
are **not** source files and are not linked into ESP32-KK. Do not flash these
binaries onto ESP32-KK's two-board wiring as a drop-in substitute.

| Image | Size (bytes) | SHA-256 |
|---|---:|---|
| medius_host.bin | 515424 | `947d946ab6a9e26d26fe576811a43d23dd65cd019dc08aa8c68b6a96f7f3726f` |
| medius_host-factory.bin | 2039808 | `8f1a2f390175566c8f582541de621f27edac0aa6439b330d88f8eb04cc0f30ad` |
| medius_device.bin | 557008 | `0bc41cee93d3f1e8d6cf5645bc02a20f511fd06e8f54ef5fd06e22cf7fa6cda5` |
| medius_device-factory.bin | 2039808 | `dd9bf4e4cf5680f0b98957e37fba3aa08b2240f940cca921f1fcd439cbd68e20` |

## Direct observations

Both application images have recognizable ESP-IDF application headers for
ESP32-S3, with project names `medius_host` and `medius_device`, app version
`3.5.1`, and ESP-IDF version `v6.1`. Factory bundles contain an apparent
partition table at offset `0x8000` (Espressif `AA50` entry marker) and the
corresponding application image at offset `0x10000`.

Selected **embedded text**, not verified runtime output:

- Host image: `pre-capture of configuration`, `report descriptors pushed`,
  `EP0 stopped answering ... re-enumerating`, `reports lost`,
  `tx drop ... queue full`, `link silent; trying ... baud`.
- Device image: `HID wDescriptorLength no longer equals the served report descriptor`,
  `descriptor patch refused`, `non-HID interface has an unrelayable endpoint`,
  `isochronous endpoint (presented but never fed)`,
  `config has an endpoint index >6`,
  `report descriptor larger than the ... capture cap`.
- Both images contain ESP-IDF watchdog and USB PHY error diagnostics.

Strings establish that those messages are present in the binary; they do
**not** independently establish reachability, successful USB enumeration, exact
protocol behavior, latency, feature parity, or the original C implementation.

## Design implications for ESP32-KK

A useful proxy must validate **the entire physical interface topology** before
advertising a compatibility claim. Capture budgets, endpoint availability,
control-request behavior, descriptor lengths, and attach/detach recovery are
architectural constraints, not cosmetic USB identity fields.

ESP32-KK now has a separately maintained, opt-in **two-HID-interface** USB
report proxy, validated descriptor snapshots, real physical Input reports,
Output/Feature SET_REPORT, bounded physical Feature/Output GET_REPORT, and
per-interface cached Input GET_REPORT. The implementation has explicit
64-byte report, 1024-byte descriptor, 180-ms control timeout, and 2-interface
limits. It does not clone vendor VID/PID, entire USB configuration graphs,
alternate settings, isochronous/bulk endpoints, or arbitrary vendor drivers.
All those limits still need physical compatibility testing.

The correct engineering direction is incremental, independently testable
compatibility with explicit rejection of unsupported devices. Expand only
against captured descriptors and real device acceptance tests, not fabricated
report responses or assumptions inferred from binary strings.

## Evidence boundary

This analysis is static metadata and string inspection of the four uploaded
images. No original Medius source or decompiler-reconstructed pseudocode was
copied. ESP32-KK builds and native tests are separate evidence; neither
validates Medius runtime behavior nor proves hardware-level parity.
