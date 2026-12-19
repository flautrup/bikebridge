# Spec 004: M3 — NimBLE BLE Central & Live Bridge Core (Tacx Neo 2T + Wahoo HR)

- **Status:** Draft
- **Milestone:** M3 (NimBLE Cycling Client & Bridge Core)
- **Related Plan:** [Plan 004 — Implement M3 NimBLE BLE Central & Live Bridge Core](../plans/004-nimble-ble-bridge.md)
- **Related ADRs:** [ADR 0001 — Platform and Architecture](../adr/0001-platform-and-architecture.md), [ADR 0003 — NimBLE BLE Central & Coexistence](../adr/0003-nimble-ble-central-and-coexistence.md)

## 1. Problem & Goal

With M2 verified end-to-end against **Zwift** using simulated data, Milestone M3 replaces the simulated data source with real Bluetooth Low Energy (BLE) Central connectivity on the `esp32-2424S012C` so BikeBridge bridges live cycling equipment directly to Zwift over Wi-Fi DIRCON:

1. Connects simultaneously as a BLE Central to a **smart trainer** advertising FTMS (`0x1826`, primary target: **Tacx Neo 2T**) and a **heart rate monitor** advertising HRS (`0x180D`, primary target: **Wahoo HR strap**).
2. Forwards raw BLE notifications and indications (`0x2AD2` Indoor Bike Data, `0x2AD9` FTMS Control Point responses, `0x2ADA` FTMS Status, `0x2AD3` Training Status, `0x2A37` Heart Rate Measurement) transparently to Zwift over DIRCON `0x06`.
3. Forwards Zwift's FTMS Control Point writes (`0x2AD9` — Request Control, ERG Target Power, SIM Grade/Wind/Road) directly to the Tacx Neo 2T over BLE GATT.
4. Decodes live Watts, Cadence, Speed, and Heart Rate in pure C++ (`lib/bridge_core/`) so the round 240×240 LVGL display shows real-time sensor connection status and riding metrics.

## 2. Scope

### In Scope
- **Pure C++ BLE Telemetry Decoders (`lib/bridge_core/ble_telemetry.{h,cpp}`):**
  - Full flag-aware BLE FTMS Indoor Bike Data (`0x2AD2`) parser extracting Instantaneous Speed (`0.01 km/h`), Instantaneous Cadence (`0.5 rpm`), and Instantaneous Power (`W`) across arbitrary trainer flag combinations (specifically matching Tacx Neo 2T packets).
  - BLE Heart Rate Measurement (`0x2A37`) parser supporting both 8-bit (`flags bit 0 == 0`) and 16-bit (`flags bit 0 == 1`) BPM payloads.
- **Pure C++ Fixed-Capacity Notification Queue (`lib/bridge_core/notification_queue.h`):**
  - Zero-allocation circular queue (16 entries × 64-byte payload) decoupling NimBLE FreeRTOS task callbacks from `loop()`, with drop-oldest overflow policy and dropped-packet counter.
- **Pure C++ Bridge State & Live Telemetry Tracker (`lib/bridge_core/bridge_controller.{h,cpp}`):**
  - Tracks Trainer (`0x1826`) and HR (`0x180D`) connection states, connected device names, live decoded telemetry + freshness timeouts (e.g., mark watts/HR stale after 5 s of silence), and computes `BridgeState`.
- **PlatformIO NimBLE Integration (`platformio.ini`):**
  - Add `h2zero/NimBLE-Arduino @ ^1.4.2` and ESP32-C3 central/memory build flags to `[env:esp32-2424s012c]` (leaving `[env:native]` untouched).
- **Wi-Fi Coexistence Update (`src/wifi_mdns.cpp`):**
  - Switch `WiFi.setSleep(true)` (`WIFI_PS_MIN_MODEM`) for ESP32-C3 Wi-Fi + BLE radio coexistence.
- **ESP32-C3 NimBLE Central Adapter (`src/ble_central.{h,cpp}`):**
  - Duty-cycled scanning for FTMS (`0x1826`) and HRS (`0x180D`) peripherals.
  - Dual-slot connection manager (Trainer + HR), GATT characteristic discovery, cached static-value sync into `dircon::GattTable` (`0x2ACC`, `0x2AD6`, `0x2AD8`, `0x2A38`), notify (`0x2AD2`/`0x2ADA`/`0x2AD3`/`0x2A37`) + indicate (`0x2AD9`) subscriptions, thread-safe push into `NotificationQueue`, write forwarding (`WriteCharacteristic`), and automatic reconnect after disconnects.
