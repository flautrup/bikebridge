# Plan 004: Implement M3 — NimBLE BLE Central & Live Bridge Core

- **Status:** Done
- **Spec:** [Spec 004 — M3 NimBLE BLE Central & Live Bridge Core](../specs/004-nimble-ble-bridge.md)
- **ADRs:** [ADR 0001 — Platform and Architecture](../adr/0001-platform-and-architecture.md), [ADR 0003 — NimBLE BLE Central & Coexistence](../adr/0003-nimble-ble-central-and-coexistence.md)
- **Target Branch / Milestone:** M3

## 1. Summary

Implement the pure-C++ BLE telemetry decoders, fixed-capacity notification queue, and bridge state controller in `lib/bridge_core/`, integrate `h2zero/NimBLE-Arduino` with ESP32-C3 Wi-Fi/BLE coexistence in `src/ble_central.{h,cpp}`, and wire live **Tacx Neo 2T (FTMS `0x1826`) + Wahoo HR strap (HRS `0x180D`)** bridging to **Zwift** over DIRCON in `src/main.cpp`.

## 2. Architecture & File Changes

| File                                                                                         | Layer (`lib` / `src` / `test` / `docs`) | Purpose                                                                                                                                                                                                         |
| :------------------------------------------------------------------------------------------- | :-------------------------------------- | :-------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `lib/bridge_core/include/bridge_core/ble_telemetry.h`, `src/ble_telemetry.cpp`               | Pure C++ (`lib`)                        | Flag-aware FTMS `0x2AD2` parser and 8/16-bit HRS `0x2A37` parser                                                                                                                                                |
| `lib/bridge_core/include/bridge_core/notification_queue.h`                                   | Pure C++ (`lib`)                        | Fixed-capacity 16-entry circular notification queue (drop-oldest on overflow)                                                                                                                                   |
| `lib/bridge_core/include/bridge_core/bridge_controller.h`, `src/bridge_controller.cpp`       | Pure C++ (`lib`)                        | Dual-slot sensor state, merged default GATT setup, live telemetry + staleness tracking                                                                                                                          |
| `test/test_native/test_ble_bridge_core.cpp`, `test_smoke.cpp`                                | Unit tests                              | Unit tests for FTMS/HRS decoding, queue overflow, and bridge controller transitions                                                                                                                             |
| `platformio.ini`                                                                             | Build config                            | Add `h2zero/NimBLE-Arduino @ ^1.4.2` and ESP32-C3 central/memory flags to `[env:esp32-2424s012c]`                                                                                                               |
| `src/wifi_mdns.cpp`                                                                          | ESP32-C3 adapter                        | Switch `WiFi.setSleep(true)` (`WIFI_PS_MIN_MODEM`) for Wi-Fi + NimBLE radio coexistence                                                                                                                         |
| `src/ble_central.h`, `src/ble_central.cpp`                                                   | ESP32-C3 adapter                        | Dual-slot NimBLE Central (FTMS trainer + HRS strap), duty-cycled scanning, GATT discovery/subscribe (notify + indicate), thread-safe `NotificationQueue`, write forwarding, auto-reconnect                      |
| `src/main.cpp`                                                                               | ESP32-C3 entrypoint                     | Wire live BLE bridge (`BIKEBRIDGE_MOCK_MODE=0` default, `=1` preserves M2 mock), forward notifications & Control Point writes, update LVGL status screen with `T:`/`H:` status and live Watts/RPM/BPM, log heap |
| `docs/adr/0003-nimble-ble-central-and-coexistence.md`, `docs/specs/004-nimble-ble-bridge.md` | Docs                                    | Mark ADR 0003 `Accepted`, update Spec 004 & Verification Log                                                                                                                                                    |

## 3. Resource Budget Check

- **New dependencies (ESP32 target only):**
  - `h2zero/NimBLE-Arduino @ ^1.4.2`
