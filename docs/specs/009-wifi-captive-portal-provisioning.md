# Spec 009: M6 — Wi-Fi Captive Portal Provisioning & NVS Credentials

- **Status:** Implemented (Pending Hardware QA)
- **Milestone:** M6 (Wi-Fi Provisioning & Resilience)
- **Related Plan:** [Plan 009 — Implement M6 Wi-Fi Captive Portal Provisioning](../plans/009-wifi-captive-portal-provisioning.md)
- **Related ADRs:** [ADR 0001 — Platform and Architecture](../adr/0001-platform-and-architecture.md), [ADR 0005 — Built-In Lightweight Captive Portal & NVS Wi-Fi Provisioning](../adr/0005-wifi-provisioning-and-portal.md)

## 1. Problem & Goal

Currently BikeBridge requires Wi-Fi credentials to be compiled into `include/secrets.h`. To make BikeBridge a true standalone device that can be moved to any Wi-Fi network without a USB cable or PlatformIO rebuild, M6 adds:

1. **NVS-only Wi-Fi credentials** (`Preferences` namespace `"bb_wifi"`) and complete removal of compile-time `include/secrets.h` so Wi-Fi passwords are never baked into firmware binaries.
2. **Automatic & on-demand Captive Portal (`BikeBridge-Setup` / `192.168.4.1`)** that scans nearby Wi-Fi networks, lets the user pick an SSID and enter a password from any phone or laptop browser, saves to NVS, and reconnects cleanly.
3. **Round-display status & trigger UI** showing AP instructions during setup and a ride-safe **`Wi-Fi`** setup button on Screen 1 (Bridge Status).

## 2. Scope

### In Scope
- **Pure-C++ Wi-Fi Config & Provisioning State Machine (`lib/bridge_core/wifi_config.{h,cpp}`):**
  - Fixed-size `WifiCredentials` (`ssid[33]`, `password[65]`) with `IsEmpty()` and `ValidateWifiCredentials(ssid, password)` (SSID `1..32` bytes, password `0` [open] or `8..63` bytes).
  - `UrlDecodeFormValue()` for decoding `application/x-www-form-urlencoded` POST parameters (`+` and `%XX`).
  - `HtmlEscape()` for safely rendering scanned Wi-Fi SSIDs in HTML.
  - `WifiProvisioningPolicy` state machine (`kBootConnecting`, `kConnected`, `kPortalActive`):
    - No credentials at boot → immediate `kPortalActive`.
    - Credentials exist but never connected within `20 s` → fallback to `kPortalActive`.
    - Once connected at least once → transient drops never hijack into `kPortalActive` (STA reconnects normally).
    - Auto-exit timeout (`180 s`) in boot-fallback portal when saved credentials exist (recovers automatically after a home router reboot).
    - Manual trigger allowed only when not actively bridging a DIRCON client.
  - Host Unity unit tests in `test/test_native/test_wifi_config.cpp`.
- **NVS Wi-Fi Storage (`src/wifi_mdns.{h,cpp}`):**
  - `LoadWifiCredentialsFromNvs()`, `SaveWifiCredentialsToNvs()`, `ClearWifiCredentialsInNvs()` using `Preferences` (`"bb_wifi"`).
- **Lightweight On-Demand Captive Portal (`src/wifi_portal.{h,cpp}`):**
  - Built-in `WebServer` (port 80) + `DNSServer` (port 53 wildcard → `192.168.4.1`), dynamically started only during `kPortalActive`.
  - SoftAP **`BikeBridge-Setup`** (open AP, `192.168.4.1`).
  - Captive portal detection handlers (`/generate_204`, `/hotspot-detect.html`, `/connecttest.txt`, `onNotFound` redirect to `http://192.168.4.1/`).
  - Mobile-friendly dark setup page showing nearby scanned SSIDs (RSSI-sorted, deduplicated, tap-to-fill), manual SSID/password form, **Rescan**, **Save & Connect** (`POST /save`), **Forget Saved** (`POST /clear`), and **Cancel** (`POST /cancel`).
