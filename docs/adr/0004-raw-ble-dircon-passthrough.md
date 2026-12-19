# ADR 0004: 1:1 Raw BLE-to-DIRCON GATT Pass-Through Architecture

- **Status:** Accepted
- **Date:** 2026-12-19

## Context

During M3.1 hardware validation with a **Tacx Neo 2T** smart trainer, **Wahoo TRACKR HR D025**, and **Zwift**, the translated FE-C ↔ FTMS bridge (`0x1826`) delivered live power, cadence, heart rate, and ERG/SIM resistance control, but Zwift reported that the trainer **did not support Virtual Shifting**.

Inspecting the Tacx Neo 2T's real GATT table revealed that the Neo 2T natively exposes:
- `0x1816` (Cycling Speed & Cadence)
- `0x1818` (Cycling Power)
- `6E40FEC1-B5A3-F393-E0A9-E50E24DCCA9E` (Tacx FE-C over BLE, including Road Feel)
- `0xFC82` (**Zwift Virtual Shifting** service: `00000002-...` Notify, `00000003-...` Write Without Response, `00000004-...` Indicate)
- `0x180A` (Device Information)

Because M3.1 exposed a fixed synthetic GATT table (`0x1826`, `0x180D`, `0x180A`), Zwift never discovered `0xFC82` or `6E40FEC1` over DIRCON.

## Decision

1. **Dynamic 1:1 GATT Mirroring as Default Mode (`BridgeMode::kRawPassthrough`):**
   - When the trainer and/or HR strap connect over NimBLE, BikeBridge dynamically mirrors their real GATT services and characteristics (excluding BLE internal `0x1800` GAP and `0x1801` GATT) into `dircon::GattTable` and re-advertises mDNS `ble-service-uuids` dynamically.
   - All DIRCON operations (`0x01` Discover Services, `0x02` Discover Characteristics, `0x03` Read, `0x04` Write, `0x05` Enable/Disable Notifications, `0x06` Unsolicited Notification) are proxied 1:1 by exact 128-bit UUID to the owning BLE peripheral (`trainer_client_` or `hr_client_`).
   - Write mode honors each characteristic's BLE capability (`writeValue(..., response = !canWriteNoResponse())`), and subscription honors `canNotify()` vs `canIndicate()` (critical for `0xFC82` `00000004-...` Sync TX indications).
2. **Retain M3.1 Translated Mode as Selectable Fallback (`BridgeMode::kFtmsTranslated`):**
   - Persist `bridge_mode` (`raw` vs `ftms`) in NVS (`"bb_cfg"`) and expose a touchscreen toggle on the **Bridge Status** screen so the user can switch back to synthetic FTMS translation for apps that only speak `0x1826` over DIRCON.
3. **Passive Dashboard Telemetry Snooping:**
   - In `kRawPassthrough`, BLE notifications are forwarded raw without rewriting UUIDs/payloads, while `BridgeController::OnNotification()` passively parses `6E40FEC2` (Tacx FE-C), `0x2AD2` (FTMS), `0x2A63` (CPS), and `0x2A37` (HRS) so the M4 round touchscreen dashboard continues showing live Watts, Cadence, and BPM.
4. **Expanded Zero-Heap Limits:**
   - Increase `GattTable::kMaxServices` (`8 → 12`), `GattTable::kMaxCharacteristics` (`32 → 48`, using `uint64_t` subscription mask in `dircon::Session`), and `QueuedNotification::kMaxDataBytes` (`64 → 128`) so full Tacx Neo 2T + HR GATT tables and `0xFC82` protobuf packets fit without truncation or heap allocation.

## Alternatives Considered

1. **Emulate Zwift Virtual Shifting (`0xFC82`) in Firmware (like SHIFTR):**
   - *Pros:* Could add virtual shifting to older trainers lacking native `0xFC82`.
   - *Cons:* Complex protobuf state machine, fragile to Zwift protocol changes, and unnecessary on trainers like Tacx Neo 2T that already implement native `0xFC82` in firmware.
2. **Replace FTMS Translated Mode Entirely:**
   - *Pros:* Slightly simpler codebase.
   - *Cons:* Loses fallback compatibility if a non-Zwift training app requires `0x1826` FTMS over DIRCON with a FE-C-only trainer.

## Consequences

- **Positive:** Unlocks native Zwift Virtual Shifting (`0xFC82`), Tacx Road Feel (`6E40FEC1`), native Cycling Power (`0x1818`), and real trainer Device Info (`0x180A`) over Wi-Fi DIRCON while still merging the Wahoo HR strap (`0x180D`) on the same connection.
- **Negative / Risks:** Static RAM increases by ~2.5 KB due to larger zero-heap `GattTable` and `NotificationQueue` buffers; switching modes requires dropping any active DIRCON TCP client so Zwift re-runs GATT service discovery.
- **Follow-ups:** Validate Zwift Virtual Shifting (`0xFC82`) and Road Feel (`6E40FEC1`) live with the Tacx Neo 2T + Zwift Click/Play, then proceed to M6 (Wi-Fi Captive Portal Provisioning).
