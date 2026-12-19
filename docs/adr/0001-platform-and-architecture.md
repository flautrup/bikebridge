# ADR 0001: Firmware Platform, Board Config, and Host-Testable Architecture

- **Status:** Accepted
- **Date:** 2026-12-19

## Context

BikeBridge targets the **ESP32-2424S012C** (ESP32-C3, GC9A01 240×240 round SPI display, CST816S I2C touch) and will be developed using an AI SDLC with explicit Planning and Implementation phases.

Key engineering needs:
1. Fast, deterministic automated verification during AI Implementation phases without requiring physical hardware attached for every logic edit.
2. Low RAM/Flash overhead so concurrent Wi-Fi + TCP + mDNS + BLE + 240×240 UI fit comfortably within the ESP32-C3's ~320 KB usable SRAM.
3. Clean board configuration matching the `esp32-2424S012C` hardware.

## Decision

1. **Build System & Framework:** Use **PlatformIO** (`espressif32`) with the **Arduino** framework for rapid library ecosystem access (NimBLE-Arduino, LovyanGFX/Arduino_GFX, CST816S, ESPmDNS).
2. **Board Definition:** Maintain a repo-local custom board definition in `boards/esp32-2424S012C.json` configured for `esp32c3`, 4 MB flash, `dio` flash mode, and native USB-CDC serial.
3. **BLE Stack:** Plan to use **NimBLE-Arduino** (rather than Bluedroid) to minimize RAM/Flash footprint under concurrent Wi-Fi + BLE.
4. **Layered Host-Testable Architecture:**
   - Pure C++17 protocol and state-machine modules live under `lib/` (`lib/dircon/`, `lib/bridge_core/`) with zero ESP32/Arduino includes.
   - Host unit tests live in `test/test_native/` and run via PlatformIO's `[env:native]` environment using Unity.
   - ESP32-C3 hardware/network/UI adapters live in `src/`.

## Alternatives Considered

1. **Standalone ESP-IDF (`idf.py`):** Stronger low-level control over FreeRTOS/coexistence, but slower setup and fewer plug-and-play drivers for GC9A01/CST816S; PlatformIO is already installed locally.
2. **All code in `src/` tested only on hardware:** Makes AI-driven TDD slow and error-prone, especially for binary protocol parsing (DIRCON framing and BLE GATT codecs).

## Consequences

- **Positive:** Protocol parsing and routing bugs are caught in milliseconds via `pio test -e native` locally and in CI.
- **Positive:** Clear boundaries make AI planning and task scoping unambiguous (`lib/` vs `src/`).
- **Negative / Risks:** Thin adapter interfaces are needed between `lib/` and ESP32 networking/NimBLE callbacks; RAM usage must still be monitored as libraries are added in M2–M4.
