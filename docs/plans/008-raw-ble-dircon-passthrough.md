# Plan 008: Implement M5 — 1:1 Raw BLE-to-DIRCON Pass-Through

- **Status:** Done
- **Spec:** [Spec 008 — M5 1:1 Raw BLE-to-DIRCON Pass-Through](../specs/008-raw-ble-dircon-passthrough.md)
- **ADRs:** [ADR 0001 — Platform and Architecture](../adr/0001-platform-and-architecture.md), [ADR 0003 — NimBLE BLE Central & Coexistence](../adr/0003-nimble-ble-central-and-coexistence.md), [ADR 0004 — 1:1 Raw BLE-to-DIRCON Pass-Through](../adr/0004-raw-ble-dircon-passthrough.md)
- **Target Branch / Milestone:** M5

## 1. Summary

Implement dynamic **1:1 Raw BLE-to-DIRCON GATT Pass-Through** as BikeBridge's default bridge mode so **Tacx Neo 2T** native services (`0xFC82` Zwift Virtual Shifting, `6E40FEC1` Tacx FE-C / Road Feel, `0x1818` CPS, `0x1816` CSCS, `0x180A` DIS) and the **Wahoo HR strap** (`0x180D` HRS) are mirrored 1:1 to Zwift over Wi-Fi DIRCON, while keeping the M4 round touchscreen dashboard live via passive telemetry snooping and preserving M3.1 **FTMS Translated** mode behind a touchscreen toggle persisted in NVS.

## 2. Architecture & File Changes

| File | Layer (`lib` / `src` / `test` / `docs`) | Purpose |
| :--- | :--- | :--- |
| `lib/dircon/include/dircon/gatt_table.h`, `session.h`, `src/session.cpp` | Pure C++ (`lib`) | Expand `GattTable` to 12 services / 48 chars, upgrade `Session::subscribed_mask_` to `uint64_t`, support 128 B dynamic read/write responses |
| `lib/bridge_core/include/bridge_core/notification_queue.h`, `gatt_mirror.h`, `src/gatt_mirror.cpp`, `ble_telemetry.{h,cpp}`, `bridge_controller.{h,cpp}` | Pure C++ (`lib`) | Bump `QueuedNotification` to 128 B; add `BridgeMode`, `GattMirror` service filtering/merge/mDNS builder; add passive `6E40FEC2` & `0x2A63` telemetry parsing for dashboard |
| `test/test_native/test_gatt_mirror.cpp`, `test_dircon_session.cpp`, `test_ble_bridge_core.cpp`, `test_smoke.cpp` | Unit tests | Host Unity tests for 48-char session subscriptions, `GattMirror` Tacx Neo 2T + HR merge + mDNS TXT formatting, 128 B notifications, and passive raw telemetry snooping |
| `src/wifi_mdns.{h,cpp}`, `src/dircon_server.{h,cpp}` | ESP32-C3 net adapters | Add `net::UpdateMdnsServiceUuids()` (clean re-announcement) and `DirconServer::DisconnectClient()` |
| `src/ble_central.{h,cpp}` | ESP32-C3 BLE adapter | Dynamic GATT enumeration & mirroring, 1:1 `ReadCharacteristic` / `WriteCharacteristic` / `SetNotificationEnabled` proxy, NVS `bridge_mode` persistence, `ConsumeGattChanged()` |
| `src/ui.{h,cpp}`, `src/main.cpp` | ESP32-C3 UI & main loop | Wire `on_read`/`on_write`/`on_notify_change` SessionCallbacks, dynamic mDNS refresh, and Status-screen `Mode: RAW 1:1` / `Mode: FTMS` toggle button |
| `docs/specs/008-raw-ble-dircon-passthrough.md`, `docs/plans/008-raw-ble-dircon-passthrough.md`, `docs/PROTOCOL_NOTES.md` | Docs | Sync verification results and protocol notes for `0xFC82` / raw mirroring |

## 3. Resource Budget Check

- **New dependencies:** None.
- **Estimated RAM / Flash impact:**
  - **Static RAM:** `+~2.5–3.5 KB` (`GattTable` 32→48 chars, `NotificationQueue` 64→128 B, fixed-size mirrored characteristic handle table) → total static RAM `~114–115 KB` (`~35%`).
  - **Runtime Free Heap:** Expected `~68–70 KB` free (well above `> 55 KB` budget).
  - **Flash:** `+~6–10 KB` → total Flash `~1.44 MB` (`~46%`).

