# Spec 008: M5 — 1:1 Raw BLE-to-DIRCON GATT Pass-Through

- **Status:** Implemented (Pending Hardware QA)
- **Milestone:** M5 (1:1 Raw Pass-Through)
- **Related Plan:** [Plan 008 — Implement M5 1:1 Raw BLE-to-DIRCON Pass-Through](../plans/008-raw-ble-dircon-passthrough.md)
- **Related ADRs:** [ADR 0001 — Platform and Architecture](../adr/0001-platform-and-architecture.md), [ADR 0003 — NimBLE BLE Central & Coexistence](../adr/0003-nimble-ble-central-and-coexistence.md), [ADR 0004 — 1:1 Raw BLE-to-DIRCON GATT Pass-Through](../adr/0004-raw-ble-dircon-passthrough.md)

## 1. Problem & Goal

In M3.1, BikeBridge bridged the **Tacx Neo 2T** by translating its Tacx FE-C (`6E40FEC1`) service into a fixed synthetic FTMS (`0x1826`) GATT table. While power, cadence, HR, and resistance worked in Zwift, Zwift reported that **Virtual Shifting was not supported** because the Neo 2T's native **`0xFC82` (Zwift Virtual Shifting)** and **`6E40FEC1` (Tacx FE-C / Road Feel)** services were hidden behind the static FTMS table.

M5 adds **1:1 Raw BLE-to-DIRCON Pass-Through** as the default bridge mode (with an NVS-persisted touchscreen toggle back to M3.1 **FTMS Translated** mode):
1. Dynamically mirrors the connected trainer's real BLE GATT services & characteristics (e.g., `0x1816`, `0x1818`, `6E40FEC1`, `0xFC82`, `0x180A`, or `0x1826` on native FTMS trainers) merged with the HR strap's `0x180D` HRS into `dircon::GattTable`.
2. Proxies DIRCON Read (`0x03`), Write (`0x04`), Subscribe/Unsubscribe (`0x05`), and Unsolicited Notifications/Indications (`0x06`) byte-for-byte to the real BLE characteristics, unlocking **Zwift Virtual Shifting (`0xFC82`)** and **Tacx Road Feel (`6E40FEC1`)**.
3. Dynamically updates mDNS `ble-service-uuids` when mirrored services change so Zwift sees `fc82` and `6e40fec1-...` during pairing.
4. Continues driving the M4 Round Display Dashboard (live Watts, Cadence, BPM) via passive telemetry snooping.

## 2. Scope

### In Scope
- **Expanded DIRCON Capacity (`lib/dircon/`):**
  - Increase `GattTable::kMaxServices` (`8 → 12`) and `GattTable::kMaxCharacteristics` (`32 → 48`).
  - Upgrade `Session::subscribed_mask_` from `uint32_t` to `uint64_t` and allow up to `128`-byte dynamic read/write responses.
- **Pure-C++ Mirroring & Passive Telemetry Logic (`lib/bridge_core/`):**
  - `BridgeMode` enum (`kRawPassthrough`, `kFtmsTranslated`) and `GattMirror` helpers:
    - Service filter (`ShouldMirrorService`: skips `0x1800` GAP & `0x1801` GATT).
    - mDNS TXT filter (`ShouldAdvertiseInMdns`: advertises cycling/control services `0x1826`, `0x1818`, `0x1816`, `6E40FEC1`, `0xFC82`, `0x180D`).
    - Deterministic merge of Trainer + HR mirrored profiles into `dircon::GattTable` and formatted mDNS `ble-service-uuids` string (up to `192` chars).
  - Increase `QueuedNotification::kMaxDataBytes` (`64 → 128`) for `0xFC82` protobuf payloads.
  - Extend `BridgeController::OnNotification()` to passively snoop raw `6E40FEC2` (Tacx FE-C Pages `0x10`/`0x19`) and `0x2A63` (Cycling Power Measurement) in addition to `0x2AD2` (FTMS) and `0x2A37` (HRS).
  - Comprehensive host unit tests in `test/test_native/`.
- **1:1 BLE GATT Proxy (`src/ble_central.{h,cpp}`):**
  - Persist `BridgeMode` in NVS (`"bb_cfg"`, key `"bridge_mode"`, default `kRawPassthrough`).
  - Full service/characteristic discovery on Trainer and HR connect, building a fixed-capacity UUID → `NimBLERemoteCharacteristic*` routing table.
  - Live `ReadCharacteristic`, `WriteCharacteristic` (honoring `canWriteNoResponse()` vs `canWrite()`), and `SetNotificationEnabled` (honoring `canNotify()` vs `canIndicate()`, keeping telemetry chars subscribed for local dashboard).
  - Dirty flag (`ConsumeGattChanged()`) so `main.cpp` updates mDNS `ble-service-uuids` when mirrored services change.
  - Preserve disconnect 0% grade safety reset on `6E40FEC3` when Zwift disconnects.