- **Estimated RAM / Flash impact:**
  - **Static RAM:** M2 baseline `100,716 B` (`30.7%`) + NimBLE (~25–45 KB static + controller heap) + `NotificationQueue` (~1.3 KB) → estimated ~`130–150 KB` (`40–46%` static RAM).
  - **Flash:** M2 baseline `1,092,418 B` (`34.7%`) + NimBLE (~200–280 KB) → estimated ~`1.3–1.4 MB` (`42–45%` of `huge_app.csv` 3.14 MB slot).
  - **Runtime free heap:** Measured on-device via `ESP.getFreeHeap()` / `ESP.getMinFreeHeap()` with Wi-Fi + NimBLE + LVGL active; if < 40 KB free, document LVGL buffer/heap tuning options.

## 4. Tasks

- [x] **Task 1: Implement BLE telemetry decoders & `NotificationQueue` in `lib/bridge_core/`**
  - Files: `lib/bridge_core/include/bridge_core/ble_telemetry.h`, `lib/bridge_core/src/ble_telemetry.cpp`, `lib/bridge_core/include/bridge_core/notification_queue.h`, `test/test_native/test_ble_bridge_core.cpp`, `test/test_native/test_smoke.cpp`
  - Changes: Implement full SIG-ordered `ParseIndoorBikeData` (handling arbitrary flag bits including Tacx Neo 2T speed/cadence/distance/resistance/power combos), `ParseHeartRateMeasurement` (8-bit and 16-bit), and fixed 16-slot `NotificationQueue`.
  - Tests: Test golden Tacx Neo 2T-like FTMS packets, partial/minimal flag packets, truncated packet rejection, 8-bit/16-bit HR packets, and queue wraparound + drop-oldest overflow; run `pio test -e native`.

- [x] **Task 2: Implement `BridgeController` in `lib/bridge_core/`**
  - Files: `lib/bridge_core/include/bridge_core/bridge_controller.h`, `lib/bridge_core/src/bridge_controller.cpp`, `test/test_native/test_ble_bridge_core.cpp`
  - Changes: Implement default FTMS + HRS + DIS `GattTable` population, dual-slot connection tracking (`Trainer`, `HR`), `OnNotification` live telemetry parsing, `ExpireStale(now_ms, timeout_ms)`, and `ComputeState()`.
  - Tests: Verify state machine transitions (`kIdle` -> `kScanningBle` -> `kBleConnected` -> `kDirconAdvertising` -> `kBridging`), live telemetry updates from raw `0x2AD2`/`0x2A37` notifications, and staleness expiry; run `pio test -e native`.

- [x] **Task 3: Add `NimBLE-Arduino` to `platformio.ini` and enable Wi-Fi/BLE coexistence**
  - Files: `platformio.ini`, `src/wifi_mdns.cpp`
  - Changes: Add `h2zero/NimBLE-Arduino @ ^1.4.2` and central/connection-limit build flags to `[env:esp32-2424s012c]`; switch `WiFi.setSleep(true)` in `src/wifi_mdns.cpp` for ESP32-C3 Wi-Fi + BLE coexistence.
  - Tests: Verify clean resolution & compilation via `pio run -e esp32-2424s012c` and `pio test -e native`.

- [x] **Task 4: Implement dual-slot `BleCentral` in `src/ble_central.{h,cpp}`**
  - Files: `src/ble_central.h`, `src/ble_central.cpp`
  - Changes: Implement NimBLE initialization, conservative duty-cycled scanning (4 s every 10 s while either slot is disconnected; stopped when both connected), FTMS (`0x1826`) and HRS (`0x180D`) discovery & auto-connect, reading static characteristics (`0x2ACC`/`0x2AD6`/`0x2AD8`/`0x2A38`) into `GattTable`, subscribing to notifications (`0x2AD2`/`0x2ADA`/`0x2AD3`/`0x2A37`) and indications (`0x2AD9`), critical-section-guarded `NotificationQueue` push/pop, `WriteCharacteristic` forwarding, and disconnect auto-recovery.
  - Tests: Compile cleanly via `pio run -e esp32-2424s012c` with zero warnings in `src/`.

