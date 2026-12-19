# Plan 003: Implement M2 — Wi-Fi, mDNS & DIRCON TCP Server

- **Status:** Done
- **Spec:** [Spec 003 — M2 Wi-Fi, mDNS & DIRCON TCP Server](../specs/003-wifi-mdns-dircon-server.md)
- **ADRs:** [ADR 0001 — Platform and Architecture](../adr/0001-platform-and-architecture.md), [ADR 0002 — Display and Touch Stack](../adr/0002-display-and-touch-stack.md)
- **Target Branch / Milestone:** M2

## 1. Summary

Implement Wi-Fi connectivity, mDNS (`_wahoo-fitness-tnp._tcp`) discovery advertisement, and the non-blocking DIRCON TCP server (`port 36866`) on the `esp32-2424S012C`, backed by a pure-C++ simulated FTMS + HRS trainer (`lib/bridge_core/`) so BikeBridge can be discovered, paired, and ride-tested end-to-end inside **Zwift** before NimBLE BLE integration in M3.

Architecture boundaries:
- **Pure C++ (`lib/bridge_core/`):** `MockTrainer` + FTMS Indoor Bike Data (`0x2AD2`), FTMS Control Point (`0x2AD9`), and Heart Rate Measurement (`0x2A37`) codecs — host-tested via `pio test -e native`.
- **ESP32-C3 Adapters (`src/`):** `wifi_mdns.{h,cpp}` (`WiFi` + `ESPmDNS`), `dircon_server.{h,cpp}` (`WiFiServer` / `WiFiClient` + `dircon::FrameDecoder` + `dircon::Session`), and `main.cpp` integration with the LVGL status screen.
- **Secrets Hygiene (`include/`):** Tracked `include/secrets.example.h` + gitignored `include/secrets.h` with `__has_include` fallback so builds without secrets succeed cleanly.

## 2. Architecture & File Changes

| File | Layer (`lib` / `src` / `test` / `docs`) | Purpose |
| :--- | :--- | :--- |
| `lib/bridge_core/include/bridge_core/mock_trainer.h` | Pure C++ (`lib`) | `MockTelemetry`, FTMS/HRS binary encoders, `MockTrainer` class |
| `lib/bridge_core/src/mock_trainer.cpp` | Pure C++ (`lib`) | FTMS `0x1826` + HRS `0x180D` + DIS `0x180A` GATT setup, Control Point `0x2AD9` handler (`0x00`/`0x01`/`0x05`/`0x07`/`0x08`/`0x11`), 1 Hz telemetry generator |
| `test/test_native/test_mock_trainer.cpp` | Unit tests | Unit tests for FTMS/HRS packet encoding, Control Point ERG/SIM writes + `0x80` indications, and full `dircon::Session` integration |
| `test/test_native/test_smoke.cpp` | Unit tests | Register `RunMockTrainerTests()` |
| `include/secrets.example.h` | Config template | Wi-Fi SSID/password template (safe to commit; user copies to gitignored `include/secrets.h`) |
| `src/wifi_mdns.h`, `src/wifi_mdns.cpp` | ESP32-C3 adapter | Non-blocking Wi-Fi STA connection, reconnect, and `_wahoo-fitness-tnp._tcp` mDNS advertisement (`ble-service-uuids`, `mac-address`, `serial-number`) |
| `src/dircon_server.h`, `src/dircon_server.cpp` | ESP32-C3 adapter | Non-blocking TCP:36866 server (`TCP_NODELAY`), `FrameDecoder` + `Session` pump, unsolicited `0x06` notification sender |
| `src/main.cpp` | ESP32-C3 entrypoint | Wire Wi-Fi, mDNS, `DirconServer`, `MockTrainer` (1 Hz telemetry), heap logging, and M2 live status LVGL screen |
| `README.md` | Docs | Document `include/secrets.example.h` -> `include/secrets.h` setup step for M2 Wi-Fi testing |

## 3. Resource Budget Check

- **New dependencies:** None external (`WiFi` and `ESPmDNS` are built into `framework-arduinoespressif32`).
- **Estimated RAM / Flash impact:**
  - **RAM:** +40–60 KB (static + lwIP/Wi-Fi runtime buffers) on top of current `69,108 B` (`21.1%`); `MockTrainer` + `DirconServer` add ~4.5 KB static RAM.
  - **Flash:** +350–450 KB for Wi-Fi + lwIP + mDNS on top of current `567,812 B` (`18.1%`), totaling ~950 KB–1.05 MB (~32% of `huge_app.csv` 3.14 MB slot).
  - Exact static RAM/Flash and runtime `ESP.getFreeHeap()` will be measured and recorded in the Verification Log.

## 4. Tasks

- [x] **Task 1: Implement pure-C++ `MockTrainer` and FTMS/HRS encoders in `lib/bridge_core/`**
  - Files: `lib/bridge_core/include/bridge_core/mock_trainer.h`, `lib/bridge_core/src/mock_trainer.cpp`, `test/test_native/test_mock_trainer.cpp`, `test/test_native/test_smoke.cpp`
  - Changes: Implement `EncodeIndoorBikeData`, `EncodeHeartRateMeasurement`, `MockTrainer::PopulateGattTable` (FTMS + HRS + DIS), Control Point `0x2AD9` handling (`0x00`/`0x01`/`0x05`/`0x07`/`0x08`/`0x11` -> `0x80` indication), and 1 Hz simulated telemetry updates.
  - Tests: Verify exact little-endian bytes for `0x2AD2` and `0x2A37`, ERG target power control (`0x05`), SIM grade control (`0x11`), unsupported opcode (`0x02`), and full `dircon::Session` discovery/subscribe/notify loop; run `pio test -e native`.

