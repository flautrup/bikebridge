#pragma once

#include <cstdint>

namespace bikebridge::board {

// Board: esp32-2424S012C (ESP32-C3, 1.28" 240x240 GC9A01 IPS, CST816S Touch)
inline constexpr char kBoardName[] = "esp32-2424S012C";

// Display (GC9A01 over SPI)
inline constexpr int16_t kDisplayWidth = 240;
inline constexpr int16_t kDisplayHeight = 240;
inline constexpr int8_t kLcdSclkPin = 6;
inline constexpr int8_t kLcdMosiPin = 7;
// GPIO 8 is required on ESP32-C3 to avoid an spiAttachMISO runtime exception in LovyanGFX.
inline constexpr int8_t kLcdMisoPin = 8;
inline constexpr int8_t kLcdCsPin = 10;
inline constexpr int8_t kLcdDcPin = 2;
inline constexpr int8_t kLcdRstPin = -1;
inline constexpr int8_t kLcdBacklightPin = 3;
inline constexpr uint32_t kLcdSpiFreqWriteHz = 80'000'000;
inline constexpr uint32_t kLcdSpiFreqReadHz = 20'000'000;

// Touch Controller (CST816S over I2C)
inline constexpr uint8_t kTouchI2cAddress = 0x15;
inline constexpr int8_t kTouchSdaPin = 4;
inline constexpr int8_t kTouchSclPin = 5;
inline constexpr int8_t kTouchIntPin = 0;
inline constexpr int8_t kTouchRstPin = 1;

}  // namespace bikebridge::board
