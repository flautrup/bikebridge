# Plan 009: Implement M6 — Wi-Fi Captive Portal Provisioning & NVS Credentials

- **Status:** Done
- **Spec:** [Spec 009 — M6 Wi-Fi Captive Portal Provisioning](../specs/009-wifi-captive-portal-provisioning.md)
- **ADRs:** [ADR 0001 — Platform and Architecture](../adr/0001-platform-and-architecture.md), [ADR 0005 — Built-In Lightweight Captive Portal & NVS Wi-Fi Provisioning](../adr/0005-wifi-provisioning-and-portal.md)
- **Target Branch / Milestone:** M6

## 1. Summary

Add standalone **NVS Wi-Fi credential persistence** and an **on-demand Captive Portal (`BikeBridge-Setup` / `192.168.4.1`)** using only built-in ESP32 Arduino core libraries (`WebServer`, `DNSServer`, `Preferences`), backed by pure-C++ form decoding, HTML escaping, credential validation, and provisioning state-machine logic in `lib/bridge_core/`.

## 2. Architecture & File Changes

| File | Layer (`lib` / `src` / `test` / `docs`) | Purpose |
| :--- | :--- | :--- |
| `lib/bridge_core/include/bridge_core/wifi_config.h`, `src/wifi_config.cpp` | Pure C++ (`lib`) | `WifiCredentials`, validation, `UrlDecodeFormValue`, `HtmlEscape`, and `WifiProvisioningPolicy` state machine |
| `test/test_native/test_wifi_config.cpp`, `test_smoke.cpp` | Unit tests | Host Unity tests for URL decoding, HTML escaping, validation, and provisioning state transitions |
| `src/wifi_mdns.h`, `src/wifi_mdns.cpp` | ESP32-C3 net adapter | NVS `"bb_wifi"` load/save/clear helpers and clean `StopWifi()` / STA restart helper |
| `src/wifi_portal.h`, `src/wifi_portal.cpp` | ESP32-C3 portal adapter | On-demand SoftAP `BikeBridge-Setup`, wildcard `DNSServer`, `WebServer` (`/` scan+form, `/save`, `/clear`, `/cancel`, captive-portal redirects), zero RAM cost when idle |
| `src/ui.h`, `src/ui.cpp`, `src/main.cpp` | ESP32-C3 UI & main loop | Add ride-safe **`Wi-Fi`** / **`Exit AP`** button + portal banner on Screen 1, integrate `WifiProvisioningPolicy` and `wifi_portal` lifecycle (keeping screen awake during setup) |
| `docs/specs/009-wifi-captive-portal-provisioning.md`, `docs/plans/009-wifi-captive-portal-provisioning.md`, `README.md` | Docs | Sync verification results and document Wi-Fi setup flow |

## 3. Resource Budget Check

- **New dependencies:** None (reuses built-in ESP32 `WebServer`, `DNSServer`, `Preferences`).
- **Estimated RAM / Flash impact:**
  - **Static RAM:** `+~0.4 KB` (portal `WebServer`/`DNSServer` only allocated while `kPortalActive`!).
  - **Runtime Free Heap (Normal Riding):** Unchanged (`~58 KB` with HR, `~51 KB` with full Tacx Neo 2T + HR mirrored).
  - **Flash:** `+~25–35 KB` (ESP32 `WebServer` + `DNSServer`) → total Flash `~1.48 MB` (`~47%`).

## 4. Tasks

- [x] **Task 1: Implement pure-C++ `wifi_config` in `lib/bridge_core/` + host unit tests**
  - Files: `lib/bridge_core/include/bridge_core/wifi_config.h`, `lib/bridge_core/src/wifi_config.cpp`, `test/test_native/test_wifi_config.cpp`, `test/test_native/test_smoke.cpp`
  - Changes: Implement `WifiCredentials`, `ValidateWifiCredentials`, `UrlDecodeFormValue`, `HtmlEscape`, and `WifiProvisioningPolicy` (empty NVS at boot → portal; 20 s boot timeout → portal; 180 s fallback auto-retry; ride-safe post-connect behavior; manual trigger guard).
  - Tests: Verify all URL decode edge cases (`+`, `%20`, `%26`, invalid `%`), HTML escaping (`<>&"'`), validation bounds (0 / 1..32 / 8..63), and state transitions; run `pio test -e native`.

