# Spec 006: M4 — Round Display & Touch UI (Live Gauges + BLE Device Picker)

- **Status:** Implemented (Pending Hardware QA)
- **Milestone:** M4 (Round Display & Touch UI)
- **Related Plan:** [Plan 006 — Implement M4 Round Display & Touch UI](../plans/006-round-display-touch-ui.md)
- **Related ADRs:** [ADR 0001 — Platform and Architecture](../adr/0001-platform-and-architecture.md), [ADR 0002 — Display and Touch Stack](../adr/0002-display-and-touch-stack.md), [ADR 0003 — NimBLE BLE Central & Coexistence](../adr/0003-nimble-ble-central-and-coexistence.md)

## 1. Problem & Goal

With live **Tacx Neo 2T + HR strap → Wi-Fi DIRCON → Zwift** bridging verified on hardware (M1–M3.1), BikeBridge needs a polished, glanceable **240×240 round touchscreen UI** on the `esp32-2424S012C` (GC9A01 + CST816S + LVGL 8.4) that:

1. Displays real-time riding metrics (**Power gauge arc + big Watts, Cadence, Heart Rate**) and connection status dots cleanly inside the circular bezel.
2. Shows detailed bridge, sensor, and network status (**Zwift connection, Trainer protocol `FE-C`/`FTMS`, IP address, frame counters**).
3. Provides a **touchscreen BLE Device Picker** for both **Trainer** and **Heart Rate** slots — directly solving the multi-sensor environment observed during M3 QA (e.g., picking **`TRACKR HR D025`** instead of `Amazfit Helio Strap` or `Google Fitbit Air`) — with NVS persistence so chosen sensors are remembered across power cycles.
4. Manages display backlight sleep/wake automatically when idle while staying awake during active rides.

## 2. Scope

### In Scope
- **Pure-C++ UI Model & Device List Logic (`lib/bridge_core/ui_model.{h,cpp}`):**
  - 4-screen circular navigation (`Dashboard`, `Status`, `Trainer Picker`, `HR Picker`).
  - Power-zone classification & arc scaling (0–500 W visual scale, 5 color zones).
  - Fixed-capacity discovered device list (up to 6 trainers + 6 HR monitors), deduplicated by MAC address and sorted by strongest RSSI.
  - Display sleep/wake state machine (stays awake while Zwift connected or pedaling power > 0 W; sleeps after 120 s idle; wake tap does not trigger underlying UI buttons).
  - Comprehensive native Unity tests in `test/test_native/test_ui_model.cpp`.
- **BLE Central Picker & Preferred MAC Support (`src/ble_central.{h,cpp}`):**
  - Exposes snapshot of discovered Trainer and HR candidates (`name`, `addr`, `rssi`).
  - Supports setting/clearing a preferred Trainer MAC and preferred HR MAC persisted in NVS (`Preferences` namespace `"bb_cfg"`).
  - Supports `TriggerRescan()` (allowing a 4 s scan even while connected when the user wants to switch sensors) and `SelectTrainer(addr)` / `SelectHr(addr)` (disconnecting current slot if different and connecting to the chosen device).
- **4-Screen Round LVGL UI (`src/ui.{h,cpp}`):**
  - Screen 0 (**Dashboard**): 270° radial power arc around the round bezel, 48 pt centered Watts, Cadence (rpm) & Heart Rate (bpm), top T/H/W status dots, bottom page indicator dots.
  - Screen 1 (**Bridge Status**): `BridgeState`, Trainer name & `[FE-C]`/`[FTMS]` badge, HR strap name, Wi-Fi IP `:36866`, Zwift client status & RX/TX counts.
  - Screen 2 (**Trainer Picker**): Scrollable/compact list of discovered trainers with RSSI & active/locked highlight, plus **Rescan** and **Auto** buttons.
  - Screen 3 (**HR Picker**): Compact list of discovered HR monitors with RSSI & active/locked highlight, plus **Rescan** and **Auto** buttons.
  - Horizontal swipe left/right (`LV_EVENT_GESTURE`) + subtle edge/header navigation tap to switch screens smoothly.
- **Main Loop Integration (`src/main.cpp`):**
  - Connects `ui` actions (device selection, rescan, auto mode) to `BleCentral`, feeds live snapshots into `ui::Update()`, and drives idle backlight sleep/wake via `display::Wake()` / `display::Sleep()`.