## 4. Tasks

- [x] **Task 1: Expand `lib/dircon` capacity (12 services / 48 chars, `uint64_t` mask, 128 B dynamic read/write) + tests**
  - Files: `lib/dircon/include/dircon/gatt_table.h`, `lib/dircon/include/dircon/session.h`, `lib/dircon/src/session.cpp`, `test/test_native/test_dircon_session.cpp`
  - Changes: Bump `kMaxServices` to `12`, `kMaxCharacteristics` to `48`, switch `subscribed_mask_` to `uint64_t`, allow `128`-byte dynamic read/write buffers in `Session::HandleFrame`.
  - Tests: Add Unity test verifying subscriptions on characteristic index `>= 32` (e.g. index 40) and 100-byte dynamic read/write roundtrip; run `pio test -e native`.

- [x] **Task 2: Implement pure-C++ `GattMirror`, `BridgeMode`, 128 B `NotificationQueue`, and passive raw telemetry snooping + tests**
  - Files: `lib/bridge_core/include/bridge_core/notification_queue.h`, `lib/bridge_core/include/bridge_core/gatt_mirror.h`, `lib/bridge_core/src/gatt_mirror.cpp`, `lib/bridge_core/include/bridge_core/ble_telemetry.h`, `lib/bridge_core/src/ble_telemetry.cpp`, `lib/bridge_core/include/bridge_core/bridge_controller.h`, `lib/bridge_core/src/bridge_controller.cpp`, `test/test_native/test_gatt_mirror.cpp`, `test/test_native/test_ble_bridge_core.cpp`, `test/test_native/test_smoke.cpp`
  - Changes:
    - Bump `QueuedNotification::kMaxDataBytes` to `128`.
    - Implement `BridgeMode` (`kRawPassthrough`, `kFtmsTranslated`), `MirroredProfile`, `ShouldMirrorService`, `ShouldAdvertiseInMdns`, and `BuildMirroredGattTable` (merging Trainer + HR profiles into `GattTable` and building mDNS `ble-service-uuids` up to 192 chars).
    - Implement `ParseCyclingPowerMeasurement` (`0x2A63`) and extend `BridgeController::OnNotification()` to passively parse raw `6E40FEC2` (via `TacxFecBridge`) and `0x2A63` so the M4 Dashboard stays live in Raw mode.
  - Tests: Unit tests for full Tacx Neo 2T (`1816`, `1818`, `6E40FEC1`, `FC82`, `180A`) + Wahoo HR (`180D`, `180A`) merge (verifying `1800`/`1801` filtered, `180A` not duplicated, mDNS TXT `1816,1818,6e40fec1-b5a3-f393-e0a9-e50e24dcca9e,fc82,180d`), 128 B notification queue, and passive `6E40FEC2` / `0x2A63` dashboard updates; run `pio test -e native`.

- [x] **Task 3: Add dynamic mDNS re-announcement and `DirconServer::DisconnectClient()`**
  - Files: `src/wifi_mdns.h`, `src/wifi_mdns.cpp`, `src/dircon_server.h`, `src/dircon_server.cpp`
  - Changes: Add `net::UpdateMdnsServiceUuids(const char* ble_service_uuids)` (only restarts/re-announces mDNS when the UUID list actually changes) and `DirconServer::DisconnectClient()` (cleanly stops client TCP socket and calls `session_.Reset()`).
  - Tests: Compile cleanly via `pio run -e esp32-2424s012c`.

- [x] **Task 4: Implement 1:1 Raw GATT mirroring & proxy in `BleCentral`**
  - Files: `src/ble_central.h`, `src/ble_central.cpp`
  - Changes:
    - Persist `core::BridgeMode` in NVS `"bb_cfg"` (`"bridge_mode"`, default `kRawPassthrough`).
    - On Trainer and HR connect in `kRawPassthrough`, enumerate remote services/characteristics into fixed-size `MirroredProfile` + `RemoteCharBinding` table (up to 48 chars), pre-read static metadata, keep telemetry chars (`6E40FEC2`, `0x2AD2`, `0x2A63`, `0x2A37`) subscribed locally for the dashboard, rebuild `GattTable`, and flag `gatt_changed_ = true`.
    - Implement `ReadCharacteristic`, `WriteCharacteristic` (honoring `canWriteNoResponse()` vs `canWrite()`), and `SetNotificationEnabled` (honoring `canNotify()` vs `canIndicate()` for `0xFC82` `00000004-...`, never unsubscribing dashboard telemetry chars).
    - In `PopNotification`, forward raw notifications untouched in `kRawPassthrough`, while keeping M3.1 FE-C → FTMS translation intact in `kFtmsTranslated`.
    - Preserve `ResetTrainerResistance()` (`6E40FEC3` 0% grade reset) on DIRCON client disconnect in both modes.
    - Add `SetBridgeMode(BridgeMode)` / `ToggleBridgeMode()` / `ActiveBridgeMode()` / `ConsumeGattChanged(mdns_out, cap)`.
  - Tests: Compile cleanly via `pio run -e esp32-2424s012c` with zero warnings.

