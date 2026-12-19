# Spec 002: M1 — DIRCON Protocol Core (`lib/dircon`)

- **Status:** Implemented
- **Milestone:** M1 (DIRCON Protocol Core)
- **Related Plan:** [Plan 002 — Implement M1 DIRCON Protocol Core](../plans/002-dircon-protocol-core.md)
- **Related ADRs:** [ADR 0001 — Platform and Architecture](../adr/0001-platform-and-architecture.md)

## 1. Problem & Goal

BikeBridge exposes bridged BLE cycling equipment (prioritizing a **Tacx Neo 2T** smart trainer via FTMS `0x1826` / CPS `0x1818` + a **Wahoo** Heart Rate strap via HRS `0x180D`, tested primarily against **Zwift**) to training apps over Wi-Fi using **Wahoo Direct Connect (DIRCON / WFTNP)**.

Milestone M1 builds the complete, hardware-independent **DIRCON wire protocol core** in `lib/dircon/` so that:
1. Binary framing, streaming TCP reassembly, 128-bit UUID conversion, characteristic permission enforcement, server request dispatch, and mDNS TXT formatting are 100% deterministic and verified on the host via `pio test -e native`.
2. Zero ESP32/Arduino dependencies or dynamic heap allocations exist inside `lib/dircon/`, keeping ESP32-C3 RAM predictable under concurrent Wi-Fi + NimBLE + LVGL.
3. M2 (Wi-Fi + mDNS + TCP:36866 server) and M3 (NimBLE BLE Central bridge) can plug directly into `dircon::Session` and `dircon::GattTable` without duplicating protocol logic.

## 2. Scope

### In Scope
- **128-bit UUID utilities (`dircon/uuid.h`):** Fixed 16-byte big-endian (left-to-right wire order) `Uuid128`, Bluetooth SIG Base UUID (`0000XXXX-0000-1000-8000-00805F9B34FB`) helpers, 16-bit round-trip conversion, string formatting (`1826` and `00001826-...`), and well-known cycling service/characteristic constants (FTMS, CPS, HRS, CSCS, DIS, BAS).
- **Wire frame codec & streaming decoder (`dircon/protocol.h`, `protocol.cpp`):**
  - 6-byte header encode/decode (`Version`, `MessageId`, `SeqNum`, `RespCode`, big-endian `Length`).
  - `ResponseCode` (`0x00`..`0x07`) and DIRCON characteristic property bitflags (`kRead = 0x01`, `kWrite = 0x02`, `kNotify = 0x04`, `kIndicate = 0x08`) plus a `FromBleGattProperties(uint8_t)` converter.
  - Stateful fixed-buffer `FrameDecoder` handling partial TCP chunks, back-to-back coalesced frames, oversized payload rejection, and invalid version detection.
  - Typed payload encoders/decoders for all 6 DIRCON operations (`0x01`..`0x06`) plus error responses.
- **Virtual GATT service/characteristic registry (`dircon/gatt_table.h`, `gatt_table.cpp`):** Fixed-capacity table storing services, characteristics, DIRCON property masks, and cached read values (e.g., FTMS Feature, Device Information, Battery Level).
- **DIRCON server session dispatcher (`dircon/session.h`, `session.cpp`):** Processes incoming DIRCON requests against a `GattTable`, enforces characteristic properties, tracks per-session notification subscriptions, invokes optional read/write/notify hooks (for M2 mock trainer and M3 BLE forwarding), and builds response and unsolicited `0x06` notification frames.
- **mDNS TXT metadata formatter (`dircon/mdns_format.h`, `mdns_format.cpp`):** Formats `ble-service-uuids` (short 16-bit or full 128-bit mode) and `mac-address` (`AA-BB-CC-DD-EE-FF`) into caller-provided buffers.
- **Comprehensive Unity host unit tests** under `test/test_native/`.

### Out of Scope
- Wi-Fi, `ESPmDNS`, TCP sockets, and `WiFiServer` (Milestone M2).
- NimBLE scanning/GATT client logic and BLE cycling payload parsing (Milestone M3).
- LVGL UI screens beyond the existing smoke test (Milestone M4).

## 3. Functional Requirements

### Wire Protocol Contract (Verified Against WFTNP / QDomyos-Zwift)

- **FR-1 (Header Format):** Every DIRCON frame starts with a 6-byte header:
  - Byte `0`: `version` (`0x01`)
  - Byte `1`: `message_id` (`0x01` Discover Services, `0x02` Discover Characteristics, `0x03` Read, `0x04` Write, `0x05` Enable Notifications, `0x06` Unsolicited Notification)
  - Byte `2`: `sequence_number` (`uint8_t`; echoed from request to response; `0x00` for unsolicited `0x06` notifications)
  - Byte `3`: `response_code` (`0x00` in requests; `0x00`..`0x07` in responses)
  - Bytes `4..5`: `payload_length` (`uint16_t`, big-endian / network byte order)
