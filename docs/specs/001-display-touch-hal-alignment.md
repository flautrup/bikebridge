# Spec 001: Hardware Pinout, PlatformIO Setup, and Display/Touch HAL Alignment

- **Status:** Implemented
- **Milestone:** Pre-M1 / M4 Foundation (Hardware Alignment)
- **Related Plan:** [Plan 001 — Align Hardware Pinout, PlatformIO, and Display/Touch HAL](../plans/001-display-touch-hal-alignment.md)
- **Related ADRs:** [ADR 0001 — Platform and Architecture](../adr/0001-platform-and-architecture.md), [ADR 0002 — Display and Touch Stack](../adr/0002-display-and-touch-stack.md)

## 1. Problem & Goal

Before implementing DIRCON networking and BLE bridging, we want BikeBridge's board pinout, PlatformIO configuration, graphics libraries, and display/touch drivers to match the known-working [SolintegMonitorEsp32](https://github.com/flautrup/SolintegMonitorEsp32) project for the `esp32-2424S012C` board.

Success means:
1. Pinouts and SPI/panel settings match the proven working hardware configuration (specifically fixing `LCD_MISO = GPIO 8` to avoid the ESP32-C3 `spiAttachMISO` crash).
2. `platformio.ini` uses the same graphics and touch libraries (`lvgl`, `LovyanGFX`, `CST816S`) and LVGL build flags, while keeping BikeBridge's C++17 and `[env:native]` host unit test setup intact.
3. A minimal, clean `display_hal` driver in `src/` initializes GC9A01 + CST816S + LVGL and renders a boot/touch smoke-test screen so the physical board can be verified immediately.

## 2. Scope

### In Scope
- Updating `include/board_esp32_2424s012c.h` with `kLcdMisoPin = 8` and SPI clock constants (`80 MHz` write, `20 MHz` read).
- Updating `platformio.ini` (`[env:esp32-2424s012c]`) with `lvgl/lvgl@^8.3.9`, `lovyan03/LovyanGFX@^1.1.12`, `fbiego/CST816S@^1.1.1`, and matching LVGL `build_flags`.
- Adding `src/display_hal.h` and `src/display_hal.cpp` implementing LovyanGFX (`Panel_GC9A01` + `Bus_SPI` DMA) + `CST816S` + LVGL display/input drivers and backlight wake/sleep helpers.
- Updating `src/main.cpp` to initialize `display_hal`, show a clean BikeBridge boot/status screen via LVGL, and report touch/tick activity cleanly without breaking serial output.
- Synchronizing `docs/HARDWARE.md`, `docs/specs/000-project-vision.md`, and `.agents/rules/esp32-c3-constraints.md` with the aligned pinout and graphics stack.

### Out of Scope
- Full M4 BikeBridge UI screens (telemetry gauges, BLE device picker, swipe menus) — those remain in M4.
- Wi-Fi, NTP, HTTP, or `ArduinoJson` (Solinteg-specific cloud features).
- Any changes to `lib/dircon` or `lib/bridge_core` protocol logic (which must remain hardware-independent).

## 3. Functional Requirements

- **FR-1 (Pinout Parity):** Display and touch pins in `include/board_esp32_2424s012c.h` must match `SolintegMonitorEsp32`:
  - Display SPI: `SCLK=6`, `MOSI=7`, `MISO=8`, `CS=10`, `DC=2`, `RST=-1`, `BL=3`, `freq_write=80 MHz`, `freq_read=20 MHz`.
  - Touch I2C: `SDA=4`, `SCL=5`, `RST=1`, `INT=0`, address `0x15`.
