# Plan 001: Align Hardware Pinout, PlatformIO Setup, and Display/Touch HAL

- **Status:** Done
- **Spec:** [Spec 001 — Hardware Pinout, PlatformIO Setup, and Display/Touch HAL Alignment](../specs/001-display-touch-hal-alignment.md)
- **ADRs:** [ADR 0002 — Display and Touch Stack](../adr/0002-display-and-touch-stack.md)
- **Target Branch / Milestone:** Pre-M1 / M4 Foundation (Hardware Alignment)

## 1. Summary

Align BikeBridge's `esp32-2424S012C` hardware definitions, PlatformIO build configuration, and display/touch driver layer with the known-working [SolintegMonitorEsp32](https://github.com/flautrup/SolintegMonitorEsp32) repository:

- Fix `kLcdMisoPin` (`-1` → `8`) and add SPI write/read frequency constants in `include/board_esp32_2424s012c.h`.
- Configure `platformio.ini` with `lvgl/lvgl@^8.3.9`, `lovyan03/LovyanGFX@^1.1.12`, `fbiego/CST816S@^1.1.1`, and matching LVGL build flags.
- Implement `src/display_hal.h` and `src/display_hal.cpp` (LovyanGFX `Panel_GC9A01` + `Bus_SPI` DMA + `CST816S` + LVGL 8.3 driver binding) and render a minimal boot/touch smoke-test screen from `src/main.cpp`.
- Keep all pure C++ logic in `lib/` and host tests in `test/test_native/` completely isolated from Arduino/LVGL/LovyanGFX headers.

## 2. Architecture & File Changes

| File | Layer (`lib` / `src` / `test` / `docs`) | Purpose |
| :--- | :--- | :--- |
| `include/board_esp32_2424s012c.h` | Hardware constants | Update `kLcdMisoPin = 8`; add `kLcdSpiFreqWriteHz = 80'000'000` and `kLcdSpiFreqReadHz = 20'000'000` |
| `platformio.ini` | Build config | Add `lvgl`, `LovyanGFX`, `CST816S` to `[env:esp32-2424s012c]` `lib_deps` and add matching LVGL `build_flags` |
| `src/display_hal.h` | ESP32-C3 adapter | Declare `bikebridge::display` HAL API (`Init`, `Tick`, `Wake`, `Sleep`, `IsAwake`, `LastTouchMs`) |
| `src/display_hal.cpp` | ESP32-C3 adapter | Implement LovyanGFX `LGFX` (`Panel_GC9A01` + `Bus_SPI` DMA), `CST816S` input driver, LVGL double-buffered flush, and backlight sleep/wake |
| `src/main.cpp` | ESP32-C3 entrypoint | Initialize `display::Init()`, display minimal BikeBridge LVGL boot/status screen with touch counter, call `display::Tick()` in `loop()` |
| `test/test_native/test_smoke.cpp` | Unit tests | Add host-side assertion verifying `board_esp32_2424s012c.h` pinout invariants (e.g., `kLcdMisoPin == 8`, `kLcdBacklightPin == 3`, `kTouchI2cAddress == 0x15`) |
| `docs/HARDWARE.md` | Docs | Update `LCD_MISO` to `8`, document SPI/GC9A01 driver settings, backlight active-high note, and chosen LVGL/LovyanGFX/CST816S stack |
| `docs/specs/000-project-vision.md` | Docs | Mark graphics stack open question resolved and link ADR 0002 |
| `.agents/rules/esp32-c3-constraints.md` | Agent rules | Include `LCD_MISO=8` in the fixed board pinout summary |

## 3. Resource Budget Check

- **New dependencies (ESP32 target only):**
  - `lvgl/lvgl @ ^8.3.9`
  - `lovyan03/LovyanGFX @ ^1.1.12`
  - `fbiego/CST816S @ ^1.1.1`
- **Estimated RAM / Flash impact:**
  - **RAM:** ~51 KB static for LVGL heap (`LV_MEM_SIZE = 32768`) + two `240×20` RGB565 DMA strip buffers (`19,200` B) + small driver structs (~2–4 KB). Leaves ~250+ KB before Wi-Fi/NimBLE are linked.
  - **Flash:** ~250–400 KB added for LVGL + LovyanGFX + Montserrat 24/32/48 fonts + CST816S, easily fitting within `huge_app.csv` (~3.14 MB app partition).
  - Exact RAM/Flash figures will be measured via `pio run -e esp32-2424s012c` and recorded in the Verification Log.

## 4. Tasks

- [x] **Task 1: Align board pinout and SPI constants**
  - Files: `include/board_esp32_2424s012c.h`, `test/test_native/test_smoke.cpp`
  - Changes: Set `kLcdMisoPin = 8` (with comment explaining ESP32-C3 `spiAttachMISO` requirement); add `kLcdSpiFreqWriteHz = 80'000'000` and `kLcdSpiFreqReadHz = 20'000'000`.
  - Tests: Add a Unity test in `test/test_native/test_smoke.cpp` checking the board pinout constants; run `pio test -e native`.