- [x] **Task 2: Add `include/secrets.example.h` and implement `src/wifi_mdns.{h,cpp}`**
  - Files: `include/secrets.example.h`, `src/wifi_mdns.h`, `src/wifi_mdns.cpp`
  - Changes: Add Wi-Fi credentials template; implement non-blocking STA Wi-Fi bring-up and `_wahoo-fitness-tnp._tcp` mDNS registration on port `36866` using `dircon::FormatMacAddress` and `dircon::FormatBleServiceUuids` (`1826,180d` for mDNS TXT while GATT exposes FTMS+HRS+DIS).
  - Tests: Compile cleanly via `pio run -e esp32-2424s012c`.

- [x] **Task 3: Implement non-blocking `src/dircon_server.{h,cpp}`**
  - Files: `src/dircon_server.h`, `src/dircon_server.cpp`
  - Changes: Implement `WiFiServer` on `36866`, single active `WiFiClient` with `setNoDelay(true)`, non-blocking `Poll()` draining socket bytes through `dircon::FrameDecoder` and `dircon::Session`, immediate response writeback, `SendNotification()`, and clean session/decoder reset on disconnect or framing error.
  - Tests: Compile cleanly via `pio run -e esp32-2424s012c`.

- [x] **Task 4: Wire M2 pipeline and live status screen in `src/main.cpp`**
  - Files: `src/main.cpp`
  - Changes: Use `__has_include("secrets.h")` for Wi-Fi credentials; initialize display, `MockTrainer` + `GattTable`, Wi-Fi/mDNS, and `DirconServer`; flush any pending `0x2AD9` Control Point indication immediately after `Poll()`; publish 1 Hz `0x2AD2` and `0x2A37` notifications while connected; update LVGL display with state, IP, client status, and live Watts/HR/ERG target; log `ESP.getFreeHeap()`.
  - Tests: Run `pio test -e native` and `pio run -e esp32-2424s012c`; verify RAM/Flash footprint.

- [x] **Task 5: Update `README.md`, Spec 003, and run full verification gate**
  - Files: `README.md`, `docs/specs/003-wifi-mdns-dircon-server.md`, `docs/plans/003-wifi-mdns-dircon-server.md`
  - Changes: Document `include/secrets.example.h` -> `include/secrets.h` setup; run final `pio test -e native` and `pio run -e esp32-2424s012c`; record results and RAM/Flash usage in Verification Log.

## 5. Test & Verification Strategy

- **Host unit tests (`~/.platformio/penv/bin/pio test -e native`):**
  - All 16 existing tests + new `test_mock_trainer` suite (FTMS `0x2AD2` golden bytes, HRS `0x2A37` golden bytes, Control Point ERG/SIM/error responses, full `dircon::Session` integration).
- **Firmware build (`~/.platformio/penv/bin/pio run -e esp32-2424s012c`):**
  - Clean build with zero warnings both without `include/secrets.h` and (during QA) with `include/secrets.h`.
  - Record exact Flash and static RAM usage.
- **Manual Hardware QA (on `esp32-2424S012C` + Zwift):**
  1. Copy `include/secrets.example.h` to `include/secrets.h` with local Wi-Fi credentials.
  2. Flash & monitor: `~/.platformio/penv/bin/pio run -e esp32-2424s012c -t upload && ~/.platformio/penv/bin/pio device monitor -e esp32-2424s012c`.
  3. Verify Wi-Fi connects, IP appears on the round display, and Serial logs `mDNS _wahoo-fitness-tnp._tcp` + free heap.
  4. Verify mDNS visibility from the host (`avahi-browse -rt _wahoo-fitness-tnp._tcp` if available) and pair **BikeBridge** in **Zwift** (Power, Cadence, Controllable, and Heart Rate).
  5. Confirm live simulated watts/cadence/HR appear in Zwift and that changing ERG target power or riding in SIM mode updates BikeBridge's display/serial logs.

## 6. Verification Log

- `~/.platformio/penv/bin/pio test -e native`: **PASSED** (18/18 test cases across `test_smoke`, `test_dircon_uuid`, `test_dircon_protocol`, `test_dircon_session`, `test_mock_trainer`, 0 warnings)
- `~/.platformio/penv/bin/pio run -e esp32-2424s012c`: **SUCCESS** (0 warnings/errors, builds cleanly without `include/secrets.h`)
- Flash / RAM usage:
  - **RAM:** `30.7%` (`100,716 / 327,680` bytes)
  - **Flash:** `34.7%` (`1,092,418 / 3,145,728` bytes on `huge_app.csv`)
- Runtime free heap: Pending on-device Wi-Fi boot log (`ESP.getFreeHeap()` / `ESP.getMinFreeHeap()`)
- Hardware QA (Zwift pairing & telemetry): **PASSED** on `esp32-2424S012C` (`192.168.3.111`, `bikebridge.local:36866`): mDNS resolved, DIRCON `DiscoverServices` (`1826,180d,180a`) / `DiscoverChars` / `EnableNotify` / `0x06` notifications verified live over Wi-Fi, and Zwift paired & streamed cleanly.