- **UI & Main Loop Wiring (`src/ui.{h,cpp}`, `src/main.cpp`):**
  - Replace the small heap text slot on Screen 1 with a clean **`Wi-Fi`** button (`ActionType::kOpenWifiPortal`, disabled/ignored while Zwift is connected; changes to **`Exit AP`** while portal is active).
  - Display `AP: BikeBridge-Setup` and `192.168.4.1` clearly on Screen 1 (and keep screen awake) while the portal is active.
  - Keep BLE diagnostics serial dump accessible by tapping the `"Bridge Status"` header label.

### Out of Scope
- WPA2-Enterprise (802.1X) networks.
- Over-the-air (OTA) firmware flashing over HTTP.
- HTTPS/TLS on the local setup SoftAP.

## 3. Functional Requirements

- **FR-1 (NVS-Only Credentials, No `secrets.h`):** Firmware loads Wi-Fi credentials exclusively from NVS `"bb_wifi"` and does not include `include/secrets.h`, ensuring passwords are never compiled into firmware binaries.
- **FR-2 (Automatic First-Boot & Failure Fallback):** If NVS `"bb_wifi"` is empty at boot, BikeBridge opens **`BikeBridge-Setup`** immediately. If saved credentials fail to connect within `20 s` at boot, BikeBridge opens **`BikeBridge-Setup`** so the user can enter updated Wi-Fi settings; if left untouched for `180 s`, it retries STA automatically.
- **FR-3 (Ride-Safe Reconnect & Manual Trigger):** Once Wi-Fi has connected during a session, temporary router hiccups retry STA without launching SoftAP. Tapping **`Wi-Fi`** on Screen 1 opens the portal only when no DIRCON client (Zwift) is connected.
- **FR-4 (Captive Portal UX):** Joining `BikeBridge-Setup` pops open the setup page (or `http://192.168.4.1`), lists nearby 2.4 GHz networks with signal strength, validates SSID/password on submit, saves to NVS `"bb_wifi"`, displays a confirmation page, and reboots cleanly into STA mode.
- **FR-5 (Zero Runtime Overhead During Riding):** `WebServer` and `DNSServer` are only instantiated while `kPortalActive`; normal STA riding heap remains `>= 55 KB`.

## 4. Non-Functional & Hardware Constraints

- **New Dependencies:** None (uses built-in ESP32 Arduino `WebServer`, `DNSServer`, `Preferences`).
- **RAM / Flash Budget:** Static RAM impact `< 500 B`; Flash impact `~25–35 KB` (bringing Flash to ~`47%`, still >1.6 MB free).
- **Security / Safety:** Never log Wi-Fi passwords to Serial, NVS diag logs, or `:36867` diagnostics; escape all scanned SSIDs in HTML output.

## 5. Acceptance Criteria

- [x] AC-1: `wifi_config` passes host Unity tests covering SSID/password validation, URL form decoding (`+`, `%XX`, UTF-8/special chars), HTML escaping, and `WifiProvisioningPolicy` boot/fallback/ride-safe/timeout transitions (`pio test -e native`).
- [x] AC-2: `pio run -e esp32-2424s012c` builds cleanly with zero project warnings, zero `secrets.h` references, and healthy RAM/Flash footprint.
- [ ] AC-3 (Hardware QA): Tapping **`Wi-Fi`** on Screen 1 opens **`BikeBridge-Setup`**, displays `192.168.4.1` on the round screen, pops up the captive portal on a phone, scans nearby networks, saves credentials to NVS, and reconnects cleanly after reboot.
- [ ] AC-4 (Hardware QA): Normal riding free heap over `bikebridge.local:36867` remains healthy (`> 50 KB` with Trainer + HR mirrored) and passwords are never printed in Serial or `:36867` logs.