### Out of Scope
- Wi-Fi captive portal provisioning and OTA firmware updates (Milestone M5).
- 1:1 Raw BLE-to-DIRCON pass-through (`0xFC82` Zwift Virtual Shifting / Road Feel) — planned for M5.

## 3. Functional Requirements

- **FR-1 (Round-Bezel Ergonomics):** Every UI element on all 4 screens must fit comfortably inside the 240×240 circular viewport (`r = 120`, safe inner margin ≥ 14 px) with dark background (`#0D0D0D`) and high-contrast typography (`Montserrat 14 / 24 / 48`).
- **FR-2 (Live Ride Dashboard — Screen 0):**
  - Radial `lv_arc` spans 0–500 W (clamped) and changes indicator color by power zone: `<100 W` muted blue-grey, `100–174 W` cyan, `175–229 W` green, `230–299 W` amber/gold, `≥300 W` red.
  - Displays `"--"` when trainer or HR telemetry is disconnected/stale; updates smoothly at 2 Hz without full-screen redraw flicker.
- **FR-3 (Bridge & Network Status — Screen 1):**
  - Shows active state (`BRIDGING`, `DIRCON_ADVERTISING`, `SCANNING_BLE`, `IDLE`), Trainer name + `[FE-C]`/`[FTMS]`, HR name, Wi-Fi IP, and Zwift link status.
- **FR-4 (Touch BLE Device Pickers — Screens 2 & 3):**
  - Displays up to 4 visible rows at a time (or scrollable list of up to 6 entries sorted by RSSI) showing truncated name + RSSI (`-66dB`) and active/locked indicator (`*`).
  - Tapping a device saves its MAC to NVS (`bb_cfg`), immediately switches that BLE slot to the selected device, and gives instant visual feedback.
  - Tapping **Rescan** triggers a fresh 4 s scan (clearing cooldowns) even if the slot is currently connected so alternate sensors appear.
  - Tapping **Auto** clears the NVS MAC lock for that slot and resumes auto-connect.
- **FR-5 (Navigation & Gesture Safety):**
  - Swipe left / right cycles between the 4 screens (`0 → 1 → 2 → 3 → 0`) with smooth animation (`200 ms`).
  - Tapping the bottom page-dot bar advances to the next screen (sweaty-finger fallback if swipe doesn't register).
- **FR-6 (Backlight Idle Sleep / Wake):**
  - Display never sleeps while `dircon_client_connected == true` OR live `power_watts > 0`.
  - When idle for `120 s` without touch, calls `display::Sleep()`.
  - Touching while asleep calls `display::Wake()` and ignores touch actions for `400 ms` so the wake tap never triggers an accidental picker selection.

## 4. Non-Functional & Hardware Constraints

- **RAM Budget:** Zero new external libraries; `src/ui.cpp` uses shared `lv_style_t` objects inside the existing `LV_MEM_SIZE = 32768` pool; `UiModel` + device list add < 1.5 KB static RAM. Runtime `ESP.getFreeHeap()` must remain `> 55 KB`.
- **No Blocking UI Callbacks:** Tapping a picker button only sets a pending action struct consumed on `loop()` (never calling blocking BLE `connect()` inside an LVGL event callback!).
- **Host-Test Isolation:** `lib/bridge_core/ui_model.{h,cpp}` has zero LVGL/Arduino includes and is tested natively via `pio test -e native`.

## 5. Acceptance Criteria

- [x] AC-1: `ui_model` passes native Unity tests covering circular screen navigation, power-zone/arc mapping, device list deduplication & RSSI sorting, and idle sleep/wake guard logic (`pio test -e native`).
- [x] AC-2: `BleCentral` persists preferred Trainer & HR MACs to NVS (`bb_cfg`), honors MAC locks during scanning, and supports on-demand rescan and slot switching.
- [x] AC-3: `pio run -e esp32-2424s012c` builds cleanly with zero warnings and healthy RAM/Flash footprint.
- [ ] AC-4 (Hardware QA): On `esp32-2424S012C`, all 4 screens render cleanly inside the circular bezel, swipe/tap navigation works smoothly, selecting `TRACKR HR D025` in the HR Picker locks onto it and persists across a power cycle, and live Watts/RPM/BPM update during a Zwift ride.

## 6. Resolved Questions

- [x] **Idle backlight sleep timeout:** `120 seconds` when idle (stays awake while Zwift connected or pedaling), confirmed by user.
- [x] **Power gauge full-scale range:** `0–500 W` on the radial arc (numeric watts uncapped up to 2000 W), confirmed by user.