- **Dynamic mDNS TXT Update & Status Screen Toggle (`src/wifi_mdns.{h,cpp}`, `src/dircon_server.{h,cpp}`, `src/ui.{h,cpp}`, `src/main.cpp`):**
  - Add `net::UpdateMdnsServiceUuids(uuids)` and `net::DirconServer::DisconnectClient()`.
  - Add a tappable `Mode: RAW 1:1` / `Mode: FTMS` button on the **Bridge Status** screen (Screen 1) emitting `ActionType::kToggleBridgeMode`.

### Out of Scope
- Wi-Fi Captive Portal Provisioning and AP setup flow (deferred to **M6**).
- Emulating `0xFC82` virtual shifting in firmware for trainers that do not natively support it.

## 3. Functional Requirements

- **FR-1 (Default 1:1 Raw Pass-Through):** Out of the box (fresh NVS), BikeBridge boots in `BridgeMode::kRawPassthrough`.
- **FR-2 (Dynamic Multi-Peripheral GATT Merge):** When the trainer connects, all non-internal services (`0x1816`, `0x1818`, `6E40FEC1`, `0xFC82`, `0x180A`, `0x1826`, etc.) are mirrored into `GattTable`. When the HR strap connects, its `0x180D` HRS (and `0x180F` BAS if present) is merged into the same `GattTable` without duplicating `0x180A` DIS.
- **FR-3 (Raw Read / Write / Notify / Indicate Proxy):**
  - DIRCON `0x03 Read` performs a live BLE read (falling back to cached value if needed).
  - DIRCON `0x04 Write` writes raw bytes to the exact matching BLE characteristic using Write Without Response when `canWriteNoResponse()` is set (e.g., `6E40FEC3`, `0xFC82` `00000003-...`), or Write With Response otherwise (e.g., `0x2AD9`).
  - DIRCON `0x05 Enable/Disable Notifications` subscribes/unsubscribes the remote BLE characteristic using `Notify` when `canNotify()` is true or `Indicate` when only `canIndicate()` is true (e.g., `0xFC82` `00000004-...`).
  - DIRCON `0x06 Unsolicited Notification` forwards raw payloads up to `128` bytes with original 128-bit UUIDs.
- **FR-4 (Dynamic mDNS Advertisement):** Whenever the mirrored service set changes (e.g., trainer connects/disconnects or user toggles mode), mDNS `ble-service-uuids` updates and re-announces cleanly (e.g., `1818,1816,6e40fec1-b5a3-f393-e0a9-e50e24dcca9e,fc82,180d`).
- **FR-5 (Live Round Dashboard in Raw Mode):** While running in `kRawPassthrough` on a Tacx Neo 2T, Screen 0 (Dashboard) continues showing live Watts, Cadence (RPM), and Heart Rate (BPM) via passive `6E40FEC2` / `0x2A63` / `0x2A37` snooping.
- **FR-6 (Touch Mode Toggle & Persistence):** Tapping the mode pill on Screen 1 toggles `RAW 1:1` ↔ `FTMS`, persists the choice to NVS `"bb_cfg"`, disconnects any active DIRCON client so Zwift re-discovers cleanly, and rebuilds `GattTable` + mDNS immediately.

## 4. Non-Functional & Hardware Constraints

- **RAM / Flash Impact:** Zero new third-party dependencies. Static RAM increase estimated at `+2.5–3.5 KB` (total ~`35%` static RAM); runtime free heap must remain `> 55 KB`.
- **NimBLE Callback Safety:** `OnAdvertisedDevice`, `OnClientDisconnected`, and notify callbacks remain strictly non-blocking (no `Serial.printf`, no GATT reads/writes inside callbacks).
- **Coexistence & Stability:** `WiFi.setSleep(true)` and 2-connection NimBLE limits remain unchanged; disconnect 0% grade reset on `6E40FEC3` remains active in both modes.

## 5. Acceptance Criteria

- [x] AC-1: Native Unity tests (`pio test -e native`) pass for 48-char `GattTable` + `uint64_t` `Session`, `GattMirror` filtering/merging/mDNS formatting, 128-byte `NotificationQueue`, and passive `6E40FEC2` / `0x2A63` dashboard telemetry snooping.
- [x] AC-2: `pio run -e esp32-2424s012c` builds cleanly with zero warnings and stays within RAM/Flash budgets (`free_heap > 55 KB`).
- [ ] AC-3 (Hardware QA — Tacx Neo 2T + Zwift): In default `RAW 1:1` mode, Zwift discovers BikeBridge with `fc82` and `6e40fec1`, pairs Trainer + HR strap, **enables Zwift Virtual Shifting**, updates resistance/road feel, and BikeBridge's round display shows live Watts/RPM/BPM.
- [ ] AC-4 (Hardware QA — Fallback Toggle): Tapping `Mode: RAW 1:1` on Screen 1 switches to `FTMS`, persists across reboot, and reverts cleanly when tapped again.

## 6. Resolved Questions

- [x] **M5 Scope:** 1:1 Raw Pass-Through first (M5); Wi-Fi Captive Portal deferred to M6.
- [x] **Mode Behavior:** Default to 1:1 Raw Pass-Through, with an NVS-persisted Status-screen toggle back to FTMS Translated mode.
