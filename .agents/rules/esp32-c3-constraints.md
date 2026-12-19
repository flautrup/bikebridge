---
description: Hardware and memory constraints for ESP32-C3 (esp32-2424S012C) with GC9A01 display, CST816S touch, and concurrent Wi-Fi + BLE.
---

# ESP32-C3 (`esp32-2424S012C`) Constraints

- **Single-core RISC-V & limited RAM (~320 KB SRAM):** Running Wi-Fi + TCP + mDNS + BLE + 240x240 display UI simultaneously leaves tight RAM headroom.
  - Use **NimBLE** (not Bluedroid) for BLE to save ~60-100 KB of RAM and significant flash.
  - Never allocate a full-screen 240x240 16-bit framebuffer (115 KB) in RAM; use partial scanline/strip buffers (e.g., 10-20 lines) when rendering to the GC9A01.
  - Avoid Arduino `String` concatenations and unbounded `std::vector` growth in packet/telemetry hot paths; prefer fixed-size structs and stack/static buffers.
- **Wi-Fi + BLE RF coexistence:** ESP32-C3 shares a single 2.4 GHz radio between Wi-Fi and BLE. Keep BLE scan windows conservative and avoid blocking the main loop or network callbacks with long synchronous SPI display transfers.
- **Fixed board pinout:** Always use `include/board_esp32_2424s012c.h` (`LCD_SCLK=6`, `LCD_MOSI=7`, `LCD_MISO=8`, `LCD_CS=10`, `LCD_DC=2`, `LCD_RST=-1`, `LCD_BL=3`, `TOUCH_SDA=4`, `TOUCH_SCL=5`, `TOUCH_INT=0`, `TOUCH_RST=1`).
- **Host testability boundary:** Code inside `lib/` MUST NOT include `Arduino.h`, `WiFi.h`, `NimBLEDevice.h`, or display/touch headers so `pio test -e native` always stays fast and self-contained.