- **FR-2 (PlatformIO & Library Parity):** `[env:esp32-2424s012c]` in `platformio.ini` must declare `lvgl/lvgl@^8.3.9`, `lovyan03/LovyanGFX@^1.1.12`, `fbiego/CST816S@^1.1.1`, `board_build.partitions = huge_app.csv`, and the matching LVGL build flags (`LV_CONF_SKIP=1`, `LV_COLOR_DEPTH=16`, `LV_COLOR_16_SWAP=1`, `LV_MEM_SIZE=32768`, `LV_FONT_MONTSERRAT_24/32/48=1`).
- **FR-3 (Display & Touch Driver Bring-Up):** `src/display_hal.{h,cpp}` must configure `lgfx::Bus_SPI` (`SPI2_HOST`, `spi_mode=0`, `spi_3wire=true`, `use_lock=true`, `SPI_DMA_CH_AUTO`) and `lgfx::Panel_GC9A01` (`240×240`, `invert=true`, `readable=false`, `bus_shared=false`), initialize `CST816S`, and register LVGL display (DMA `pushImageDMA`) and pointer input drivers.
- **FR-4 (Backlight & Sleep Control):** `display_hal` must drive `kLcdBacklightPin` (`GPIO 3`) high on init/wake and low on sleep, alongside `tft.sleep()` / `tft.wakeup()` and brightness control.
- **FR-5 (Non-Blocking Tick):** `display_tick()` must advance LVGL ticks using elapsed `millis()` (rather than assuming a fixed `delay(5)`), keeping `loop()` compatible with future BLE and TCP event loops.
- **FR-6 (Boot Smoke-Test UI):** `src/main.cpp` must initialize `display_hal` and render a minimal round-centered LVGL status screen showing `"BikeBridge"`, current bridge state (`Idle`), and reacting to touches (updating a touch indicator/counter or waking the display).

## 4. Non-Functional & Hardware Constraints

- **RAM / Flash impact:** LVGL (`LV_MEM_SIZE=32768`) + double partial draw buffer (`2 × 240 × 20 × 2 = 19,200` B) adds ~51 KB of static RAM and ~200–350 KB of Flash (well within `huge_app.csv` ~3 MB app slot; exact numbers will be measured and logged on build).
- **Host-Test Isolation:** `lib/` and `[env:native]` must have zero dependency on `lvgl`, `LovyanGFX`, `CST816S`, or `Arduino.h`. `pio test -e native` must remain fast and pass with 0 failures.
- **No Magic Pin Numbers:** `src/display_hal.cpp` must exclusively use constants from `include/board_esp32_2424s012c.h`.
- **Clean Warnings:** Project code in `src/` must compile cleanly under `-std=gnu++17 -Wall -Wextra`.

## 5. Interfaces & Data Contracts

`src/display_hal.h` (C++ header under `namespace bikebridge::display`):

```cpp
namespace bikebridge::display {

bool Init();
void Tick();
void Wake();
void Sleep();
bool IsAwake();
uint32_t LastTouchMs();

}  // namespace bikebridge::display
```

## 6. Acceptance Criteria

- [x] AC-1: `include/board_esp32_2424s012c.h` matches all `SolintegMonitorEsp32` pinouts (including `kLcdMisoPin = 8`) and SPI frequencies.
- [x] AC-2: `platformio.ini` includes `lvgl/lvgl@^8.3.9`, `lovyan03/LovyanGFX@^1.1.12`, `fbiego/CST816S@^1.1.1`, and the LVGL build flags while keeping `[env:native]` working.
- [x] AC-3: `src/display_hal.{h,cpp}` compiles cleanly and binds LovyanGFX (`Panel_GC9A01` + `Bus_SPI` DMA) + `CST816S` into LVGL using only `board_esp32_2424s012c.h` constants.
- [x] AC-4: `pio test -e native` passes with 0 failures.
- [x] AC-5: `pio run -e esp32-2424s012c` builds cleanly and reports measured RAM/Flash usage.
- [x] AC-6: `docs/HARDWARE.md`, `docs/specs/000-project-vision.md`, and `.agents/rules/esp32-c3-constraints.md` are synchronized with the updated pinout and graphics stack.

## 7. Resolved Questions

- [x] **Flash mode in `boards/esp32-2424S012C.json`:** Keep `dio` (confirmed by user).
- [x] **LVGL Draw Buffers & Heap Headroom:** Keep `SolintegMonitorEsp32`'s double-buffered `240×20` DMA buffers + `LV_MEM_SIZE=32768` as the baseline (measured `21.1%` RAM / `69,108 B` used before Wi-Fi/NimBLE).