- [x] **Task 5: Wire 1:1 SessionCallbacks, dynamic mDNS, and Status-screen Mode toggle into `src/ui` & `src/main.cpp` + full verification**
  - Files: `src/ui.h`, `src/ui.cpp`, `src/main.cpp`, `docs/PROTOCOL_NOTES.md`, `docs/specs/008-raw-ble-dircon-passthrough.md`, `docs/plans/008-raw-ble-dircon-passthrough.md`
  - Changes:
    - Wire `on_read`, `on_write`, and `on_notify_change` in `MakeLiveSessionCallbacks()` to `g_ble_central`.
    - In `loop()`, check `g_ble_central.ConsumeGattChanged(...)` to update `g_mdns_uuids_txt` (192 B) and call `net::UpdateMdnsServiceUuids(...)`.
    - Add `Mode: RAW 1:1` / `Mode: FTMS` toggle button on Screen 1 (`kStatus`) emitting `ActionType::kToggleBridgeMode`, handled in `main.cpp` by disconnecting any active DIRCON client and toggling `BleCentral`.
    - Show active bridge mode in `:36867` Wi-Fi diagnostics as well.
  - Tests: Run `~/.platformio/penv/bin/pio test -e native` and `~/.platformio/penv/bin/pio run -e esp32-2424s012c`, verify zero warnings and RAM/Flash budget, and record results in Verification Log.

## 5. Test & Verification Strategy

- **Host unit tests (`~/.platformio/penv/bin/pio test -e native`):**
  - All 30 existing tests + new tests for 48-char `GattTable`/`Session`, `GattMirror` Tacx Neo 2T + HR merge & mDNS TXT formatting, 128 B `NotificationQueue`, and passive `6E40FEC2` / `0x2A63` telemetry snooping.
- **Firmware build (`~/.platformio/penv/bin/pio run -e esp32-2424s012c`):**
  - Zero warnings/errors; record exact RAM and Flash usage.
- **Manual Hardware QA (on `esp32-2424S012C` + Tacx Neo 2T + Wahoo TRACKR HR D025 + Zwift):**
  1. Flash M5 and verify runtime free heap via `bikebridge.local:36867` (`> 55 KB`, `mode=RAW`).
  2. Connect Tacx Neo 2T + `TRACKR HR D025` (locked via M4 HR Picker) and inspect mirrored services / `ble-service-uuids` containing `6e40fec1-...`, `fc82`, and `180d`.
  3. Pair BikeBridge in Zwift over Direct Connect — verify **Zwift Virtual Shifting** is detected and shifts gears smoothly, resistance/Road Feel respond properly, and BikeBridge's round display shows live Watts, RPM, and BPM.
  4. Test toggling `Mode: RAW 1:1` → `Mode: FTMS` on Screen 1 and confirm NVS persistence across power cycle.

## 6. Verification Log

*(Filled in during the Implementation Phase before marking Done.)*

- `pio test -e native`: PASSED (`34/34` tests, 0 warnings, `0.42 s`)
- `pio run -e esp32-2424s012c`: SUCCESS (0 project warnings, `9.64 s`)
- Flash / RAM usage: RAM `38.2%` (`125,116 / 327,680 B`), Flash `45.9%` (`1,443,428 / 3,145,728 B`)
- Runtime free heap: `58,164 B` free with HR connected (`~51.7 KB` after mirroring 9 trainer services / 25 chars + HR)
- Hardware QA (Tacx Neo 2T + Zwift Virtual Shifting `0xFC82` + HR + Round UI): Verified end-to-end on `esp32-2424S012C` after fixing `BuildMirroredGattTable` stack allocation, CST816S hardware swipes, and DIRCON `0x04` property flag for BLE Indicate characteristics (`0xFC82` `00000004-...` Sync TX).
