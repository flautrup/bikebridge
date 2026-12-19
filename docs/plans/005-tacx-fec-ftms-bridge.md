# Plan 005: Implement Tacx Neo 2T FE-C over BLE (`6E40FEC1`) ↔ FTMS Bridge

- **Status:** Done
- **Spec:** [Spec 005 — Tacx Neo 2T FE-C over BLE ↔ FTMS Bridge](../specs/005-tacx-fec-ftms-bridge.md)
- **ADRs:** [ADR 0001 — Platform and Architecture](../adr/0001-platform-and-architecture.md), [ADR 0003 — NimBLE BLE Central & Coexistence](../adr/0003-nimble-ble-central-and-coexistence.md)
- **Target Branch / Milestone:** M3.1

## 1. Summary

Add a pure-C++ **Tacx FE-C over BLE (`6E40FEC1`) ↔ FTMS (`0x1826`)** translator in `lib/bridge_core/` and wire it as a second automatic trainer backend inside `src/ble_central.{h,cpp}`, so BikeBridge natively supports both standard FTMS trainers and the user's **Tacx Neo 2T** (which exposes `6E40FEC1` + `0x1818` + `0x1816` instead of `0x1826`).

## 2. Architecture & File Changes

| File | Layer (`lib` / `src` / `test` / `docs`) | Purpose |
| :--- | :--- | :--- |
| `lib/bridge_core/include/bridge_core/tacx_fec.h`, `src/tacx_fec.cpp` | Pure C++ (`lib`) | ANT+ FE-C frame checksum/parser (Page `0x10` speed, Page `0x19` power/cadence → FTMS `0x2AD2`) and FTMS `0x2AD9` → FE-C Page `0x30`/`0x31`/`0x33` + `0x80` indication translator |
| `test/test_native/test_tacx_fec.cpp`, `test_smoke.cpp` | Unit tests | Golden byte unit tests for FE-C ↔ FTMS bidirectional translation and error handling |
| `src/ble_central.h`, `src/ble_central.cpp` | ESP32-C3 adapter | Auto-select FTMS (`0x1826`) or Tacx FE-C (`6E40FEC1` with `6E40FEC2` notify & `6E40FEC3` write); translate `6E40FEC2` notifications to `0x2AD2` and `0x2AD9` writes to `6E40FEC3` + `0x80` indications |
| `docs/PROTOCOL_NOTES.md`, `docs/specs/005-tacx-fec-ftms-bridge.md` | Docs | Document confirmed Tacx Neo 2T GATT services and FE-C ↔ FTMS mapping |

## 3. Resource Budget Check

- **New dependencies:** None.
- **Estimated RAM / Flash impact:** < 64 B RAM, ~2 KB Flash.

## 4. Tasks

- [x] **Task 1: Implement pure-C++ `TacxFecBridge` translator in `lib/bridge_core/`**
  - Files: `lib/bridge_core/include/bridge_core/tacx_fec.h`, `lib/bridge_core/src/tacx_fec.cpp`, `test/test_native/test_tacx_fec.cpp`, `test/test_native/test_smoke.cpp`
  - Changes: Implement ANT+ 13-byte frame validation (XOR checksum), Page `0x10` & Page `0x19` decoding into 8-byte FTMS `0x2AD2`, and FTMS `0x2AD9` (`0x00`/`0x01`/`0x04`/`0x05`/`0x07`/`0x08`/`0x11`) → FE-C Page `0x30`/`0x31`/`0x33` + 3-byte FTMS `0x80` indication encoding.
  - Tests: Verify golden Page `0x10`/`0x19` → `0x2AD2` bytes, invalid sentinel (`0xFF`/`0xFFF`) and bad checksum rejection, ERG Page `0x31` quarter-watt encoding, SIM Page `0x33` positive & negative grade encoding, and `0x80` indication responses; run `pio test -e native`.

- [x] **Task 2: Add Tacx FE-C (`6E40FEC1`) backend to `src/ble_central.{h,cpp}` and `src/main.cpp`**
  - Files: `src/ble_central.h`, `src/ble_central.cpp`, `src/main.cpp`
  - Changes: Add `TrainerProtocol { kNone, kFtms, kTacxFec }` state; in `ConnectTrainer()` fall back to `6E40FEC1` (`6E40FEC2` notify, `6E40FEC3` write) if `0x1826` is absent; translate `6E40FEC2` notifications into `0x2AD2` inside `PopNotification()`; translate `WriteCharacteristic(0x2AD9, ...)` via `TacxFecBridge`, write the 13-byte FE-C command to `6E40FEC3` (`response = false`), return the 3-byte `0x80` response in both the DIRCON `0x04` write response and `NotificationQueue`, and send a `0.00%` grade (`0x4E20`) reset frame when Zwift disconnects.
  - Tests: Compile cleanly via `pio run -e esp32-2424s012c` with zero warnings.

- [x] **Task 3: Update `docs/PROTOCOL_NOTES.md` and run full verification gate**
  - Files: `docs/PROTOCOL_NOTES.md`, `docs/specs/005-tacx-fec-ftms-bridge.md`, `docs/plans/005-tacx-fec-ftms-bridge.md`
  - Changes: Record the real Tacx Neo 2T GATT table (`6E40FEC1`, `0x1818`, `0x1816`, no `0x1826`) and FE-C ↔ FTMS protocol mapping; run `pio test -e native` and `pio run -e esp32-2424s012c`; update Verification Log.

## 5. Test & Verification Strategy

- **Host unit tests (`~/.platformio/penv/bin/pio test -e native`):**
  - All 23 existing tests + new `test_tacx_fec` suite.
- **Firmware build (`~/.platformio/penv/bin/pio run -e esp32-2424s012c`):**
  - Zero warnings/errors and verify RAM/Flash footprint.
- **Manual Hardware QA (on `esp32-2424S012C` + Tacx Neo 2T + HR Strap + Zwift):**
  1. Flash & move ESP32 near Tacx Neo 2T.
  2. Verify display shows `T:OK H:OK` and live Watts/RPM/BPM when pedaling.
  3. Pair **`BikeBridge`** in Zwift and confirm live Power/Cadence/HR stream (no "No Signal") and Neo 2T resistance responds in ERG/SIM mode.

## 6. Verification Log

- `~/.platformio/penv/bin/pio test -e native`: **PASSED** (26/26 test cases including `test_tacx_fec` golden Page `0x10`/`0x19`/`0x31`/`0x33` vectors, 0 warnings)
- `~/.platformio/penv/bin/pio run -e esp32-2424s012c`: **SUCCESS** (0 warnings/errors)
- Flash / RAM usage:
  - **RAM:** `33.7%` (`110,300 / 327,680` bytes)
  - **Flash:** `42.1%` (`1,324,058 / 3,145,728` bytes on `huge_app.csv`)
- Hardware QA (Tacx Neo 2T + HR + Zwift): **PASSED** on `esp32-2424S012C`: Tacx Neo 2T (`6E40FEC1` FE-C) + HR strap (`0x180D`) bridged live to Zwift over Wi-Fi DIRCON with power/cadence/HR and control working. (Observed `0xFC82` Zwift Virtual Shifting service on Neo 2T — scheduled for 1:1 raw pass-through mode.)
