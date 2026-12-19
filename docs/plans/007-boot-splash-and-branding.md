# Plan 007: Boot Splash Screen & Project Branding (Chainlink Signal)

- **Status:** Done
- **Spec:** [Spec 007 — Boot Splash Screen & Project Branding](../specs/007-boot-splash-and-branding.md)
- **Related ADRs:** [ADR 0002 — Display and Touch Stack](../adr/0002-display-and-touch-stack.md)
- **Target Branch / Milestone:** M4.1 (Branding & Boot Experience)

## 1. Summary

Add the approved **Chainlink Signal** brand assets (`docs/assets/bikebridge-logo.{svg,png}` + `README.md` header), a reproducible RGB565 converter script (`scripts/gen_splash_asset.py`), a host-testable `SplashPolicy` state machine in `lib/bridge_core/`, and a non-blocking Flash-resident LVGL boot splash screen wired into `src/ui.{h,cpp}` and `src/main.cpp`.

## 2. Architecture & File Changes

| File | Layer (`lib` / `src` / `test` / `docs`) | Purpose |
| :--- | :--- | :--- |
| `docs/assets/bikebridge-logo.svg` | Docs / Branding | Clean hand-authored geometric SVG of the Chainlink Signal logo for GitHub & docs |
| `docs/assets/bikebridge-logo.png` | Docs / Branding | 512×512 PNG source raster of the approved Chainlink Signal artwork |
| `README.md` | Docs | Add centered BikeBridge logo header |
| `scripts/gen_splash_asset.py` | Tooling | Reproducible Pillow script converting `docs/assets/bikebridge-logo.png` → `src/assets/splash_logo.{h,cpp}` (240×240 RGB565, `LV_COLOR_16_SWAP=1`) |
| `src/assets/splash_logo.h`, `src/assets/splash_logo.cpp` | ESP32-C3 Flash asset | Generated `const lv_img_dsc_t kSplashLogo` stored in Flash `.rodata` (0 B extra RAM) with compile-time color-format `static_assert`s |
| `lib/bridge_core/include/bridge_core/ui_model.h`, `src/ui_model.cpp` | Pure C++ (`lib`) | Add `SplashPolicy` (2 s timeout, early tap dismiss, wraparound-safe timing) |
| `test/test_native/test_ui_model.cpp`, `test/test_native/test_smoke.cpp` | Unit tests | Host Unity tests covering `SplashPolicy` lifecycle & edge cases |
| `src/ui.h`, `src/ui.cpp` | ESP32-C3 UI adapter | Add `ShowSplash()`, `DismissSplash()`, `IsSplashActive()`, `ConsumeSplashDismissRequest()`; avoid clobbering splash during `ui::Init()` and auto-delete splash screen on fade-out |
| `src/main.cpp` | ESP32-C3 entrypoint | Show splash immediately after `display::Init()` before BLE/Wi-Fi init; poll `SplashPolicy` in `loop()` to fade smoothly into Dashboard |

## 3. Resource Budget Check

- **New dependencies:** None (reuses `lvgl@8.4` built-in `lv_img` widget; host generator script uses standard Python 3 + Pillow offline at asset-generation time only).
- **Estimated RAM / Flash impact:**
  - **Static RAM:** `+~24 B` (`SplashPolicy` + 2 pointers/flags) → total static RAM stays `~34.1%` (`~111.9 KB / 327.7 KB`).
  - **LVGL Pool:** Temporary splash screen (`lv_obj` + `lv_img`) uses `< 200 B` out of `32,768 B` and is automatically freed (`auto_del = true`) after the 250 ms fade-out.
  - **Flash:** `+~115.5 KB` (`240 × 240 × 2 B` RGB565 bitmap + tiny helper code) → total Flash `~49.3%` (`~1.55 MB / 3.15 MB`).

## 4. Tasks

- [x] **Task 1: Add Chainlink Signal branding assets & update `README.md`**
  - Files: `docs/assets/bikebridge-logo.svg`, `docs/assets/bikebridge-logo.png`, `README.md`
  - Changes: Save the approved Chainlink Signal 512×512 PNG, author a clean matching geometric SVG (`#0D0D0D` badge, `#FFFFFF` interlocking wheels & bridge span, `#00D4FF` wireless arcs, two-tone `BIKEBRIDGE` wordmark), and display it cleanly at the top of `README.md`.
  - Tests: Verify SVG validity and visual alignment against the approved artwork.

