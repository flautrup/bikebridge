# Spec 000: BikeBridge Project Vision

- **Status:** Review
- **Milestone:** Overview (M1–M5)
- **Related Plan:** [Plan 001 — Hardware Pinout, PlatformIO & Display/Touch HAL Alignment](../plans/001-display-touch-hal-alignment.md)
- **Related ADRs:** [ADR 0001 — Platform and Architecture](../adr/0001-platform-and-architecture.md), [ADR 0002 — Display and Touch Stack](../adr/0002-display-and-touch-stack.md)

## 1. Problem & Goal

Indoor cycling setups often suffer from Bluetooth Low Energy (BLE) range limits, OS Bluetooth stack instability, or device connection limits (e.g., Apple TV's BLE slot limit). **BikeBridge** solves this by running on a compact, standalone **ESP32-2424S012C** round touchscreen module placed near the bike:

1. Connects as a BLE Central to nearby cycling equipment (smart trainer, heart rate monitor, power meter, speed/cadence sensor).
2. Exposes bridged GATT services over Wi-Fi using **Wahoo Direct Connect (DIRCON / `_wahoo-fitness-tnp._tcp` on TCP port 36866)** so training apps (Zwift, TrainerRoad, Wahoo SYSTM, Rouvy, etc.) see a rock-solid network trainer/sensor connection.
3. Displays real-time connection status, live cycling telemetry (watts, cadence, HR), and touch controls on the 1.28" 240×240 GC9A01 round display with CST816S capacitive touch.

## 2. Planned Milestones

1. **M1 — DIRCON Protocol Core (`lib/dircon`):** Pure C++ packet framing, UUID encoding, service/characteristic table, and comprehensive host-side unit tests.
2. **M2 — Wi-Fi, mDNS & DIRCON TCP Server:** Wi-Fi connectivity, `_wahoo-fitness-tnp._tcp` advertisement, TCP:36866 server, and mock trainer handshake verified with a real cycling app.
3. **M3 — BLE Central & Bridge Core:** NimBLE scanning, auto-connect, GATT discovery, and bidirectional forwarding (telemetry notifications + FTMS Control Point writes).
4. **M4 — Round Display & Touch UI:** GC9A01 + CST816S driver integration, low-RAM partial rendering, status/telemetry views, and touch interaction (rescan, reconnect, settings).
5. **M5 — 1:1 Raw BLE-to-DIRCON Pass-Through:** Dynamic GATT service/characteristic mirroring of real trainer + HR peripherals (unlocking native Tacx Neo 2T **`0xFC82` Zwift Virtual Shifting** and `6E40FEC1` Tacx Road Feel over DIRCON), dynamic mDNS service advertisement, passive dashboard telemetry snooping, and an NVS-persisted touchscreen `RAW 1:1` / `FTMS` mode toggle.
6. **M6 — Provisioning & Resilience:** Wi-Fi captive portal provisioning (`BikeBridge-Setup` AP + NVS credentials), OTA/diagnostics polish, and long-ride hardening.

## 3. Decisions from Initial Planning

- [x] **M3 BLE equipment priority:** Smart trainer (FTMS) + Heart Rate strap (HRS) combined — primary test hardware: **Tacx Neo 2T** smart trainer + **Wahoo** HR strap.
- [x] **Primary DIRCON test client:** Zwift.
- [x] **Wi-Fi credential provisioning:** Compile-time gitignored `include/secrets.h` for M2, then captive portal + NVS persistence in M5.
- [x] **M4 graphics & touch stack:** `LovyanGFX` + `LVGL` (v8.3) + `CST816S`, aligned with [SolintegMonitorEsp32](https://github.com/flautrup/SolintegMonitorEsp32) (see [ADR 0002](../adr/0002-display-and-touch-stack.md)).