- **Live Bridge Integration (`src/main.cpp`):**
  - Defaults to live BLE bridge mode (`BIKEBRIDGE_MOCK_MODE=0`), keeping M2 `MockTrainer` selectable via `-D BIKEBRIDGE_MOCK_MODE=1`.
  - Drains `NotificationQueue` on `loop()`, forwards packets to `DirconServer`, updates `BridgeController` telemetry, and shows Trainer/HR connection indicators + live Watts / Cadence / BPM on the LVGL display.
- **Host Unit Tests (`test/test_native/`):**
  - Unit tests for FTMS `0x2AD2` multi-flag parsing (including Tacx Neo 2T flag patterns), HRS `0x2A37` 8-bit/16-bit parsing, `NotificationQueue` wraparound/overflow, and `BridgeController` state transitions + staleness handling.

### Out of Scope
- Manual BLE device picker UI / swipe screens / persistent NVS remembered MAC addresses (Milestones M4 & M5).
- Captive portal Wi-Fi provisioning (Milestone M5).
- Tacx proprietary FEC-over-BLE (`6E40FEC1-...`) bridging (standard FTMS `0x1826` is supported natively by both Tacx Neo 2T and Zwift).

## 3. Functional Requirements

- **FR-1 (FTMS `0x2AD2` Parser):** Must decode variable-length BLE FTMS Indoor Bike Data packets strictly following Bluetooth SIG FTMS §4.9 bit order:
  - Bit 0 == 0 → Instantaneous Speed (`uint16`, 2 B)
  - Bit 1 == 1 → Average Speed (`uint16`, 2 B)
  - Bit 2 == 1 → Instantaneous Cadence (`uint16`, 2 B)
  - Bit 3 == 1 → Average Cadence (`uint16`, 2 B)
  - Bit 4 == 1 → Total Distance (`uint24`, 3 B)
  - Bit 5 == 1 → Resistance Level (`sint16`, 2 B)
  - Bit 6 == 1 → Instantaneous Power (`sint16`, 2 B)
  - Gracefully rejects truncated packets without out-of-bounds reads.
- **FR-2 (HRS `0x2A37` Parser):** Must decode both 8-bit (`flags & 0x01 == 0`) and 16-bit (`flags & 0x01 == 1`) heart rate values and reject truncated packets.
- **FR-3 (Thread-Safe Notification Queue):** Fixed 16-entry circular buffer (`std::array`) storing `{Uuid128 char_uuid, uint8_t data[64], uint8_t length}`. On full queue, drops the oldest entry and increments `dropped_count()` so live cycling telemetry never stalls on stale packets.
- **FR-4 (Dual-Slot BLE Auto-Connect & Reconnect):**
  - Automatically discovers and connects to the first peripheral advertising `0x1826` (Trainer slot) and the first peripheral advertising `0x180D` (HR slot).
  - If a single device advertises both `0x1826` and `0x180D`, binds it to the Trainer slot without double-connecting.
  - Automatically detects disconnects via `NimBLEClientCallbacks::onDisconnect`, clears only that slot, and resumes duty-cycled scanning until reconnected.
- **FR-5 (Raw GATT Passthrough & Control Point Writes):**
  - On Trainer connect: reads `0x2ACC`, `0x2AD6`, `0x2AD8` (if present) and updates `dircon::GattTable`; subscribes to `0x2AD2` (notify), `0x2AD9` (**indicate**), `0x2ADA` (notify), and `0x2AD3` (notify, optional).
  - On HR connect: reads `0x2A38` (if present) and updates `dircon::GattTable`; subscribes to `0x2A37` (notify).
  - Every `0x04` DIRCON Write to `0x2AD9` forwards raw bytes to the connected Trainer's `0x2AD9` characteristic (`writeValue(..., true)`). If the Trainer is disconnected, returns `false` so `dircon::Session` replies with `ResponseCode::kCharacteristicWriteFailed`.
- **FR-6 (Coexistence & Scan Duty Cycle):**
  - Enables `WiFi.setSleep(true)` (`WIFI_PS_MIN_MODEM`).
  - Scans for 4 s every 10 s when either Trainer or HR slot is disconnected; stops scanning immediately once both slots are connected.
- **FR-7 (Status Display & Heap Logging):**
  - Displays live Watts, Cadence, BPM, Trainer/HR connection status (`T:OK H:OK` / `T:-- H:OK`), Wi-Fi IP, and `BridgeState`, and logs `ESP.getFreeHeap()` / `ESP.getMinFreeHeap()` after Wi-Fi + NimBLE init.

