# ADR 0005: Built-In Lightweight Captive Portal & NVS Wi-Fi Provisioning

- **Status:** Accepted
- **Date:** 2026-12-19

## Context

Through M5, BikeBridge read Wi-Fi credentials exclusively from a compile-time gitignored `include/secrets.h` header. Changing Wi-Fi routers, passwords, or sharing firmware binaries required editing source code and reflashing over USB.

At the same time, BikeBridge runs on an ESP32-C3 with ~320 KB SRAM, running LVGL 8.4 + LovyanGFX + NimBLE + Wi-Fi + ESPmDNS concurrently (~55–60 KB free heap at runtime). Heavy third-party provisioning libraries (`WiFiManager`, `IotWebConf`) pull in large Flash/RAM footprints, `String`-heavy allocations, and persistent background web servers that erode heap headroom during rides.

## Decision

1. **Zero New External Dependencies (`WebServer` + `DNSServer` + `Preferences`):**
   - Implement an on-demand captive portal in `src/wifi_portal.{h,cpp}` using only built-in ESP32 Arduino core libraries (`WebServer.h`, `DNSServer.h`, `Preferences.h`) with static `PROGMEM` HTML templates.
   - Instantiate/run `WebServer` and `DNSServer` **only while provisioning is active**; during normal riding (`WIFI_STA`), zero portal server resources are allocated (~0 B runtime RAM impact).
2. **NVS-Only Wi-Fi Credentials (`"bb_wifi"` namespace, No `secrets.h`):**
   - Store `"ssid"` and `"pass"` exclusively in NVS `"bb_wifi"`; remove compile-time `include/secrets.h` inclusion from firmware completely so Wi-Fi passwords are never embedded in firmware binaries.
   - If NVS `"bb_wifi"` is empty at boot, enter Captive Portal (`BikeBridge-Setup`) immediately.
3. **Safe Fallback & Clean Reboot Hand-Off:**
   - On boot, if credentials exist but STA fails to connect within `20 s`, automatically launch **`BikeBridge-Setup`** SoftAP (`192.168.4.1`) with wildcard DNS captive-portal redirection.
   - If the user has existing credentials and the home router was merely rebooting, auto-retry STA after `180 s` of portal inactivity.
   - Once Wi-Fi has connected at least once in a boot session, transient drops retry STA in place (never hijacking into SoftAP mid-ride).
   - Manual **`Wi-Fi`** setup button on Screen 1 (Bridge Status) is gated off while a DIRCON client (Zwift) is actively connected.
   - After saving new credentials to NVS, serve a confirmation response and cleanly `ESP.restart()` so Wi-Fi STA, ESPmDNS, NimBLE, and LVGL start with maximum contiguous heap.

## Alternatives Considered

1. **Third-Party `WiFiManager` / `IotWebConf`:**
   - *Pros:* Pre-built web UI.
   - *Cons:* Adds third-party dependency, significant Flash/RAM overhead, and `String` fragmentation on ESP32-C3.
2. **BLE GATT Provisioning (Improv Wi-Fi / ESP-IDF Provisioning):**
   - *Pros:* No SoftAP switch needed.
   - *Cons:* Requires a companion app or WebBluetooth browser and conflicts with NimBLE central-only compile flags (`CONFIG_BT_NIMBLE_ROLE_PERIPHERAL_DISABLED`).

## Consequences

- **Positive:** Zero new dependencies, ~0 B runtime RAM overhead during normal riding, zero Wi-Fi passwords compiled into firmware binaries, and seamless phone setup via standard captive portal popup.
- **Negative / Risks:** Entering portal mode briefly pauses BLE bridging until setup completes or is cancelled (~2 s clean reboot on save).
- **Follow-ups:** Implement pure-C++ `wifi_config` (form decoding, HTML escaping, provisioning state machine) + host tests first, then `wifi_portal` and `main.cpp` integration.