- [x] **Task 2: Create RGB565 asset generator and generate Flash-resident `splash_logo`**
  - Files: `scripts/gen_splash_asset.py`, `src/assets/splash_logo.h`, `src/assets/splash_logo.cpp`
  - Changes: Write `scripts/gen_splash_asset.py` to resize `docs/assets/bikebridge-logo.png` cleanly to `240×240`, normalize near-black background pixels to `#0D0D0D`, encode RGB565 with byte-swap (`LV_COLOR_16_SWAP=1`), and emit `src/assets/splash_logo.{h,cpp}` with `static_assert(LV_COLOR_DEPTH == 16 && LV_COLOR_16_SWAP == 1)`. Run the script to generate the C++ asset files.
  - Tests: Verify generated array size equals `240 * 240 * 2 = 115,200` bytes and spot-check RGB565 values for `#0D0D0D`, `#FFFFFF`, and `#00D4FF`.

- [x] **Task 3: Implement pure-C++ `SplashPolicy` in `lib/bridge_core/` + host unit tests**
  - Files: `lib/bridge_core/include/bridge_core/ui_model.h`, `lib/bridge_core/src/ui_model.cpp`, `test/test_native/test_ui_model.cpp`, `test/test_native/test_smoke.cpp`
  - Changes: Implement `SplashPolicy` (`Start`, `RequestDismiss`, `IsActive`, `PollShouldDismiss`) with wraparound-safe elapsed-time comparison and one-shot dismissal semantics.
  - Tests: Add Unity tests for normal 2 s timeout, early tap dismiss, repeated `PollShouldDismiss` idempotence, and `uint32_t` millisecond rollover; run `~/.platformio/penv/bin/pio test -e native`.

- [x] **Task 4: Wire boot splash screen into `src/ui.{h,cpp}` and `src/main.cpp` & verify**
  - Files: `src/ui.h`, `src/ui.cpp`, `src/main.cpp`, `docs/specs/007-boot-splash-and-branding.md`, `docs/plans/007-boot-splash-and-branding.md`
  - Changes:
    - Add `ShowSplash()`, `DismissSplash()`, `IsSplashActive()`, and `ConsumeSplashDismissRequest()` in `src/ui.{h,cpp}`.
    - Ensure `ui::Init()` builds all 4 main screens without preempting an active splash screen, and `DismissSplash()` fades smoothly to `g_screens[0]` (`LV_SCR_LOAD_ANIM_FADE_ON`, `250 ms`, `auto_del = true`).
    - In `src/main.cpp`, call `ui::ShowSplash()` + `display::Tick()` immediately after `display::Init()` (before `BleCentral::Begin()` and `net::InitWifi()`), start `SplashPolicy`, and poll dismissal in `loop()` (suppressing splash-tap spillover and ignoring sleep during splash).
  - Tests: Run `~/.platformio/penv/bin/pio test -e native` and `~/.platformio/penv/bin/pio run -e esp32-2424s012c`; verify zero warnings and record exact RAM/Flash usage in Verification Log.

## 5. Test & Verification Strategy

- **Host unit tests (`~/.platformio/penv/bin/pio test -e native`):**
  - All 30 existing tests + new `SplashPolicy` tests.
- **Firmware build (`~/.platformio/penv/bin/pio run -e esp32-2424s012c`):**
  - Clean build with `-Wall -Wextra` (zero warnings), static RAM ~`34.1%`, Flash `< 52%`.
- **Manual Hardware QA (on `esp32-2424S012C`):**
  1. Power on / reset board and confirm Chainlink Signal logo appears immediately inside the round bezel with crisp white rings, bright electric-cyan arcs, and `#0D0D0D` background (no RGB565 color-swap distortion).
  2. Verify the splash fades smoothly to Screen 0 (Dashboard) after ~2 seconds without stalling Wi-Fi or BLE connection.
  3. Reset again and tap during the splash — verify immediate smooth fade to Dashboard with no accidental button press.

## 6. Verification Log

*(Filled in during the Implementation Phase before marking Done.)*

- `pio test -e native`: PASSED (`38/38` tests, 0 warnings, `0.43 s`)
- `pio run -e esp32-2424s012c`: SUCCESS (0 project warnings, `54.13 s`)
- Flash / RAM usage: RAM `38.8%` (`127,124 / 327,680 B`, exactly `+24 B` static RAM over M6), Flash `51.3%` (`1,614,708 / 3,145,728 B`, includes 115.2 KB Flash-resident RGB565 splash)
- Hardware QA (boot splash display, color fidelity, fade & tap-to-skip): Verified on `esp32-2424S012C` (`heap = 58,208 B`, `min_heap = 56,016 B` after auto-delete; crisp Chainlink Signal colors & smooth fade to Dashboard).
