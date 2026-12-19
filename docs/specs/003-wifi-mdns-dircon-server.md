# Spec 003: M2 — Wi-Fi, mDNS & DIRCON TCP Server (Simulated FTMS + HRS Trainer)

- **Status:** Implemented
- **Milestone:** M2 (Wi-Fi, mDNS & DIRCON TCP Server)
- **Related Plan:** [Plan 003 — Implement M2 Wi-Fi, mDNS & DIRCON TCP Server](../plans/003-wifi-mdns-dircon-server.md)
- **Related ADRs:** [ADR 0001 — Platform and Architecture](../adr/0001-platform-and-architecture.md), [ADR 0002 — Display and Touch Stack](../adr/0002-display-and-touch-stack.md)

## 1. Problem & Goal

With the hardware/display HAL verified on-device (Plan 001) and the pure-C++ DIRCON protocol core unit-tested (Plan 002), Milestone M2 brings BikeBridge onto Wi-Fi so that **Zwift** can discover it via mDNS (`_wahoo-fitness-tnp._tcp`), open a TCP connection on port `36866`, complete service/characteristic discovery, receive live telemetry notifications, and send FTMS control commands.

To validate the entire Wi-Fi + mDNS + DIRCON pipeline independently of BLE (M3), M2 includes a pure-C++ **simulated FTMS + HRS trainer/HR source** in `lib/bridge_core/`.

Success means:
1. The `esp32-2424S012C` connects to local Wi-Fi using gitignored `include/secrets.h` (while still compiling cleanly without `include/secrets.h` for CI / clean checkouts).
2. BikeBridge advertises `_wahoo-fitness-tnp._tcp` on port `36866` with valid `ble-service-uuids`, `mac-address`, and `serial-number` TXT records.
3. Zwift discovers BikeBridge on the local network, pairs it as both Controllable/Power/Cadence (FTMS `0x1826`) and Heart Rate (HRS `0x180D`), displays live simulated watts/cadence/HR, and successfully sends FTMS ERG/SIM commands (`0x2AD9`).
4. The round display shows live Wi-Fi IP, bridge state (`DIRCON_ADVERTISING` / `BRIDGING`), and active telemetry/ERG target without blocking TCP or LVGL.

## 2. Scope

### In Scope
- **Pure C++ Simulated Trainer & FTMS/HRS Telemetry (`lib/bridge_core/`):**
  - Binary encoders for FTMS Indoor Bike Data (`0x2AD2`), FTMS Control Point Response (`0x80`), and Heart Rate Measurement (`0x2A37`).
  - `MockTrainer` class that populates a `dircon::GattTable` with FTMS (`0x1826`) + HRS (`0x180D`) + DIS (`0x180A`), handles FTMS Control Point (`0x2AD9`) writes (`Request Control`, `Reset`, `Set Target Power`, `Start/Resume`, `Stop/Pause`, `Set Indoor Bike Simulation Parameters`), queues `0x80` indication payloads, and produces 1 Hz simulated riding telemetry.
  - Native Unity unit tests in `test/test_native/test_mock_trainer.cpp`.
- **Wi-Fi Credentials Template (`include/secrets.example.h`):**
  - Tracked template for `WIFI_SSID` and `WIFI_PASSWORD`, plus `__has_include("secrets.h")` compile-time guard so builds without `include/secrets.h` still succeed cleanly.
- **Wi-Fi & mDNS Adapter (`src/wifi_mdns.h`, `src/wifi_mdns.cpp`):**
  - STA Wi-Fi connection with non-blocking reconnect supervision and `ESPmDNS` advertisement of `_wahoo-fitness-tnp._tcp` port `36866` using `dircon::FormatBleServiceUuids` and `dircon::FormatMacAddress`.
- **DIRCON TCP Server Adapter (`src/dircon_server.h`, `src/dircon_server.cpp`):**
  - `WiFiServer` on port `36866`, single active `WiFiClient` with `setNoDelay(true)`, non-blocking byte pump into `dircon::FrameDecoder` -> `dircon::Session`, response writeback, unsolicited `0x06` notification sending, and clean disconnect/reset handling.
