# Spec 005: M3.1 — Tacx Neo 2T FE-C over BLE (`6E40FEC1`) ↔ FTMS Bridge

- **Status:** Implemented
- **Milestone:** M3.1 (Tacx Neo 2T Protocol Support)
- **Related Plan:** [Plan 005 — Implement Tacx FE-C over BLE to FTMS Bridge](../plans/005-tacx-fec-ftms-bridge.md)
- **Related ADRs:** [ADR 0001 — Platform and Architecture](../adr/0001-platform-and-architecture.md), [ADR 0003 — NimBLE BLE Central & Coexistence](../adr/0003-nimble-ble-central-and-coexistence.md)

## 1. Problem & Goal

On-device diagnostic logs captured from the user's **Tacx Neo 2T** revealed its exact BLE GATT service table:

- `0x1816` — Cycling Speed & Cadence (CSCS)
- `0x1818` — Cycling Power Service (CPS)
- **`6E40FEC1-B5A3-F393-E0A9-E50E24DCCA9E`** — **Tacx FE-C over BLE** (ANT+ FE-C encapsulated in BLE)
- `0x180A` — Device Information Service

Notably, the Tacx Neo 2T **does not expose BLE FTMS (`0x1826`)** on its GATT server. Because Zwift over DIRCON expects standard **FTMS (`0x1826`)** for Power, Cadence, Speed, and Controllable (ERG/SIM) resistance, BikeBridge must support **both**:
1. Native **FTMS (`0x1826`)** trainers via direct passthrough (already implemented in M3), and
2. **Tacx FE-C over BLE (`6E40FEC1`)** trainers (such as the **Tacx Neo 2T**) via a pure-C++, host-unit-tested **FE-C ↔ FTMS translator** in `lib/bridge_core/`.

## 2. Scope

### In Scope
- **Pure C++ Tacx FE-C ↔ FTMS Translator (`lib/bridge_core/tacx_fec.{h,cpp}`):**
  - 13-byte ANT+ serial frame parser (`0xA4 0x09 <msg_id> <ch> <page[8]> <xor_checksum>`) with checksum verification.
  - Telemetry decoder for **ANT+ FE-C Page `0x10`** (General FE Data: speed in `0.001 m/s` → `0.01 km/h`) and **Page `0x19`** (Specific Trainer Data: instantaneous cadence `rpm` → `0.5 rpm` + 12-bit instantaneous power `W`), producing standard **FTMS Indoor Bike Data (`0x2AD2`)** payloads.
  - Control translator converting incoming **Zwift FTMS Control Point (`0x2AD9`)** writes into 13-byte Tacx FE-C frames for **`6E40FEC3`** + immediate 3-byte FTMS **`0x80` indication** responses:
    - `0x00` Request Control / `0x01` Reset / `0x07` Start / `0x08` Stop → FTMS `0x80 <op> 0x01` (Success)
    - `0x04` Set Target Resistance Level → **FE-C Page `0x30`** (Basic Resistance)
    - `0x05` Set Target Power (Zwift ERG `int16_t` W) → **FE-C Page `0x31`** (Target Power, `watts * 4` quarter-watts LE)
    - `0x11` Set Indoor Bike Simulation Parameters (Zwift SIM grade `0.01%`, crr) → **FE-C Page `0x33`** (Track Resistance, `grade = 20000 + grade_x100` LE, `crr_fec = crr * 2` or `0xFF`)
- **ESP32 `BleCentral` Dual-Backend Trainer Support (`src/ble_central.{h,cpp}`):**
  - In `ConnectTrainer()`: try FTMS (`0x1826`) first; if absent, connect to Tacx FE-C (`6E40FEC1-B5A3-F393-E0A9-E50E24DCCA9E`), subscribe to TX notify (`6E40FEC2`), and cache RX write (`6E40FEC3`).
  - Translate incoming `6E40FEC2` notifications into `0x2AD2` Indoor Bike Data inside `Poll()` before pushing to `DirconServer` and `BridgeController` (keeping NimBLE callbacks thin and lock-safe).
  - Translate Zwift's `0x2AD9` writes into `6E40FEC3` writes and queue the corresponding `0x80` FTMS Control Point indication back to Zwift via `NotificationQueue`!
- **Host Unit Tests (`test/test_native/test_tacx_fec.cpp`):**
  - Golden byte tests for ANT+ XOR checksum, Page `0x10` speed, Page `0x19` power/cadence (including `0xFF` / `0xFFF` invalid sentinels), Page `0x30`/`0x31`/`0x33` command encoding (including negative downhill & positive uphill SIM grades), and end-to-end FTMS `0x2AD2` output verification.
- **Docs Update (`docs/PROTOCOL_NOTES.md`):**
  - Document the Tacx Neo 2T BLE GATT table and FE-C ↔ FTMS mapping.

### Out of Scope
- Tacx Road Feel proprietary commands (`fe03a000-...`) — standard FE-C Page `0x33` handles Zwift SIM resistance cleanly.
- BLE device picker UI / NVS saved MAC addresses (Milestones M4 & M5).

## 3. Functional Requirements