- **FR-2 (Response Codes):**
  - `0x00` `kSuccess` (also request code)
  - `0x01` `kUnknownMessageType`
  - `0x02` `kUnexpectedError`
  - `0x03` `kServiceNotFound`
  - `0x04` `kCharacteristicNotFound`
  - `0x05` `kCharacteristicOperationNotSupported`
  - `0x06` `kCharacteristicWriteFailed`
  - `0x07` `kUnknownProtocol`
  - All non-zero error responses MUST have `payload_length = 0` (6-byte header only) and echo the request `message_id` and `sequence_number`.
- **FR-3 (UUID Byte Order):** All UUIDs in DIRCON payloads are 16 raw bytes in standard left-to-right (big-endian) order (NOT BLE little-endian). Standard 16-bit SIG UUID `0xXXXX` encodes as `00 00 XX XX 00 00 10 00 80 00 00 80 5F 9B 34 FB`.
- **FR-4 (DIRCON Characteristic Properties):** `Discover Characteristics` encodes each characteristic property byte using DIRCON flags (`0x01` READ, `0x02` WRITE, `0x04` NOTIFY, `0x08` INDICATE) — NOT raw BLE GATT property flags (`0x02`/`0x08`/`0x10`/`0x20`). Provide `FromBleGattProperties(uint8_t)` to prevent cross-layer bitmask mistakes.
- **FR-5 (Payload Formats):**
  - `0x01` Discover Services: Req `0` B; Resp `16 * N` B (`N` service UUIDs).
  - `0x02` Discover Characteristics: Req `16` B (`service_uuid`); Resp `16 + 17 * N` B (`service_uuid` + `N` × `[char_uuid(16) + props(1)]`), or `kServiceNotFound`.
  - `0x03` Read Characteristic: Req `16` B (`char_uuid`); Resp `16 + M` B (`char_uuid` + value bytes), or `kCharacteristicNotFound` / `kCharacteristicOperationNotSupported`.
  - `0x04` Write Characteristic: Req `16 + M` B (`char_uuid` + value bytes); Resp `16 + R` B (`char_uuid` + optional immediate response bytes, `R = 0` by default), or `kCharacteristicNotFound` / `kCharacteristicOperationNotSupported` / `kCharacteristicWriteFailed`.
  - `0x05` Enable Characteristic Notifications: Req `17` B (`char_uuid` + 1-byte flag `0` disable / non-zero enable); Resp `16` B (`char_uuid`), or `kCharacteristicNotFound` / `kCharacteristicOperationNotSupported` (requires `kNotify` or `kIndicate`).
  - `0x06` Unsolicited Characteristic Notification: `seq = 0`, `resp = 0`, payload `16 + M` B (`char_uuid` + value bytes). Sent only if the characteristic is subscribed on that session.
- **FR-6 (Streaming TCP Framing):** `FrameDecoder` must reassemble frames split across arbitrary byte boundaries (including 1-byte-at-a-time feeds), extract multiple concatenated frames from a single buffer, reject frames exceeding `kMaxPayloadBytes` (default `512` B), and report framing errors cleanly without crashing or leaking memory.
- **FR-7 (mDNS TXT Helpers):** Format `ble-service-uuids` from a `GattTable` (supporting both short 16-bit `1826,180d` and full 128-bit `00001826-...` modes) and format a 6-byte MAC address as `AA-BB-CC-DD-EE-FF`.

## 4. Non-Functional & Hardware Constraints

- **Zero Dynamic Allocation:** No `std::vector`, `std::string`, `new`, or `Arduino String` in `lib/dircon/`. All buffers, tables, and subscription lists use fixed `std::array` capacities.
- **RAM Budget:**
  - `FrameDecoder` internal buffer: ~530 B (`kHeaderSizeBytes + kMaxPayloadBytes`, with `kMaxPayloadBytes = 512`).
  - `GattTable` (`kMaxServices = 8`, `kMaxCharacteristics = 32`, `kMaxCharValueBytes = 64`): ~3.2 KB total (ample headroom for combined Tacx Neo 2T FTMS/CPS/DIS + Wahoo HRS/BAS characteristics).
  - `Session`: < 128 B (subscription bitset/array over `kMaxCharacteristics`).
  - Total static footprint for `lib/dircon` runtime objects: **< 4.5 KB RAM**.
- **Host-Test Isolation:** Zero `#include <Arduino.h>` or ESP-IDF headers anywhere in `lib/dircon/`.
- **Clean Warnings:** Compiles with zero warnings under `-std=gnu++17 -Wall -Wextra` on both host (`native`) and ESP32-C3 (`esp32-2424s012c`).

## 5. Interfaces & Data Contracts

Public headers under `lib/dircon/include/dircon/`:

