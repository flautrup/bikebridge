# Hardware Reference — `esp32-2424S012C`

BikeBridge targets the **ESP32-2424S012C** (1.28" round smart display development board).

## Hardware Summary

| Subsystem | Component | Interface / Spec |
| :--- | :--- | :--- |
| **MCU** | ESP32-C3 (RISC-V single-core @ 160 MHz) | 4 MB Flash (`dio`), ~320 KB usable SRAM, 2.4 GHz Wi-Fi + BLE 5.0 |
| **Display** | GC9A01 1.28" Round IPS LCD (240×240, RGB565) | SPI (unidirectional MOSI) + PWM Backlight |
| **Touch** | CST816S Capacitive Touch Controller | I2C + Interrupt + Reset |
| **USB** | USB-C (Native USB-CDC / JTAG) | `ARDUINO_USB_MODE=1`, `ARDUINO_USB_CDC_ON_BOOT=1` |

## GPIO Pinout Map

All firmware code MUST reference these constants via [include/board_esp32_2424s012c.h](../include/board_esp32_2424s012c.h).

### GC9A01 Display (SPI)

| Signal | GPIO | Notes |
| :--- | :---: | :--- |
| `LCD_SCLK` (SCK) | `6` | SPI clock (`SPI2_HOST`, mode 0, 80 MHz write / 20 MHz read) |
| `LCD_MOSI` (SDA) | `7` | SPI data out (`spi_3wire = true`, `SPI_DMA_CH_AUTO`) |
| `LCD_MISO` | `8` | Required on ESP32-C3 to prevent `spiAttachMISO` runtime crash in LovyanGFX |
| `LCD_CS` | `10` | Chip select (active low) |
| `LCD_DC` (RS) | `2` | Data/Command select |
| `LCD_RST` | `-1` | Tied to hardware reset / software reset |
| `LCD_BL` | `3` | Backlight control (active high; `HIGH` on, `LOW` off) |

**Panel & Graphics Stack (`LovyanGFX` + `LVGL` 8.3):**
- Driver settings aligned with [SolintegMonitorEsp32](https://github.com/flautrup/SolintegMonitorEsp32): `Panel_GC9A01`, `240×240`, `invert = true`, `readable = false`, `rgb_order = false`, `dlen_16bit = false`, `bus_shared = false`.
- LVGL uses `LV_COLOR_DEPTH=16`, `LV_COLOR_16_SWAP=1`, `LV_MEM_SIZE=32768`, and double-buffered `240×20` DMA strip flushes via `pushImageDMA`.

### CST816S Touch Controller (I2C)

| Signal | GPIO | Notes |
| :--- | :---: | :--- |
| `TOUCH_SDA` | `4` | I2C data (default address `0x15`) |
| `TOUCH_SCL` | `5` | I2C clock |
| `TOUCH_INT` | `0` | Touch interrupt (active low) |
| `TOUCH_RST` | `1` | Touch controller reset |

> **Hardware verification note:** Board revisions can occasionally differ on backlight polarity or battery ADC pin (`GPIO 0` vs other pins). Verify backlight and touch behavior on the physical board during M4 bring-up and record any revision quirks here.

## Resource & Coexistence Constraints

1. **RAM Budget (~320 KB usable SRAM):**
   - Concurrent Wi-Fi + TCP + mDNS + NimBLE leaves a tight heap budget.
   - **Never** allocate a full 240×240×2-byte framebuffer (115,200 bytes) in RAM. Use partial strip/tile rendering (e.g., 10–20 scanlines ≈ 4.8–9.6 KB) or direct primitive drawing.
   - Use **NimBLE-Arduino** rather than the default Bluedroid stack.
2. **Flash Budget (4 MB):**
   - Use a partition scheme with ample app space (e.g., `huge_app.csv` during early dev or `min_spiffs.csv` if OTA is later added) once Wi-Fi + NimBLE + graphics libraries are linked.
3. **2.4 GHz Radio Coexistence:**
   - ESP32-C3 shares a single 2.4 GHz antenna/radio between Wi-Fi and BLE.
   - Keep BLE scanning passive/duty-cycled once primary sensors are connected so TCP/DIRCON latency stays low and predictable.
4. **Flash Mode:**
   - Use `dio` flash mode in `boards/esp32-2424S012C.json` for reliable booting across ESP32-C3 module variants.