- **FR-1 (ANT+ Serial Framing & Checksum):** Every Tacx FE-C frame is 13 bytes: `{0xA4, 0x09, msg_id, channel, page[0..7], checksum}`, where `checksum = XOR(bytes[0..11])`. Reject frames with wrong length, wrong sync/len bytes, or bad checksum.
- **FR-2 (FE-C → FTMS `0x2AD2` Translation):**
  - Page `0x10` (16): extract `uint16_t` LE speed at `page[4..5]` (`0.001 m/s`, `0xFFFF` = invalid); convert to `0.01 km/h` via `(raw * 36 + 50) / 100`.
  - Page `0x19` (25): extract cadence at `page[2]` (`1 rpm`, `0xFF` = invalid → `0`) and 12-bit instantaneous power `page[5] | ((page[6] & 0x0F) << 8)` (`1 W`, `0xFFF` = invalid → `0`). Emit standard 8-byte FTMS `0x2AD2` (`EncodeIndoorBikeData`) on every valid Page `0x19` (combining with the latest cached speed from Page `0x10`).
- **FR-3 (FTMS `0x2AD9` → FE-C `6E40FEC3` Translation — Cross-Checked Against `JuergenLeber/SHIFTR`):**
  - `0x05` Set Target Power (`int16_t` LE watts, clamped `0..2000 W`): emit 13-byte Page `0x31` `{0xA4, 0x09, 0x4E, 0x05, 0x31, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, lo(w*4), hi(w*4), xor}` (`110 W` → `A4 09 4E 05 31 FF FF FF FF FF B8 01 91`, `115 W` → `A4 09 4E 05 31 FF FF FF FF FF CC 01 E5`) and FTMS response `{0x80, 0x05, 0x01}`.
  - `0x11` Set Indoor Bike Sim (7 B: `op, wind_le16, grade_x100_le16, crr, cw`): clamp `grade_x100` to `[-20000, +20000]`, compute `uint16_t fec_grade = static_cast<uint16_t>(0x4E20 + grade_x100)`, pass `crr` (`0xFF` when `0`), emit 13-byte Page `0x33` `{0xA4, 0x09, 0x4E, 0x05, 0x33, 0xFF, 0xFF, 0xFF, 0xFF, lo(fec_grade), hi(fec_grade), fec_crr, xor}` (`0%` → `A4 09 4E 05 33 FF FF FF FF 20 4E FF 44`) and FTMS response `{0x80, 0x11, 0x01}`.
  - `0x04` Set Target Resistance Level (`int16_t` LE `0.1` units, clamped `0..1000`): map `0..100.0%` → `0..200` (`0.5%` steps), emit Page `0x30` `{0xA4, 0x09, 0x4E, 0x05, 0x30, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, res_half_pct, xor}` and FTMS response `{0x80, 0x04, 0x01}`.
  - `0x00` Request Control / `0x01` Reset / `0x07` Start / `0x08` Stop: emit FTMS response `{0x80, op, 0x01}` (`0x01` Reset also sends `0.00%` track resistance `0x4E20` to release ERG/climb resistance).
  - Unsupported opcodes: emit FTMS response `{0x80, op, 0x02}` (Op Code Not Supported).
  - Return the 3-byte `{0x80, op, result}` both in the DIRCON `0x04` Write Response payload (matching `SHIFTR` / `QDomyos-Zwift`) and as a `0x06` notification if subscribed.
- **FR-4 (Automatic Backend Selection & Disconnect Safety in `BleCentral`):**
  - If a connected trainer exposes `0x1826` (FTMS), use native FTMS passthrough.
  - Else if it exposes `6E40FEC1-B5A3-F393-E0A9-E50E24DCCA9E` with `6E40FEC2` (Notify) and `6E40FEC3` (Write/WriteNoResp), select the Tacx FE-C backend, writing `6E40FEC3` with `response = false` (matching `SHIFTR`).
  - When a DIRCON client disconnects while a Tacx FE-C trainer is connected, send a `0.00%` grade (`0x4E20`, `crr = 0xFF`) reset frame to `6E40FEC3` so the Neo 2T does not remain stuck in ERG or climb resistance.

## 4. Non-Functional & Hardware Constraints

- **RAM / Flash Impact:** Pure C++ `TacxFecBridge` state is < 32 bytes static RAM and ~2 KB Flash; zero heap allocations.
- **Host-Test Isolation:** `lib/bridge_core/tacx_fec.{h,cpp}` uses zero Arduino/NimBLE headers.

## 5. Acceptance Criteria

- [x] AC-1: `tacx_fec` passes host unit tests in `pio test -e native` covering ANT+ checksum validation, Page `0x10`/`0x19` → `0x2AD2` conversion, invalid sentinel handling, and FTMS `0x00`/`0x04`/`0x05`/`0x11` → Page `0x30`/`0x31`/`0x33` + `0x80` indication translation.
- [x] AC-2: `pio run -e esp32-2424s012c` compiles cleanly with zero warnings.
- [x] AC-3 (Hardware QA): On `esp32-2424S012C`, BikeBridge connects to the user's **Tacx Neo 2T** via `6E40FEC1` AND **HR strap** via `0x180D`, streams live Power/Cadence/Speed + HR into **Zwift** (no "No Signal"), and controls Neo 2T resistance in Zwift ERG and SIM modes.