## 4. Non-Functional & Hardware Constraints

- **RAM Budget (~320 KB SRAM):**
  - M2 baseline static RAM: `100,716 B` (`30.7%`).
  - M3 target static RAM: `< 160 KB` (`< 50%`), runtime `ESP.getFreeHeap() > 40 KB` with Wi-Fi + mDNS + NimBLE + LVGL active.
  - Zero dynamic heap allocations in `lib/bridge_core/` hot paths.
- **Flash Budget (4 MB / `huge_app.csv` 3.14 MB):**
  - M2 baseline Flash: `1,092,418 B` (`34.7%`).
  - M3 target Flash: `< 1.6 MB` (`< 52%`).
- **Host-Test Isolation:** `lib/bridge_core/` and `lib/dircon/` must contain zero Arduino/NimBLE headers.

## 5. Interfaces & Data Contracts

- `lib/bridge_core/include/bridge_core/ble_telemetry.h`:
  - `struct ParsedIndoorBikeData { bool has_speed; uint16_t speed_kmh_x100; bool has_cadence; uint16_t cadence_rpm_x2; bool has_power; int16_t power_watts; };`
  - `bool ParseIndoorBikeData(dircon::ConstByteSpan payload, ParsedIndoorBikeData& out);`
  - `bool ParseHeartRateMeasurement(dircon::ConstByteSpan payload, uint16_t& bpm_out);`
- `lib/bridge_core/include/bridge_core/notification_queue.h`:
  - `struct QueuedNotification { dircon::Uuid128 char_uuid; std::array<uint8_t, 64> data; uint8_t length; };`
  - `class NotificationQueue` (`Push`, `Pop`, `Clear`, `Size`, `DroppedCount`)
- `lib/bridge_core/include/bridge_core/bridge_controller.h`:
  - `struct LiveTelemetry` (`power_watts`, `cadence_rpm_x2`, `speed_kmh_x100`, `heart_rate_bpm`, `has_power`, `has_cadence`, `has_hr`, `last_trainer_ms`, `last_hr_ms`)
  - `class BridgeController` (`PopulateDefaultGattTable`, `SetTrainerConnected`, `SetHrConnected`, `SetWifiAdvertising`, `SetDirconClientConnected`, `OnNotification`, `ComputeState`, `Telemetry`, `ExpireStale`)
- `src/ble_central.h`:
  - `class BleCentral` (`Begin`, `Poll`, `PopNotification`, `WriteCharacteristic`, `IsTrainerConnected`, `IsHrConnected`, `IsScanning`, `TrainerName`, `HrName`)

## 6. Acceptance Criteria

- [ ] AC-1: `ParseIndoorBikeData` decodes Tacx Neo 2T and standard FTMS multi-flag payloads accurately and rejects truncated inputs (`pio test -e native`).
- [ ] AC-2: `ParseHeartRateMeasurement` decodes 8-bit and 16-bit BPM payloads and rejects truncated inputs (`pio test -e native`).
- [ ] AC-3: `NotificationQueue` and `BridgeController` pass unit tests covering wraparound, drop-oldest overflow, state transitions, and telemetry staleness (`pio test -e native`).
- [ ] AC-4: `pio run -e esp32-2424s012c` builds cleanly with `NimBLE-Arduino`, zero warnings in project code, and acceptable RAM/Flash footprint.
- [ ] AC-5 (Hardware QA): On `esp32-2424S012C`, BikeBridge connects simultaneously to the **Tacx Neo 2T** (FTMS) and **Wahoo HR strap** (HRS), bridges live power/cadence/HR to **Zwift** over Wi-Fi DIRCON, forwards Zwift ERG/SIM resistance control to the Neo 2T, and recovers cleanly if either sensor disconnects and wakes back up.

## 7. Open Questions

- [ ] **Auto-connect policy for M3:** Connect automatically to the first nearby FTMS trainer (`0x1826`) and first HRS strap (`0x180D`) discovered during scanning (with manual device picker + saved MAC filtering added in M4/M5)?
- [ ] **CPS (`0x1818`) vs FTMS (`0x1826`) for Tacx Neo 2T:** Start with **FTMS (`0x1826`) + HRS (`0x180D`)** (which already gave Zwift Power, Cadence, Controllable, and Heart Rate in M2), and only add CPS (`0x1818`) passthrough if needed later?
