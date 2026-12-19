# Plan 006: Implement M4 — Round Display & Touch UI

- **Status:** Done
- **Spec:** [Spec 006 — M4 Round Display & Touch UI](../specs/006-round-display-touch-ui.md)
- **ADRs:** [ADR 0001 — Platform and Architecture](../adr/0001-platform-and-architecture.md), [ADR 0002 — Display and Touch Stack](../adr/0002-display-and-touch-stack.md), [ADR 0003 — NimBLE BLE Central & Coexistence](../adr/0003-nimble-ble-central-and-coexistence.md)
- **Target Branch / Milestone:** M4

## 1. Summary

Build BikeBridge's 4-screen 240×240 round LVGL touchscreen UI (Live Ride Dashboard with radial power gauge, Bridge/Network Status, Trainer BLE Picker, and HR BLE Picker) backed by a host-testable pure-C++ UI/device-list model in `lib/bridge_core/` and NVS-persisted preferred sensor selection in `src/ble_central.{h,cpp}`.

## 2. Architecture & File Changes

| File | Layer (`lib` / `src` / `test` / `docs`) | Purpose |
| :--- | :--- | :--- |
| `lib/bridge_core/include/bridge_core/ui_model.h`, `src/ui_model.cpp` | Pure C++ (`lib`) | `ScreenId`, circular navigation, power-zone/arc mapping, fixed-capacity RSSI-sorted `BleDeviceList`, and `SleepPolicy` idle/wake timer logic |
| `test/test_native/test_ui_model.cpp`, `test_smoke.cpp` | Unit tests | Host Unity tests for `ui_model` navigation, power zones, device list deduplication/sorting, and sleep/wake guard |
| `src/ble_central.h`, `src/ble_central.cpp` | ESP32-C3 adapter | Maintain discovered Trainer/HR lists, NVS preferred MAC load/save (`bb_cfg`), `SelectTrainer`/`SelectHr`/`ClearPreferred*`/`TriggerRescan` |
| `src/ui.h`, `src/ui.cpp` | ESP32-C3 UI adapter | 4-screen round LVGL UI (Dashboard gauge, Bridge Status, Trainer Picker, HR Picker), swipe + tap navigation, deferred action queue |
| `src/main.cpp` | ESP32-C3 entrypoint | Replace M3 single-screen labels with `ui::Init()` / `ui::Update()`, dispatch UI actions to `BleCentral`, drive `SleepPolicy` with `display::Sleep()`/`Wake()` |
| `docs/specs/006-round-display-touch-ui.md`, `docs/plans/006-round-display-touch-ui.md` | Docs | Sync acceptance criteria and Verification Log |

## 3. Resource Budget Check

- **New dependencies:** None (reuses `lvgl@8.4.0`, `LovyanGFX@1.3.1`, `CST816S@1.3.0`, `Preferences@2.0.0`, and already-compiled `Montserrat 14/24/48` fonts).
- **Estimated RAM / Flash impact:**
  - **Static RAM:** +~1.5–2.5 KB (`UiModel`, `BleDeviceList`, LVGL widget handles/styles) → total static RAM ~`112–113 KB` (`~34.5%`).
  - **LVGL Pool:** 4 compact screens use ~8–12 KB out of the existing `32,768 B` `LV_MEM_SIZE`.
  - **Flash:** +~10–15 KB → total Flash ~`1.34 MB` (`~42.5%`).

## 4. Tasks

- [x] **Task 1: Implement pure-C++ `ui_model` in `lib/bridge_core/` + host unit tests**
  - Files: `lib/bridge_core/include/bridge_core/ui_model.h`, `lib/bridge_core/src/ui_model.cpp`, `test/test_native/test_ui_model.cpp`, `test/test_native/test_smoke.cpp`
  - Changes: Implement `ScreenId` (`kDashboard`, `kStatus`, `kTrainerPicker`, `kHrPicker`), `NextScreen`/`PrevScreen`, `PowerZone` + `PowerArcPercent(watts, max_watts)`, fixed-capacity `BleDeviceList` (6 entries, MAC dedupe, RSSI descending sort), and `DisplaySleepPolicy` (awake while active, sleep after timeout, wake-tap suppression window).
  - Tests: Verify wraparound screen cycling, power-zone thresholds, MAC deduplication/RSSI sorting/capacity replacement, and sleep/wake/suppression transitions; run `pio test -e native`.

