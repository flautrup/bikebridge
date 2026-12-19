# Plan 002: Implement M1 — DIRCON Protocol Core (`lib/dircon`)

- **Status:** Done
- **Spec:** [Spec 002 — M1 DIRCON Protocol Core](../specs/002-dircon-protocol-core.md)
- **ADRs:** [ADR 0001 — Platform and Architecture](../adr/0001-platform-and-architecture.md)
- **Target Branch / Milestone:** M1

## 1. Summary

Implement the complete, pure-C++17, zero-dynamic-allocation Wahoo Direct Connect (DIRCON / WFTNP) protocol library under `lib/dircon/`, backed by comprehensive Unity host unit tests in `test/test_native/`.

Architecture boundaries:
- **Pure C++ (`lib/dircon/`):** All UUID handling, binary header/payload framing, streaming TCP frame reassembly, virtual GATT service/characteristic registry, DIRCON server request dispatcher (`Session`), and mDNS TXT formatters. Zero `Arduino.h` or ESP-IDF includes.
- **Host Unit Tests (`test/test_native/`):** Byte-level golden packet tests, streaming chunk boundary tests, permission/error-code tests, notification subscription tests, and mDNS formatting tests.
- **ESP32 Firmware (`src/`):** Untouched in M1 beyond verifying clean compilation of `lib/dircon` on `esp32-2424s012c` (TCP/mDNS integration happens in M2).

## 2. Architecture & File Changes

| File | Layer (`lib` / `src` / `test` / `docs`) | Purpose |
| :--- | :--- | :--- |
| `lib/dircon/include/dircon/uuid.h` | Pure C++ (`lib`) | `Uuid128` 16-byte wire-order type, SIG Base UUID conversion, string formatting, cycling UUID constants |
| `lib/dircon/src/uuid.cpp` | Pure C++ (`lib`) | `Uuid128` formatting and conversion implementation |
| `lib/dircon/include/dircon/protocol.h` | Pure C++ (`lib`) | `MessageId`, `ResponseCode`, DIRCON `char_prop` + `FromBleGattProperties`, `ByteSpan`/`ConstByteSpan`, `FrameHeader`, `FrameDecoder`, frame/payload encoders & decoders |
| `lib/dircon/src/protocol.cpp` | Pure C++ (`lib`) | Header/payload binary codec and fixed-buffer streaming `FrameDecoder` |
| `lib/dircon/include/dircon/gatt_table.h` | Pure C++ (`lib`) | Fixed-capacity virtual GATT table (`GattTable`, `ServiceEntry`, `CharacteristicEntry`) |
| `lib/dircon/src/gatt_table.cpp` | Pure C++ (`lib`) | Service/characteristic registration, lookup, and cached read value updates |
| `lib/dircon/include/dircon/session.h` | Pure C++ (`lib`) | `Session` DIRCON request dispatcher, subscription state, optional C-style callbacks, `BuildNotification` |
| `lib/dircon/src/session.cpp` | Pure C++ (`lib`) | Request validation, permission enforcement, error responses, notification framing |
| `lib/dircon/include/dircon/mdns_format.h` | Pure C++ (`lib`) | `FormatBleServiceUuids` and `FormatMacAddress` declarations |
| `lib/dircon/src/mdns_format.cpp` | Pure C++ (`lib`) | Overflow-safe TXT record formatting helpers |
| `test/test_native/test_dircon_uuid.cpp` | Unit tests | Tests for `Uuid128` SIG base encoding, non-SIG 128-bit UUIDs, short/full formatting |
| `test/test_native/test_dircon_protocol.cpp` | Unit tests | Tests for header codec, `FromBleGattProperties`, streaming `FrameDecoder` (partial, coalesced, oversized), payload codecs |
| `test/test_native/test_dircon_session.cpp` | Unit tests | End-to-end `GattTable` + `Session` tests (Discover Services/Characteristics, Read/Write, Enable/Disable Notify, `0x06` notifications, all error codes, callbacks, mDNS TXT formatting) |
| `test/test_native/test_smoke.cpp` | Unit tests | Register/invoke the new test suites cleanly (or split into Unity test runner) |
| `docs/PROTOCOL_NOTES.md` | Docs | Document verified DIRCON response codes, `0x01`/`0x02`/`0x04`/`0x08` property flags, and exact payload layouts |

## 3. Resource Budget Check

- **New dependencies:** None (C++17 standard headers `<array>`, `<cstdint>`, `<cstddef>`, `<cstring>`, `<cstdio>` only).
- **Estimated RAM / Flash impact:**
  - Static RAM when instantiated in M2: `GattTable` (~3.2 KB with `kMaxCharacteristics = 32` for combined Tacx Neo 2T + Wahoo HR services) + `FrameDecoder` (~530 B) + `Session` (< 128 B) ≈ **~3.9 KB total** (zero heap allocations).
  - Flash: ~4–8 KB of compiled code once linked in M2.

## 4. Tasks

- [x] **Task 1: Implement `Uuid128` and cycling UUID constants**
  - Files: `lib/dircon/include/dircon/uuid.h`, `lib/dircon/src/uuid.cpp`, `test/test_native/test_dircon_uuid.cpp`
  - Changes: Implement 16-byte wire-order `Uuid128`, `FromUuid16(uint16_t)`, `IsBluetoothSigBase()`, `TryToUuid16(uint16_t& out)`, `FormatShort16`, `FormatFull`, and cycling constants (FTMS `0x1826`, CPS `0x1818`, HRS `0x180D`, CSCS `0x1816`, DIS `0x180A`, BAS `0x180F`, and key FTMS/HRS characteristics).
  - Tests: Verify exact 16-byte layout for `0x1826` (`00 00 18 26 00 00 10 00 80 00 00 80 5F 9B 34 FB`), non-SIG 128-bit rejection from `TryToUuid16`, and string formatting with exact/short buffers; run `pio test -e native`.

