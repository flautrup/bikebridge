# Spec 007: Boot Splash Screen & Project Branding (Chainlink Signal)

- **Status:** Implemented
- **Milestone:** M4.1 (Branding & Boot Experience)
- **Related Plan:** [Plan 007 — Boot Splash Screen & Project Branding](../plans/007-boot-splash-and-branding.md)
- **Related Specs:** [Spec 006 — M4 Round Display & Touch UI](006-round-display-touch-ui.md)
- **Related ADRs:** [ADR 0002 — Display and Touch Stack](../adr/0002-display-and-touch-stack.md)

## 1. Problem & Goal

Right now, on power-up BikeBridge jumps directly to the live Dashboard showing placeholder `--` metrics while BLE scanning and Wi-Fi association are still starting up. In addition, the repository and documentation do not yet have an official visual identity.

The goal is to adopt the approved **Chainlink Signal** logo (two interlocking white wheels bridged by a horizontal span, three electric-cyan `#00D4FF` wireless arcs overhead, and two-tone `BIKEBRIDGE` typography on `#0D0D0D`) across both:

1. **Repository Branding (`docs/assets/` + `README.md`):** Crisp scalable SVG and PNG assets for GitHub and documentation.
2. **Firmware Boot Splash Screen (`esp32-2424S012C`):** Display the exact Chainlink Signal artwork as a Flash-resident LVGL RGB565 splash screen immediately after display init, hiding cold-boot Wi-Fi/BLE bring-up latency and smoothly fading into Screen 0 (Dashboard) once ready.

## 2. Scope

### In Scope
- **Project Branding Assets (`docs/assets/` + `README.md`):**
  - `docs/assets/bikebridge-logo.svg` — Hand-authored geometric SVG of the Chainlink Signal mark + wordmark on `#0D0D0D`.
  - `docs/assets/bikebridge-logo.png` — 512×512 PNG source asset of the approved Chainlink Signal artwork.
  - Embed the logo cleanly in `README.md`.
- **Reproducible LVGL Bitmap Generator (`scripts/gen_splash_asset.py`):**
  - Converts `docs/assets/bikebridge-logo.png` into a Flash-resident `lv_img_dsc_t` C++ asset (`src/assets/splash_logo.{h,cpp}`) at `240×240` px in `LV_IMG_CF_TRUE_COLOR` RGB565 format with big-endian byte swap matching `LV_COLOR_16_SWAP=1`.
  - Normalizes near-black background pixels to exact `#0D0D0D` so the bitmap matches the M4 dark HUD palette seamlessly.
- **Pure-C++ Splash Lifecycle Policy (`lib/bridge_core/ui_model.{h,cpp}`):**
  - `SplashPolicy` state machine managing the non-blocking boot splash timeout (`2000 ms` default) and optional tap-to-dismiss behavior, with host-side Unity tests in `test/test_native/test_ui_model.cpp`.
- **LVGL Boot Splash Integration (`src/ui.{h,cpp}`, `src/main.cpp`):**
  - Render the splash screen immediately after `display::Init()` (before `BleCentral::Begin()` and `net::InitWifi()`).
  - Keep Wi-Fi and BLE initialization non-blocking while the splash is shown.
  - Dismiss automatically after `2000 ms` (or immediately on tap) with a smooth `250 ms` fade (`LV_SCR_LOAD_ANIM_FADE_ON`) into Screen 0 (Dashboard), deleting the splash LVGL screen automatically (`auto_del = true`) so its widget memory returns to the LVGL pool.

### Out of Scope
- Runtime logo/theme switching on the device.
- Animated multi-frame boot videos or GIF decoders.
- Custom 3D-printed enclosure STL files.

## 3. Functional Requirements

- **FR-1 (Immediate Boot Visibility):** The Chainlink Signal splash screen must render on the GC9A01 display right after `display::Init()`, before BLE and Wi-Fi initialization complete, so the user sees immediate visual confirmation on power-on.
- **FR-2 (Circular Bezel Fit):** The `240×240` RGB565 splash image must keep both the interlocking-wheels emblem and `BIKEBRIDGE` wordmark comfortably inside the `r = 120` circular bezel (`≥ 20 px` radial safe margin) with exact `#0D0D0D` background.
- **FR-3 (Non-Blocking Startup):** Showing the splash screen must **not** call `delay()` to block BLE scanning or Wi-Fi connection; `setup()` finishes immediately and `loop()` drives both network/BLE polling and splash expiration concurrently.
- **FR-4 (Timeout & Tap-to-Dismiss):** The splash transitions to Screen 0 (Dashboard) automatically after `2000 ms` from `ShowSplash()`, or earlier if the user taps the splash screen. A tap that dismisses the splash must not trigger any underlying Dashboard or Picker button.
- **FR-5 (Clean Transition & Memory Reclamation):** Transitioning from splash to Dashboard uses a `250 ms` fade animation (`LV_SCR_LOAD_ANIM_FADE_ON`) with `auto_del = true` so the splash LVGL screen object is destroyed once hidden.
- **FR-6 (Compile-Time Color Format Safety):** `src/assets/splash_logo.cpp` must assert `LV_COLOR_DEPTH == 16` and `LV_COLOR_16_SWAP == 1` at compile time so any future color-format change in `platformio.ini` fails loudly instead of rendering inverted colors.
- **FR-7 (Repository Branding):** `docs/assets/bikebridge-logo.svg` and `docs/assets/bikebridge-logo.png` are committed in the repo and displayed at the top of `README.md`.