- [x] **Task 2: Add device discovery lists, NVS preferred MACs, and rescan/switch APIs to `BleCentral`**
  - Files: `src/ble_central.h`, `src/ble_central.cpp`
  - Changes: Populate `core::BleDeviceList` for Trainers and HR monitors during scans; load/save preferred Trainer & HR MAC strings in NVS (`bb_cfg`); enforce preferred MAC filter when set; implement `SelectTrainer(mac)`, `SelectHr(mac)`, `ClearPreferredTrainer()`, `ClearPreferredHr()`, `TriggerRescan()` (allowing manual rescan even when connected), and `GetTrainerList()` / `GetHrList()`.
  - Tests: Compile cleanly via `pio run -e esp32-2424s012c` with zero warnings.

- [x] **Task 3: Implement 4-screen round LVGL UI in `src/ui.{h,cpp}`**
  - Files: `src/ui.h`, `src/ui.cpp`
  - Changes: Build Screen 0 (Dashboard with 270° zone-colored power `lv_arc`, 48 pt Watts, Cadence, HR, T/H/W status dots), Screen 1 (Bridge/Network Status), Screen 2 (Trainer Picker with device rows, RSSI, active/locked badge, Rescan & Auto buttons), and Screen 3 (HR Picker). Add horizontal swipe gestures (`LV_EVENT_GESTURE`) + bottom page-dot tap fallback. Emit deferred `UiAction` structs (never blocking inside LVGL callbacks).
  - Tests: Compile cleanly via `pio run -e esp32-2424s012c` with zero warnings.

- [x] **Task 4: Wire `src/ui` and `DisplaySleepPolicy` into `src/main.cpp` and verify**
  - Files: `src/main.cpp`, `docs/specs/006-round-display-touch-ui.md`, `docs/plans/006-round-display-touch-ui.md`
  - Changes: Initialize `ui::Init()`, process `ui::PopAction()` in `loop()` (calling `BleCentral` select/clear/rescan methods), feed live `UiSnapshot` into `ui::Update()` at 2 Hz, and drive `display::Sleep()`/`display::Wake()` via `DisplaySleepPolicy`.
  - Tests: Run `~/.platformio/penv/bin/pio test -e native` and `~/.platformio/penv/bin/pio run -e esp32-2424s012c`; log exact RAM/Flash usage in Verification Log.

## 5. Test & Verification Strategy

- **Host unit tests (`~/.platformio/penv/bin/pio test -e native`):**
  - All 26 existing tests + new `test_ui_model` suite.
- **Firmware build (`~/.platformio/penv/bin/pio run -e esp32-2424s012c`):**
  - Zero warnings/errors and measured RAM/Flash usage within budget.
- **Manual Hardware QA (on `esp32-2424S012C`):**
  1. Flash & confirm all 4 screens render cleanly inside the 240×240 round bezel with zero clipped text.
  2. Swipe left/right (and tap bottom dots) to cycle through Dashboard → Status → Trainer Picker → HR Picker.
  3. On HR Picker, tap **Rescan**, then tap **`TRACKR HR D025`** — verify BikeBridge switches to `TRACKR HR D025` and reconnects to it automatically after a power cycle.
  4. Pedal on Tacx Neo 2T with Zwift connected — confirm the radial power arc sweeps smoothly with zone colors, big Watts/RPM/BPM update live, and the screen stays awake while riding.

## 6. Verification Log

*(Filled in during the Implementation Phase before marking Done.)*

- `pio test -e native`: PASSED (`30/30` tests, 0 warnings, `1.39 s`)
- `pio run -e esp32-2424s012c`: SUCCESS (0 warnings, `9.42 s`)
- Flash / RAM usage: RAM `34.1%` (`111,892 / 327,680 B`), Flash `45.6%` (`1,434,834 / 3,145,728 B`, includes `Montserrat 48` glyphs)
- Runtime free heap: `72,800 B` free (`min_heap = 68,924 B`, target `> 55 KB`) verified on `esp32-2424S012C` over `bikebridge.local:36867`
- Hardware QA (4-screen UI, touch picker, NVS persistence): Verified on `esp32-2424S012C` (`TRACKR HR D025` locked in NVS across flash/reboot; hardware CST816S swipes, 4 screens, and live ride metrics verified with Tacx Neo 2T + Zwift)