- [x] **Task 2: Implement binary frame codec, property flags, and streaming `FrameDecoder`**
  - Files: `lib/dircon/include/dircon/protocol.h`, `lib/dircon/src/protocol.cpp`, `test/test_native/test_dircon_protocol.cpp`
  - Changes: Add `ResponseCode`, `char_prop` (`kRead=0x01`, `kWrite=0x02`, `kNotify=0x04`, `kIndicate=0x08`), `FromBleGattProperties`, `ByteSpan`/`ConstByteSpan`, header encode/decode, typed payload encoders, and fixed-buffer streaming `FrameDecoder`.
  - Tests: Test golden byte vectors for headers/payloads, 1-byte incremental feeding, split header + split payload, back-to-back coalesced frames, oversized payload error, buffer-too-small encode guard, and BLE-to-DIRCON property conversion; run `pio test -e native`.

- [x] **Task 3: Implement fixed-capacity `GattTable` and DIRCON `Session` dispatcher**
  - Files: `lib/dircon/include/dircon/gatt_table.h`, `lib/dircon/src/gatt_table.cpp`, `lib/dircon/include/dircon/session.h`, `lib/dircon/src/session.cpp`, `test/test_native/test_dircon_session.cpp`
  - Changes: Implement `GattTable` (add/lookup services and characteristics, store/update cached values, capacity enforcement) and `Session` (handle `0x01`..`0x05`, enforce protocol version `0x01`, echo sequence numbers, enforce `kRead`/`kWrite`/`kNotify|kIndicate`, invoke callbacks, track per-characteristic notification subscriptions, and encode `0x06` notifications).
  - Tests: Simulate a full Zwift-style FTMS (`0x1826`) + HRS (`0x180D`) discovery, read, write, subscribe, notify, unsubscribe, and error-path flow (unknown version `0x07`, unknown msg `0x01`, missing service `0x03`, missing characteristic `0x04`, unsupported op `0x05`, write callback failure `0x06`, malformed payload `0x02`); run `pio test -e native`.

- [x] **Task 4: Implement mDNS TXT metadata formatters**
  - Files: `lib/dircon/include/dircon/mdns_format.h`, `lib/dircon/src/mdns_format.cpp`, `test/test_native/test_dircon_session.cpp`
  - Changes: Implement `FormatBleServiceUuids` (`kShort16Bit` -> `"1826,180d"`, `kFull128Bit` -> `"00001826-...,0000180D-..."`, handling custom 128-bit UUIDs gracefully) and `FormatMacAddress` (`"AA-BB-CC-DD-EE-FF"`).
  - Tests: Verify empty table, FTMS+HRS short and full formatting, custom 128-bit service formatting, MAC address formatting, and small-buffer failure handling; run `pio test -e native`.

- [x] **Task 5: Update `docs/PROTOCOL_NOTES.md` and run full verification gate**
  - Files: `docs/PROTOCOL_NOTES.md`, `docs/specs/002-dircon-protocol-core.md`, `docs/plans/002-dircon-protocol-core.md`
  - Changes: Document the verified DIRCON response codes, `0x01`/`0x02`/`0x04`/`0x08` characteristic property flags, big-endian 128-bit UUID layout, and per-message payload formats.
  - Tests: Run `~/.platformio/penv/bin/pio test -e native` and `~/.platformio/penv/bin/pio run -e esp32-2424s012c`; record results and RAM/Flash usage in Verification Log.

## 5. Test & Verification Strategy

- **Host unit tests (`~/.platformio/penv/bin/pio test -e native`):**
  - `test_dircon_uuid`: 16-bit SIG encoding, non-SIG 128-bit handling, short/full string formatting.
  - `test_dircon_protocol`: Golden wire frames, big-endian length, BLE->DIRCON property mapping, streaming `FrameDecoder` edge cases (1-byte chunks, coalesced frames, oversized rejection, reset).
  - `test_dircon_session`: Full FTMS + HRS server handshake, read/write/notify callbacks, subscription gating on `0x06`, all error response codes (`0x01`..`0x07`), and mDNS TXT formatters.
  - Existing `test_smoke` tests remain green.
- **Firmware build (`~/.platformio/penv/bin/pio run -e esp32-2424s012c`):**
  - Verify `lib/dircon` compiles cleanly for RISC-V ESP32-C3 with zero warnings and unchanged/expected RAM & Flash footprint.
- **Manual Hardware QA:** None required for M1 (pure host-tested library; on-device Wi-Fi/mDNS/Zwift QA happens in M2).

## 6. Verification Log

- `~/.platformio/penv/bin/pio test -e native`: **PASSED** (16/16 test cases across `test_smoke`, `test_dircon_uuid`, `test_dircon_protocol`, `test_dircon_session` in `0.43s`, 0 warnings)
- `~/.platformio/penv/bin/pio run -e esp32-2424s012c`: **SUCCESS** (0 warnings/errors; compiled `uuid.cpp`, `protocol.cpp`, `gatt_table.cpp`, `session.cpp`, `mdns_format.cpp` into `libdircon.a` for ESP32-C3 RISC-V)
- Flash / RAM usage (current firmware image before M2 TCP server linkage):
  - **RAM:** `21.1%` (`69,108 / 327,680` bytes)
  - **Flash:** `18.1%` (`567,812 / 3,145,728` bytes on `huge_app.csv`)
- Hardware QA: N/A (M1 is pure host-tested protocol core; on-device Wi-Fi/mDNS/Zwift QA planned in M2)