- [x] **Task 5: Wire live BLE bridge into `src/main.cpp`, sync docs, and run full verification**
  - Files: `src/main.cpp`, `docs/adr/0003-nimble-ble-central-and-coexistence.md`, `docs/specs/004-nimble-ble-bridge.md`, `docs/plans/004-nimble-ble-bridge.md`
  - Changes: Wire `BleCentral` + `BridgeController` + `DirconServer` (keeping `BIKEBRIDGE_MOCK_MODE=1` build option intact); forward `Session` writes to `BleCentral::WriteCharacteristic`; drain `BleCentral::PopNotification` into `DirconServer::SendNotification` and `BridgeController::OnNotification`; update LVGL screen to show Trainer/HR status (`T:OK H:OK`) and real-time Watts/RPM/BPM; log free heap after Wi-Fi + NimBLE init.
  - Tests: Run `~/.platformio/penv/bin/pio test -e native` and `~/.platformio/penv/bin/pio run -e esp32-2424s012c`; record exact RAM/Flash usage in Verification Log.

## 5. Test & Verification Strategy

- **Host unit tests (`~/.platformio/penv/bin/pio test -e native`):**
  - All 18 existing tests + new `test_ble_bridge_core` suite (FTMS multi-flag parsing, HRS 8/16-bit parsing, `NotificationQueue` wraparound/overflow, `BridgeController` state & staleness).
- **Firmware build (`~/.platformio/penv/bin/pio run -e esp32-2424s012c`):**
  - Clean build with zero errors/warnings and measured RAM/Flash usage within ESP32-C3 budget.
- **Manual Hardware QA (on `esp32-2424S012C` + Tacx Neo 2T + Wahoo HR + Zwift):**
  1. Flash & monitor over USB-CDC; record boot `free_heap` and `min_heap` with Wi-Fi + NimBLE + LVGL active.
  2. Wake up the **Tacx Neo 2T** and put on the **Wahoo HR strap**; confirm both auto-connect (`T:OK H:OK`) and live Watts/Cadence/BPM appear on the round display.
  3. Open **Zwift** → pair **`BikeBridge`** (Power, Cadence, Controllable, Heart Rate) → pedal and verify live Watts/Cadence/HR match the Neo 2T and Wahoo strap.
  4. Test ERG mode (set target power in a Zwift workout) or SIM mode (climb gradient) and confirm Tacx Neo 2T resistance responds accurately.
  5. Unplug/pause a sensor briefly and confirm BikeBridge detects the disconnect, resumes scanning, and reconnects automatically without dropping Zwift.

## 6. Verification Log

- `~/.platformio/penv/bin/pio test -e native`: **PASSED** (23/23 test cases across `test_smoke`, `test_dircon_uuid`, `test_dircon_protocol`, `test_dircon_session`, `test_mock_trainer`, `test_ble_bridge_core` in `1.19s`, 0 warnings)
- `~/.platformio/penv/bin/pio run -e esp32-2424s012c`: **SUCCESS** (0 warnings/errors; linked `lvgl@8.4.0`, `LovyanGFX@1.3.1`, `CST816S@1.3.0`, `NimBLE-Arduino@1.4.3`, `WiFi@2.0.0`, `ESPmDNS@2.0.0`)
- Flash / RAM usage:
  - **RAM:** `33.0%` (`108,156 / 327,680` bytes)
  - **Flash:** `41.8%` (`1,316,250 / 3,145,728` bytes on `huge_app.csv`)
- Runtime free heap (Wi-Fi + NimBLE + LVGL): **86,672 bytes free** (`min_heap = 83,864 bytes`, >2× the 40 KB target!)
- Hardware QA (Tacx Neo 2T + Wahoo HR + Zwift): **PASSED** (completed together with Plan 005 M3.1 Tacx FE-C bridge: live Tacx Neo 2T + HR strap → Wi-Fi DIRCON → Zwift verified working).
