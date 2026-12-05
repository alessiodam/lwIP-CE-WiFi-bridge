# Changelog

All notable changes to this project are documented in this file. The format
follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and the
project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

## [2.2.2] - 2026-12-05

### Changed

- Recognize ML-KEM-512 ACM opcodes and return the normal unsupported-operation
  response so lwIP-CE can fall back to local decapsulation.

## [2.2.1] - 2026-12-05

### Changed

- Allow bounded oversized ACM control frames for PQ crypto requests while
  keeping ordinary network frames within the Ethernet MTU. The current
  firmware does not implement ML-KEM or ML-DSA, so those requests fall back
  to local calculation on lwIP-CE.

## [2.2.0] - 2026-12-01

### Added

- Service mode: the bridge opens its own WPA2 network, `lwip-bridge-XXXX`
  with a new random password each time, while it keeps bridging the
  calculator. Its web page shows status, live logs and a packet capture, and
  installs firmware updates. The lwIP-CE app starts it with the new
  `CTL_OP_SERVICE` control request, and the serial console with `service on`.
- Firmware updates over Wi-Fi, with rollback to the previous image when a new
  one resets within 30 seconds of its first start.

### Changed

- The flash now holds two app slots for updates. Moving to this version needs
  one USB flash of the merged image; saved Wi-Fi networks are kept.

## [2.1.0] - 2026-12-01

### Removed

- ESP32-P4 support. The firmware now targets only the ESP32-S3 bridge board.

## [2.0.0] - 2026-11-24

### Changed

- Frames to and from the calculator carry a 2-byte big-endian length prefix,
  so hosts whose ACM drivers merge or split USB transfers (macOS) can find
  frame boundaries. Calculators need an lwIP-CE build with matching framing.

## [1.1.0] - 2026-11-23

### Added

- Crypto offload for ECDSA P-384 signature checks and SHA-384/SHA-512 hashing.

## [1.0.1] - 2026-10-27

### Fixed

- The firmware builds from a standalone clone placed next to an lwIP-CE
  checkout, not only from lwIP-CE's `wifi_bridge` submodule.

## [1.0.0] - 2026-10-27

### Added

- Wi-Fi bridge firmware for ESP32-S3 and ESP32-P4 boards, split out of
  [lwIP-CE](https://github.com/cagscalclabs/lwip-ce).
- Bridge board hardware: KiCad project, fabrication files and enclosure.

[Unreleased]: https://github.com/alessiodam/lwIP-CE-WiFi-bridge/compare/v2.2.0...HEAD
[2.2.0]: https://github.com/alessiodam/lwIP-CE-WiFi-bridge/compare/v2.1.0...v2.2.0
[2.1.0]: https://github.com/alessiodam/lwIP-CE-WiFi-bridge/compare/v2.0.0...v2.1.0
[2.0.0]: https://github.com/alessiodam/lwIP-CE-WiFi-bridge/compare/v1.1.0...v2.0.0
[1.1.0]: https://github.com/alessiodam/lwIP-CE-WiFi-bridge/compare/v1.0.1...v1.1.0
[1.0.1]: https://github.com/alessiodam/lwIP-CE-WiFi-bridge/compare/v1.0.0...v1.0.1
[1.0.0]: https://github.com/alessiodam/lwIP-CE-WiFi-bridge/releases/tag/v1.0.0