## 4. Non-Functional & Hardware Constraints

- **Flash Impact:** `240 × 240 × 2 = 115,200 B` (~112.5 KB) stored in `.rodata` Flash (`const` array, zero RAM copy). On the `huge_app.csv` 3.14 MB partition (currently `45.6%` / `1,434,834 B`), total Flash becomes ~`49.3%` (~`1.55 MB`), leaving > 1.5 MB headroom.
- **RAM Impact:** `0 B` additional static SRAM for pixel data (read directly from memory-mapped Flash by LVGL during DMA line flush). Temporary splash LVGL screen uses `< 200 B` inside the existing `32,768 B` `LV_MEM_SIZE` pool and is freed automatically after transition (`auto_del = true`). Runtime `ESP.getFreeHeap()` remains unaffected (`> 55 KB`).
- **Coexistence / Latency:** Single-pass SPI DMA flush takes `< 15 ms`; zero impact on Wi-Fi or NimBLE radio timing.
- **Host-Test Isolation:** `SplashPolicy` lives in `lib/bridge_core/` with zero LVGL/Arduino dependencies and is verified via `pio test -e native`.

## 5. Interfaces & Data Contracts

### Pure-C++ `SplashPolicy` (`lib/bridge_core/include/bridge_core/ui_model.h`)
```cpp
class SplashPolicy {
 public:
  static constexpr uint32_t kDefaultDurationMs = 2000;

  explicit SplashPolicy(uint32_t duration_ms = kDefaultDurationMs);

  void Start(uint32_t now_ms);
  void RequestDismiss();
  bool IsActive() const;

  // Returns true on the exact poll where the splash should transition away.
  bool PollShouldDismiss(uint32_t now_ms);
};
```

### LVGL Flash Asset (`src/assets/splash_logo.h`)
```cpp
#pragma once
#include <lvgl.h>

namespace bikebridge::assets {
extern const lv_img_dsc_t kSplashLogo;
}
```

### UI Adapter Additions (`src/ui.h`)
- `void ShowSplash();` — Creates the splash screen displaying `assets::kSplashLogo` (centered on `#0D0D0D`) with a click handler for tap-to-dismiss, and loads it immediately.
- `void DismissSplash();` — Fades from the splash screen to Screen 0 (`Dashboard`) with `auto_del = true` and marks splash inactive.
- `bool IsSplashActive();` — Returns whether the splash screen is currently visible.
- `bool ConsumeSplashDismissRequest();` — Returns true once if the user tapped the splash screen to skip it.

## 6. Acceptance Criteria

- [x] AC-1: `docs/assets/bikebridge-logo.svg`, `docs/assets/bikebridge-logo.png`, and `scripts/gen_splash_asset.py` exist in the repository, and `README.md` displays the logo cleanly.
- [x] AC-2: `SplashPolicy` passes host-side Unity unit tests in `test/test_native/test_ui_model.cpp` (start, active window, timeout expiration, early tap dismiss, idempotent dismissal, `uint32_t` tick wraparound) via `pio test -e native`.
- [x] AC-3: `pio run -e esp32-2424s012c` builds cleanly with zero warnings, static RAM unchanged (~`34.1%`), and Flash within budget (`< 52%`).
- [x] AC-4 (Hardware QA): On `esp32-2424S012C`, powering on immediately displays the crisp Chainlink Signal logo centered inside the round bezel with accurate white/cyan colors (no byte-swap tint), then fades smoothly to Screen 0 (Dashboard) after 2 s (or immediately on tap) while Wi-Fi/BLE connect in the background.

## 7. Resolved Questions

- [x] **Logo design:** Chainlink Signal (minimal interlocking white wheels + horizontal bridge span + 3 electric-cyan `#00D4FF` wireless arcs + two-tone `BIKEBRIDGE` wordmark on `#0D0D0D`), selected by user.
- [x] **Firmware rendering method:** Flash-resident LVGL RGB565 bitmap (`PROGMEM` / `const`, zero extra RAM), selected by user.
- [x] **SDLC structure:** Separate Spec/Plan 007 approved before editing firmware files, selected by user.