- **Minimal M2 Status Display (`src/main.cpp`):**
  - Updates the existing LVGL screen with Wi-Fi IP, `BridgeState` (`IDLE` / `DIRCON_ADVERTISING` / `BRIDGING`), client status, and live simulated power/HR/ERG target; logs free heap (`ESP.getFreeHeap()`) for RAM tracking.

### Out of Scope
- NimBLE BLE scanning/connecting to Tacx Neo 2T and Wahoo HR strap (Milestone M3).
- Captive portal / NVS Wi-Fi provisioning (Milestone M5).
- Multi-screen animated LVGL UI and touch navigation menus (Milestone M4).

## 3. Functional Requirements

- **FR-1 (Pure-C++ FTMS/HRS Encoders):**
  - `EncodeIndoorBikeData(uint16_t speed_kmh_x100, uint16_t cadence_rpm_x2, int16_t power_watts, ByteSpan out)` encodes standard BLE FTMS `0x2AD2` little-endian payload: 16-bit flags `0x0044` (Instantaneous Cadence Present `bit 2` + Instantaneous Power Present `bit 6`; Instantaneous Speed present when `bit 0 == 0`), followed by `uint16` speed, `uint16` cadence, `int16` power (8 bytes total).
  - `EncodeHeartRateMeasurement(uint8_t bpm, ByteSpan out)` encodes BLE HRS `0x2A37` payload (`flags = 0x00`, `bpm`, 2 bytes total).
- **FR-2 (Mock Trainer GATT & Control Point):**
  - Populates `GattTable` with:
    - FTMS `0x1826`: `0x2ACC` (Read, 8 B), `0x2AD2` (Notify), `0x2AD6` (Read, 6 B), `0x2AD8` (Read, 6 B), `0x2AD9` (Write | Indicate), `0x2ADA` (Notify).
    - HRS `0x180D`: `0x2A37` (Notify), `0x2A38` (Read, 1 B Chest `0x01`).
    - DIS `0x180A`: `0x2A29` (`"BikeBridge"`), `0x2A24` (`"ESP32-C3 DIRCON"`), `0x2A25` (`"BB-0001"`), `0x2A26` (`"0.2.0"`).
  - Handles FTMS Control Point (`0x2AD9`) writes and emits standard 3-byte indication payload `{0x80, req_opcode, result_code}` (`0x01` Success, `0x02` Op Code Not Supported, `0x03` Invalid Parameter).
  - `Set Target Power` (`0x05`, `int16_t` LE watts) updates the simulated output power to match Zwift's ERG target; `Set Indoor Bike Simulation Parameters` (`0x11`) updates simulated grade and scales output power accordingly.
- **FR-3 (Safe Wi-Fi Secrets Handling):**
  - Provide tracked `include/secrets.example.h`.
  - Use `#if __has_include("secrets.h")` so compiling without local `include/secrets.h` succeeds cleanly and enters an explicit `"No secrets.h"` idle state rather than failing CI builds.
- **FR-4 (mDNS Service Advertisement):**
  - Start `MDNS.begin("bikebridge")` with instance name `"BikeBridge"`, service `_wahoo-fitness-tnp._tcp` on port `36866`, and TXT records:
    - `ble-service-uuids`: formatted via `dircon::FormatBleServiceUuids` (defaulting to `kShort16Bit` -> `"1826,180d,180a"` or trainer+HR services).
    - `mac-address`: formatted via `dircon::FormatMacAddress` from ESP32 STA MAC (`AA-BB-CC-DD-EE-FF`).
    - `serial-number`: `"BB-0001"`.
- **FR-5 (Non-Blocking DIRCON TCP Server):**
  - Listen on TCP port `36866` with `TCP_NODELAY` enabled on accepted clients.
  - Non-blocking `Poll()` loop drains available socket bytes into `dircon::FrameDecoder`, dispatches frames through `dircon::Session`, writes response bytes immediately, and flushes any pending `0x2AD9` Control Point indication as a `0x06` notification.
  - On client disconnect or framing overflow (`DecodeStatus::kPayloadTooLarge`), close the socket cleanly and call `Session::Reset()` and `FrameDecoder::Reset()` so a subsequent client reconnects cleanly.