1. `dircon/uuid.h`:
   - `struct Uuid128` (`std::array<uint8_t, 16> bytes`, `FromUuid16(uint16_t)`, `IsBluetoothSigBase()`, `TryToUuid16()`, `FormatShort16()`, `FormatFull()`, `operator==` / `operator!=`)
   - `namespace uuids` (well-known 16-bit & 128-bit cycling constants: `kServiceFtms`, `kServiceCps`, `kServiceHrs`, `kServiceCscs`, `kServiceDis`, `kServiceBas`, plus Tacx Neo 2T / Wahoo HR characteristics: `kCharFtmsFeature`, `kCharIndoorBikeData`, `kCharTrainingStatus`, `kCharSupportedResistanceRange`, `kCharSupportedPowerRange`, `kCharFtmsControlPoint`, `kCharFtmsStatus`, `kCharCyclingPowerMeasurement`, `kCharCyclingPowerFeature`, `kCharSensorLocation`, `kCharHeartRateMeasurement`, `kCharBodySensorLocation`, `kCharBatteryLevel`, and DIS strings)
2. `dircon/protocol.h`:
   - `enum class MessageId : uint8_t`, `enum class ResponseCode : uint8_t`
   - `namespace char_prop` (`kRead = 0x01`, `kWrite = 0x02`, `kNotify = 0x04`, `kIndicate = 0x08`, `FromBleGattProperties(uint8_t)`)
   - `struct FrameHeader`, `struct ByteSpan` / `ConstByteSpan` (lightweight C++17 non-owning span: `const uint8_t* data; std::size_t size;`)
   - `struct DecodedFrame` (`FrameHeader header; ConstByteSpan payload;`)
   - `class FrameDecoder` (`Reset()`, `Push(ConstByteSpan)`, `NextFrame(DecodedFrame&)`) returning `DecodeStatus` (`kOk`, `kIncomplete`, `kPayloadTooLarge`, `kBufferOverflow`)
   - Encode helpers writing into `ByteSpan out` and returning encoded byte count (`0` on insufficient buffer).
3. `dircon/gatt_table.h`:
   - `struct CharacteristicEntry`, `struct ServiceEntry`, `class GattTable` (`AddService`, `AddCharacteristic`, `FindService`, `FindCharacteristic`, `SetCharacteristicValue`, `Clear`, `ServiceCount`, `CharacteristicCount`)
4. `dircon/session.h`:
   - `struct SessionCallbacks` (optional `on_read`, `on_write`, `on_notify_change` function pointers + `void* user_ctx`, avoiding `std::function` heap allocations)
   - `class Session` (`Reset()`, `HandleFrame(const DecodedFrame&, ByteSpan response_out)`, `BuildNotification(const Uuid128&, ConstByteSpan value, ByteSpan out)`, `IsSubscribed(const Uuid128&)`)
5. `dircon/mdns_format.h`:
   - `enum class MdnsUuidFormat { kShort16Bit, kFull128Bit }`
   - `FormatBleServiceUuids(const GattTable&, MdnsUuidFormat, char* out, std::size_t out_cap)`
   - `FormatMacAddress(const std::array<uint8_t, 6>& mac, char* out, std::size_t out_cap)`

## 6. Acceptance Criteria

- [x] AC-1: `Uuid128` round-trips 16-bit SIG UUIDs to exact big-endian 16-byte wire format and distinguishes non-SIG 128-bit UUIDs.
- [x] AC-2: `FrameDecoder` accurately decodes single frames, 1-byte-chunked frames, back-to-back coalesced frames, and cleanly rejects oversized payloads.
- [x] AC-3: `Session` produces byte-exact responses for all 6 DIRCON message types (`0x01`..`0x06`), all error codes (`kUnknownProtocol`, `kUnknownMessageType`, `kServiceNotFound`, `kCharacteristicNotFound`, `kCharacteristicOperationNotSupported`, `kCharacteristicWriteFailed`, `kUnexpectedError`), and filters `0x06` notifications by subscription state.
- [x] AC-4: `FromBleGattProperties` accurately converts BLE GATT flags (`0x02`/`0x04`/`0x08`/`0x10`/`0x20`) into DIRCON flags (`0x01`/`0x02`/`0x04`/`0x08`).
- [x] AC-5: `mdns_format` formats `ble-service-uuids` (e.g. `"1826,180d"` and full 128-bit) and `mac-address` (`"AA-BB-CC-DD-EE-FF"`) with buffer-overflow safety.
- [x] AC-6: `pio test -e native` passes all unit tests with 0 failures, and `pio run -e esp32-2424s012c` builds cleanly with zero warnings.
- [x] AC-7: [docs/PROTOCOL_NOTES.md](../PROTOCOL_NOTES.md) is updated with the verified DIRCON response codes, characteristic property bitmask, and payload layouts.

## 7. Resolved Questions

- [x] **mDNS `ble-service-uuids` default format for Zwift:** Support both `MdnsUuidFormat::kShort16Bit` (`1826,180d`) and `MdnsUuidFormat::kFull128Bit`, defaulting to short 16-bit for M2 Zwift testing.
- [x] **Unknown message ID `0x07`:** Returns `kUnknownMessageType` (`0x01`) per the WFTNP spec.
