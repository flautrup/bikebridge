# ADR 0002: Display, Touch, and PlatformIO Stack Alignment with SolintegMonitorEsp32

- **Status:** Accepted
- **Date:** 2026-12-19

## Context

BikeBridge targets the **ESP32-2424S012C** (ESP32-C3 + GC9A01 240×240 round SPI IPS display + CST816S I2C capacitive touch). A known-working reference firmware for this exact physical board exists at [flautrup/SolintegMonitorEsp32](https://github.com/flautrup/SolintegMonitorEsp32).

Comparing BikeBridge's initial scaffold against `SolintegMonitorEsp32` revealed several concrete hardware and configuration differences:

1. **Critical SPI MISO Pin Quirk:** BikeBridge currently defines `kLcdMisoPin = -1`, whereas `SolintegMonitorEsp32` defines `TFT_MISO = 8` explicitly to prevent an ESP32-C3 `spiAttachMISO` runtime crash when initializing LovyanGFX on `SPI2_HOST`.
2. **Graphics & Touch Libraries:** BikeBridge had not yet selected a graphics stack (Open Question #4 in [Spec 000](../specs/000-project-vision.md)) and had an outdated comment referencing `lovyan01/LovyanGFX`. `SolintegMonitorEsp32` proves that `lvgl/lvgl@^8.3.9` + `lovyan03/LovyanGFX@^1.1.12` + `fbiego/CST816S@^1.1.1` work reliably together on this board with `huge_app.csv` and DMA-backed partial strip rendering.
3. **GC9A01 Panel Parameters:** Working panel configuration requires `SPI2_HOST`, `80 MHz` write / `20 MHz` read, `spi_3wire = true`, `SPI_DMA_CH_AUTO`, `invert = true`, `readable = false`, `bus_shared = false`, and active-high backlight on `GPIO 3`.
4. **LVGL Build Configuration:** `SolintegMonitorEsp32` configures LVGL via PlatformIO `build_flags` (`LV_CONF_SKIP=1`, `LV_COLOR_DEPTH=16`, `LV_COLOR_16_SWAP=1`, `LV_MEM_SIZE=32768`, and Montserrat 24/32/48 fonts) instead of a separate `lv_conf.h` file.

## Decision

1. **Adopt the proven graphics and touch library stack** in `[env:esp32-2424s012c]`:
   - `lvgl/lvgl @ ^8.3.9`
   - `lovyan03/LovyanGFX @ ^1.1.12`
   - `fbiego/CST816S @ ^1.1.1`
   - *(Do not add `ArduinoJson`, as BikeBridge uses binary BLE GATT and DIRCON frames.)*
2. **Align board pinout and SPI/panel settings** in `include/board_esp32_2424s012c.h` and `docs/HARDWARE.md` with `SolintegMonitorEsp32`:
   - Set `kLcdMisoPin = 8` (required to prevent `spiAttachMISO` crash on ESP32-C3).
   - Keep `kLcdSclkPin = 6`, `kLcdMosiPin = 7`, `kLcdCsPin = 10`, `kLcdDcPin = 2`, `kLcdRstPin = -1`, `kLcdBacklightPin = 3`, `kTouchSdaPin = 4`, `kTouchSclPin = 5`, `kTouchRstPin = 1`, `kTouchIntPin = 0`, `kTouchI2cAddress = 0x15`.
   - Record `kLcdSpiFreqWriteHz = 80'000'000` and `kLcdSpiFreqReadHz = 20'000'000` in `include/board_esp32_2424s012c.h`.
3. **Adopt `SolintegMonitorEsp32`'s PlatformIO LVGL flags** (`LV_CONF_SKIP=1`, `LV_COLOR_DEPTH=16`, `LV_COLOR_16_SWAP=1`, `LV_MEM_SIZE=32768`, `LV_FONT_MONTSERRAT_24/32/48=1`, `-I include`, `-I src`) while preserving BikeBridge's C++17 flags, USB-CDC flags, `[env:native]` test environment, and repo-local `boards/esp32-2424S012C.json`.
4. **Implement a thin ESP32 Display/Touch HAL** (`src/display_hal.h`, `src/display_hal.cpp`) that binds LovyanGFX (`Panel_GC9A01` + `Bus_SPI` with DMA) and `CST816S` into LVGL, keeping `lib/` strictly free of Arduino, LovyanGFX, CST816S, and LVGL dependencies.

## Alternatives Considered

1. **Direct LovyanGFX drawing without LVGL:** Uses less Flash (~150–250 KB less) and RAM (~32–50 KB less), but requires hand-rolling widgets, text wrapping, touch hit-testing, and swipe gestures, and diverges from the user's known-working reference stack.
2. **Relying on a globally installed PlatformIO board JSON (omitting `boards/esp32-2424S012C.json`):** `SolintegMonitorEsp32` relies on an `esp32-2424S012C.json` copied into `~/.platformio/platforms/espressif32/boards/`. Keeping BikeBridge's repo-local `boards/esp32-2424S012C.json` makes builds reproducible on clean machines and CI.

## Consequences

- **Positive:** Immediate confidence in hardware bring-up on `esp32-2424S012C` with known-working pins, SPI DMA config, color inversion, backlight control, and touch wiring.
- **Positive:** Resolves Open Question #4 in [Spec 000](../specs/000-project-vision.md) early so M4 UI work has a verified foundation.
- **Negative / Risks:** Double-buffered `240×20` LVGL draw buffers (`2 × 240 × 20 × 2 = 19,200` bytes) plus `LV_MEM_SIZE = 32,768` bytes reserve ~51 KB of static RAM before Wi-Fi + NimBLE are enabled in M2/M3.
- **Follow-ups:** Measure actual static RAM/Flash usage right after linking LVGL + LovyanGFX + CST816S, and re-check free heap when Wi-Fi (M2) and NimBLE (M3) are added. If heap headroom gets tight under Wi-Fi + BLE, we can switch LVGL to a single `240×20` buffer (saves 9.6 KB) or reduce `LV_MEM_SIZE` to `24576` / `16384` without changing the HAL API.
