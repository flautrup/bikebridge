# ADR 0003: NimBLE BLE Central Concurrency, Coexistence, and Bridge Threading

- **Status:** Proposed
- **Date:** 2026-12-19

## Context

Milestone M3 adds concurrent **BLE Central** connectivity (up to 2 peripherals simultaneously: a **Tacx Neo 2T** smart trainer via FTMS `0x1826` and a **Wahoo** Heart Rate strap via HRS `0x180D`) alongside our existing Wi-Fi + ESPmDNS + DIRCON TCP server + LVGL/LovyanGFX/CST816S display stack on the single-core **ESP32-C3** (`esp32-2424S012C`, ~320 KB SRAM, shared 2.4 GHz radio).

Key engineering constraints:
1. **Radio Coexistence:** ESP32-C3 shares one 2.4 GHz radio between Wi-Fi and BLE. Disabling Wi-Fi modem sleep (`WiFi.setSleep(false)` / `WIFI_PS_NONE`) starves NimBLE connection events and causes immediate BLE drops.
2. **Thread Safety:** `NimBLE-Arduino` invokes scan, disconnect, and GATT notification/indication callbacks from the NimBLE FreeRTOS host task — not the Arduino `loop()` task where `WiFiClient`, `dircon::Session`, and `LVGL` run.
3. **RAM Headroom:** M2 uses `100,716 B` (`30.7%`) static RAM with LVGL (`LV_MEM_SIZE = 32768`, double `240×20` DMA buffers). Adding NimBLE (~35–55 KB RAM) requires keeping BLE allocations tight and deterministic.
4. **BLE Indicate vs Notify:** The Tacx Neo 2T's FTMS Control Point (`0x2AD9`) uses BLE **Indications** (`subscribe(false, cb)` in NimBLE-Arduino 1.4.x), whereas `0x2AD2` / `0x2ADA` / `0x2A37` use **Notifications** (`subscribe(true, cb)`).

## Decision

1. **BLE Library & Config:** Add `h2zero/NimBLE-Arduino @ ^1.4.2` to `[env:esp32-2424s012c]` with central-focused build flags (`-D CONFIG_BT_NIMBLE_MAX_CONNECTIONS=2`, `-D CONFIG_BT_NIMBLE_ROLE_PERIPHERAL_DISABLED`, `-D CONFIG_BT_NIMBLE_ROLE_BROADCASTER_DISABLED` — verified at compile time).
2. **Wi-Fi + BLE Coexistence:**
   - Enable Wi-Fi modem sleep (`WiFi.setSleep(true)` → `WIFI_PS_MIN_MODEM`) whenever NimBLE is enabled so the ESP-IDF coexistence arbiter cleanly time-slices Wi-Fi and BLE.
   - Duty-cycle BLE scanning: scan in conservative bursts (4 s scan every 10 s, ~30% duty cycle) **only** when at least one device slot (Trainer or HR) is disconnected; stop scanning completely once both slots are connected.
3. **Decoupled Threading Model (Zero Callback Blocking):**
   - NimBLE callbacks never call `WiFiClient`, `LVGL`, or `dircon::Session`.
   - Incoming BLE notify/indicate payloads are copied into a fixed-capacity, zero-heap `bridge_core::NotificationQueue` (16 slots × 64 B ≈ 1.3 KB) guarded by a lightweight FreeRTOS critical section (`portMUX_TYPE`) in `src/ble_central.cpp`.
   - Connection/disconnection events only set atomic/guarded flags; actual `connect()`, service discovery, and `subscribe()` happen cleanly from `BleCentral::Poll()` on the `loop()` task.
   - Zwift DIRCON `0x04` writes to `0x2AD9` are forwarded synchronously on `loop()` to the trainer's `NimBLERemoteCharacteristic::writeValue(..., true)`.
4. **Stable Merged DIRCON GATT Table:**
   - Keep FTMS (`0x1826`) + HRS (`0x180D`) + DIS (`0x180A`) stably registered in `dircon::GattTable` from boot (defaulting static features until real BLE peripherals connect, then updating `0x2ACC`/`0x2AD6`/`0x2AD8`/`0x2A38` from the real Tacx Neo 2T and Wahoo HR strap). This prevents Zwift from needing to re-pair if the HR strap wakes up 30 seconds after the trainer.
5. **Compile-Time Mock Mode Retention:**
   - Default to live BLE bridge mode (`BIKEBRIDGE_MOCK_MODE=0`), while preserving M2's `MockTrainer` behind `-D BIKEBRIDGE_MOCK_MODE=1` for hardware-free bench testing.

## Alternatives Considered

1. **ESP32 Bluedroid BLE Stack (`BLEDevice`):** Consumes ~60–100 KB more RAM and significantly more Flash than NimBLE, risking heap exhaustion alongside LVGL + Wi-Fi on ESP32-C3.
2. **Dynamic mDNS Re-Advertisement on Every BLE Connect/Disconnect:** Would drop active Zwift TCP sessions whenever the HR strap connects or reconnects mid-ride. A stable combined FTMS+HRS `GattTable` is far more resilient.

## Consequences

- **Positive:** Safe concurrency with zero cross-task LVGL/socket corruption, clean coexistence on the single 2.4 GHz radio, and deterministic ~1.3 KB queue RAM overhead.
- **Positive:** All FTMS/HRS binary telemetry decoding, queue overflow rules, and bridge state transitions live in `lib/bridge_core/` and are 100% unit-testable on the host.
- **Negative / Risks:** Running `connect()` synchronously on `loop()` can pause LVGL updates for ~0.5–2 s during initial BLE handshake; this is acceptable during pairing/reconnect and avoids spinning up another 4 KB FreeRTOS stack. If free heap drops below ~40 KB under concurrent Wi-Fi + NimBLE + LVGL, we can trim LVGL to a single `240×20` buffer (saves 9.6 KB) or lower `LV_MEM_SIZE` to `24576` (saves 8 KB).