- [x] **Task 2: Add NVS `"bb_wifi"` credential persistence helpers to `src/wifi_mdns.{h,cpp}`**
  - Files: `src/wifi_mdns.h`, `src/wifi_mdns.cpp`
  - Changes: Implement `LoadWifiCredentials(core::WifiCredentials& out)`, `SaveWifiCredentials(const core::WifiCredentials& creds)`, `ClearWifiCredentials()`, and `ActiveWifiSsid()` (never logging passwords).
  - Tests: Compile cleanly via `pio run -e esp32-2424s012c`.

- [x] **Task 3: Implement on-demand Captive Portal adapter (`src/wifi_portal.{h,cpp}`)**
  - Files: `src/wifi_portal.h`, `src/wifi_portal.cpp`
  - Changes: Implement `portal::Start()`, `portal::Poll()`, `portal::Stop()`, `portal::IsActive()`, `portal::ConsumeResult()` (`kNone`, `kSaved`, `kCleared`, `kCancelled`). Serve `PROGMEM` dark mobile UI at `192.168.4.1`, scan up to 12 nearby Wi-Fi networks sorted by RSSI with HTML-escaped SSIDs, handle iOS/Android/Windows captive portal probe paths, validate + persist via `net::SaveWifiCredentials()` on `POST /save`, and clean up `WebServer`/`DNSServer`/SoftAP cleanly on `Stop()`.
  - Tests: Compile cleanly via `pio run -e esp32-2424s012c` with zero project warnings.

- [x] **Task 4: Wire Captive Portal, `WifiProvisioningPolicy`, and Screen 1 `Wi-Fi` button into `src/ui.{h,cpp}` & `src/main.cpp` + full verification**
  - Files: `src/ui.h`, `src/ui.cpp`, `src/main.cpp`, `README.md`, `docs/specs/009-wifi-captive-portal-provisioning.md`, `docs/plans/009-wifi-captive-portal-provisioning.md`
  - Changes:
    - Add `ActionType::kToggleWifiPortal` and `wifi_portal_active` flag in `UiSnapshot`.
    - Update Screen 1 (`kStatus`) with side-by-side **`Mode: RAW`/`FTMS`** and **`Wi-Fi`/`Exit AP`** pills (ignoring `Wi-Fi` tap while Zwift is connected), showing `AP: BikeBridge-Setup` / `192.168.4.1` when portal is active, and moving the Serial diag tap to the `"Bridge Status"` header.
    - Wire `WifiProvisioningPolicy` in `main.cpp` (load exclusively from NVS `"bb_wifi"`, removing `#include "secrets.h"` and `include/secrets.example.h`; keep screen awake during portal; reboot cleanly 800 ms after `kSaved` / `kCleared` so HTTP response flushes before restart).
    - Verify `pio test -e native` and `pio run -e esp32-2424s012c` and record results in Verification Log.

## 5. Test & Verification Strategy

- **Host unit tests (`~/.platformio/penv/bin/pio test -e native`):**
  - All 34 existing tests + new `test_wifi_config` suite.
- **Firmware build (`~/.platformio/penv/bin/pio run -e esp32-2424s012c`):**
  - Zero project warnings/errors; verify static RAM delta `< 1 KB` and Flash within budget.
- **Manual Hardware QA (on `esp32-2424S012C`):**
  1. Tap **`Wi-Fi`** on Screen 1 → confirm screen shows `AP: BikeBridge-Setup` / `192.168.4.1`.
  2. Join `BikeBridge-Setup` from a phone/laptop → confirm captive portal opens, shows scanned nearby networks, accepts SSID + password, saves to NVS, and reconnects cleanly to home Wi-Fi after reboot.
  3. Confirm `bikebridge.local:36867` reports healthy free heap and zero leaked passwords.

## 6. Verification Log

*(Filled in during the Implementation Phase before marking Done.)*

- `pio test -e native`: PASSED (`37/37` tests, 0 warnings, `1.58 s`)
- `pio run -e esp32-2424s012c`: SUCCESS (0 project warnings, `52.00 s`, zero `secrets.h` references)
- Flash / RAM usage: RAM `38.8%` (`127,100 / 327,680 B`), Flash `47.7%` (`1,498,940 / 3,145,728 B`)
- Runtime free heap: `56,224 B` free (`HR OK [RAW]: heap=57,660 B`, `rst=SW` clean reboot after captive portal save) verified over `bikebridge.local:36867`
- Hardware QA (Captive Portal + NVS persistence): Verified on `esp32-2424S012C` — `BikeBridge-Setup` provisioned Wi-Fi to NVS `"bb_wifi"`, rebooted cleanly, and joined home Wi-Fi with zero `secrets.h`.