- [x] **Task 2: Align `platformio.ini` dependencies and LVGL build flags**
  - Files: `platformio.ini`
  - Changes: Add `lvgl/lvgl@^8.3.9`, `lovyan03/LovyanGFX@^1.1.12`, and `fbiego/CST816S@^1.1.1` to `[env:esp32-2424s012c]`; add `-D LV_CONF_SKIP=1`, `-D LV_COLOR_DEPTH=16`, `-D LV_COLOR_16_SWAP=1`, `-D LV_MEM_SIZE=32768`, `-D LV_FONT_MONTSERRAT_24=1`, `-D LV_FONT_MONTSERRAT_32=1`, `-D LV_FONT_MONTSERRAT_48=1`, `-I include`, `-I src`; keep `[env:native]` untouched.
  - Tests: Verify dependency resolution and clean build via `pio run -e esp32-2424s012c` and `pio test -e native`.

- [x] **Task 3: Implement `display_hal` for GC9A01 + CST816S + LVGL**
  - Files: `src/display_hal.h`, `src/display_hal.cpp`
  - Changes: Port `SolintegMonitorEsp32`'s working LovyanGFX `LGFX` (`SPI2_HOST`, `spi_3wire=true`, `SPI_DMA_CH_AUTO`, `Panel_GC9A01` with `invert=true`, `readable=false`, `bus_shared=false`), `CST816S`, double-buffered `240×20` DMA LVGL flush callback, pointer input callback, active-high backlight `Wake()`/`Sleep()`, and elapsed-`millis()` `Tick()`. Reference all pins/frequencies from `include/board_esp32_2424s012c.h`.
  - Tests: Compile cleanly with `pio run -e esp32-2424s012c` (zero errors/warnings in `src/`).

- [x] **Task 4: Wire boot/touch smoke-test UI in `src/main.cpp`**
  - Files: `src/main.cpp`
  - Changes: Call `bikebridge::display::Init()`, build a minimal centered LVGL screen (`BikeBridge`, current `BridgeStateName`, and a touch status label that updates on screen tap), and call `bikebridge::display::Tick()` in `loop()`.
  - Tests: Run `pio test -e native` and `pio run -e esp32-2424s012c`, inspect RAM/Flash report.

- [x] **Task 5: Synchronize documentation and rules**
  - Files: `docs/HARDWARE.md`, `docs/specs/000-project-vision.md`, `docs/adr/0002-display-and-touch-stack.md`, `.agents/rules/esp32-c3-constraints.md`
  - Changes: Update `LCD_MISO = 8`, document SPI/GC9A01/LVGL/CST816S config in `docs/HARDWARE.md`, mark ADR 0002 `Accepted`, update `000-project-vision.md` open question, and update `.agents/rules/esp32-c3-constraints.md`.
  - Tests: Re-run full verification (`pio test -e native` + `pio run -e esp32-2424s012c`) and update Verification Log.

## 5. Test & Verification Strategy

- **Host unit tests (`~/.platformio/penv/bin/pio test -e native`):**
  - Existing smoke tests for `dircon` and `bridge_core`.
  - New board pinout invariant test verifying `kLcdMisoPin == 8`, `kLcdSclkPin == 6`, `kLcdMosiPin == 7`, `kLcdCsPin == 10`, `kLcdDcPin == 2`, `kLcdBacklightPin == 3`, `kTouchSdaPin == 4`, `kTouchSclPin == 5`, `kTouchRstPin == 1`, `kTouchIntPin == 0`.
- **Firmware build (`~/.platformio/penv/bin/pio run -e esp32-2424s012c`):**
  - Clean build with zero errors.
  - Record exact Flash and RAM usage in Verification Log.
- **Manual Hardware QA (on `esp32-2424S012C`):**
  1. Flash via `pio run -e esp32-2424s012c -t upload && pio device monitor -e esp32-2424s012c`.
  2. Confirm no `spiAttachMISO` crash on boot and serial logs show display/touch ready.
  3. Confirm backlight turns on, colors are not inverted (dark background, crisp white/colored text), and text is centered on the 240×240 round display.
  4. Tap the touchscreen and confirm touch events register and update the UI.

## 6. Verification Log

- `~/.platformio/penv/bin/pio test -e native`: **PASSED** (3/3 test cases: `test_dircon_constants`, `test_bridge_state_names`, `test_board_pinout_constants`)
- `~/.platformio/penv/bin/pio run -e esp32-2424s012c`: **SUCCESS** (0 warnings/errors; linked `lvgl@8.4.0`, `LovyanGFX@1.3.1`, `CST816S@1.3.0`)
- Flash / RAM usage:
  - **RAM:** `21.1%` (`69,108 / 327,680` bytes)
  - **Flash:** `18.1%` (`567,812 / 3,145,728` bytes on `huge_app.csv`)
- Hardware QA: **PASSED** on `esp32-2424S012C` (`/dev/ttyACM0`, ESP32-C3 rev v0.4, 4 MB XMC flash): clean boot (no `spiAttachMISO` crash), backlight on, correct colors/centering, and CST816S touch interaction verified.