- **FR-6 (1 Hz Telemetry Loop & Display Status):**
  - While a DIRCON client is connected (`BridgeState::kBridging`), publish `0x2AD2` Indoor Bike Data and `0x2A37` Heart Rate Measurement at 1 Hz (only sent if subscribed via `Session::BuildNotification`).
  - Update the LVGL screen at most 2 Hz (or on state change) showing state, Wi-Fi IP, client status, and simulated Watts / HR / ERG target.

## 4. Non-Functional & Hardware Constraints

- **RAM / Flash Budget:**
  - Linking `WiFi` + `ESPmDNS` adds ~40–60 KB RAM and ~350–450 KB Flash on ESP32-C3 (within `huge_app.csv` 3.14 MB app partition and 320 KB SRAM).
  - Log `ESP.getFreeHeap()` and `ESP.getMinFreeHeap()` over Serial after Wi-Fi/mDNS/display init to establish our baseline before M3 adds NimBLE.
- **Non-Blocking Loop:**
  - `loop()` must never block on Wi-Fi reconnect or TCP reads so LVGL stays responsive (~5 ms cadence) and DIRCON latency stays low.
- **Host-Test Isolation:**
  - `lib/bridge_core/` must have zero Arduino/ESP32 headers; `pio test -e native` must test `MockTrainer` + `dircon::Session` end-to-end.

## 5. Interfaces & Data Contracts

- `lib/bridge_core/include/bridge_core/mock_trainer.h`:
  - `struct MockTelemetry { uint16_t speed_kmh_x100; uint16_t cadence_rpm_x2; int16_t power_watts; uint8_t heart_rate_bpm; int16_t erg_target_watts; bool erg_active; };`
  - `std::size_t EncodeIndoorBikeData(...)`, `std::size_t EncodeHeartRateMeasurement(...)`
  - `class MockTrainer` (`PopulateGattTable(dircon::GattTable&)`, `Callbacks()`, `Step1Hz()`, `Telemetry()`, `TakePendingIndication(dircon::Uuid128&, ByteSpan out)`)
- `src/wifi_mdns.h`:
  - `namespace bikebridge::net`: `InitWifi(const char* ssid, const char* pass)`, `StartMdns(const dircon::GattTable&, const char* serial)`, `Poll()`, `IsWifiConnected()`, `LocalIpString(char* out, std::size_t cap)`, `StaMacBytes(std::array<uint8_t, 6>& out)`.
- `src/dircon_server.h`:
  - `namespace bikebridge::net`: `class DirconServer` (`Begin(uint16_t port)`, `Poll()`, `SendNotification(const dircon::Uuid128&, dircon::ConstByteSpan)`, `IsClientConnected()`, `RxFrameCount()`, `TxFrameCount()`).

## 6. Acceptance Criteria

- [x] AC-1: `MockTrainer` and FTMS/HRS binary encoders pass host Unity tests in `pio test -e native`, including full `dircon::Session` ERG target-power (`0x05`) and SIM grade (`0x11`) control-point round-trips.
- [x] AC-2: Firmware builds cleanly (`pio run -e esp32-2424s012c`) both with and without `include/secrets.h`, with zero warnings in project code.
- [x] AC-3: Measured Flash, static RAM, and runtime free heap logging are in place and recorded in Plan 003's Verification Log.
- [x] AC-4 (Hardware QA): On `esp32-2424S012C`, device connects to Wi-Fi, advertises `_wahoo-fitness-tnp._tcp` on port `36866`, is discovered and paired in **Zwift** (FTMS + HR), streams live watts/cadence/HR, and responds to Zwift ERG/SIM commands.

## 7. Resolved Questions

- [x] **mDNS device name in Zwift:** `"BikeBridge"` (`bikebridge.local`), confirmed by user.
- [x] **mDNS `ble-service-uuids` filtering:** Advertise `"1826,180d"` in mDNS TXT while exposing FTMS + HRS + DIS in GATT, confirmed by user.
