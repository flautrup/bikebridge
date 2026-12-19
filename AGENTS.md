# BikeBridge — Agent Instructions

BikeBridge is an ESP32-C3 firmware project that bridges Bluetooth Low Energy (BLE) cycling equipment (smart trainers, power meters, heart rate monitors, speed/cadence sensors) to **Wahoo Direct Connect (DIRCON)** over Wi-Fi, with a local status and control UI on a 1.28" round touchscreen display.

## Target Hardware

- **Board:** `esp32-2424S012C` (Sunton 1.28" round display module)
- **MCU:** ESP32-C3 (single-core RISC-V @ 160 MHz, 4 MB Flash, ~320 KB usable SRAM, Wi-Fi + BLE 5)
- **Display:** GC9A01 240x240 IPS round LCD over SPI
- **Touch:** CST816S capacitive touch controller over I2C

See [docs/HARDWARE.md](docs/HARDWARE.md) for the exact GPIO pinout and memory/coexistence constraints, and [docs/PROTOCOL_NOTES.md](docs/PROTOCOL_NOTES.md) for Wahoo DIRCON and BLE GATT details.

## AI SDLC Process (Mandatory)

All non-trivial work in this repository follows a strict two-phase AI SDLC documented in [docs/SDLC.md](docs/SDLC.md):

1. **Planning Phase** (use skill `sdlc-plan`)
   - Clarify scope, edge cases, memory/protocol constraints, and acceptance criteria.
   - Author or update a specification in `docs/specs/` (and an ADR in `docs/adr/` for architectural decisions).
   - Author an actionable implementation plan in `docs/plans/NNN-<slug>.md` broken into small, testable vertical slices.
   - **Gate:** Stop and obtain explicit user approval of the plan before writing production firmware code.
2. **Implementation Phase** (use skill `sdlc-implement`)
   - Execute only an approved plan in `docs/plans/`, one task at a time.
   - Write or update host-side unit tests (`test/test_native/`) alongside pure C++ logic in `lib/`.
   - Keep plan task checkboxes updated as work completes.
   - **Gate:** Before claiming completion, run both host unit tests and the ESP32-C3 firmware build, and report results (including flash/RAM usage).

Small housekeeping edits (typos, formatting, doc fixes) may skip formal specs/plans, but any new feature, protocol change, or hardware driver integration must go through Planning first.

## Repository Architecture

Keep hardware-independent logic strictly separated from ESP32/Arduino APIs so protocol and state-machine code can be tested natively on the host without flashing hardware:

- `lib/dircon/` — Pure C++ Wahoo Direct Connect framing, mDNS metadata helpers, and packet encode/decode (no `Arduino.h`, no Wi-Fi/BLE headers).
- `lib/bridge_core/` — Pure C++ BLE-to-DIRCON routing, service/characteristic table, and bridge state machine (no `Arduino.h`).
- `include/` — Shared board definitions (`board_esp32_2424s012c.h`) and build configuration headers.
- `src/` — ESP32-C3 firmware adapters (Wi-Fi/mDNS/TCP server, NimBLE central client, GC9A01/CST816S UI, `main.cpp`).
- `test/test_native/` — Host-run Unity unit tests for `lib/`.
- `boards/` — Custom PlatformIO board definitions (`esp32-2424S012C.json`).
- `docs/` — SDLC process, specs, plans, ADRs, templates, hardware & protocol references.

## Build & Test Commands

Use PlatformIO Core (`pio`, or `~/.platformio/penv/bin/pio` if system `pio` is an older distro package):

```bash
# Run fast host-side unit tests (required for every logic change)
pio test -e native

# Build ESP32-C3 firmware for esp32-2424S012C
pio run -e esp32-2424s012c

# Flash and monitor over USB-CDC (when hardware is attached)
pio run -e esp32-2424s012c -t upload && pio device monitor -e esp32-2424s012c
```

## Engineering Standards

- **C++17**, formatted with `.clang-format` (2-space indent, 100-column limit).
- **RAM discipline:** ESP32-C3 runs Wi-Fi + BLE concurrently in ~320 KB SRAM. Prefer static allocation, fixed-size buffers (`std::array`, spans), and `NimBLE-Arduino` over Bluedroid; avoid `String` heap fragmentation in hot loops.
- **No magic pin numbers:** Always reference constants from `include/board_esp32_2424s012c.h`.
- **No secrets in git:** Never commit Wi-Fi SSIDs/passwords; use NVS/runtime provisioning or an ignored `include/secrets.h`.
