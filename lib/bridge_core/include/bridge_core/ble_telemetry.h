#pragma once

#include <cstdint>

#include "dircon/protocol.h"

namespace bikebridge::core {

struct ParsedIndoorBikeData {
  bool has_speed = false;
  uint16_t speed_kmh_x100 = 0;

  bool has_cadence = false;
  uint16_t cadence_rpm_x2 = 0;

  bool has_power = false;
  int16_t power_watts = 0;
};

// Decodes a standard BLE FTMS Indoor Bike Data (0x2AD2) payload following Bluetooth SIG
// FTMS section 4.9 flag ordering. Returns false if the payload is null or truncated.
bool ParseIndoorBikeData(dircon::ConstByteSpan payload, ParsedIndoorBikeData& out);

// Decodes a standard BLE Heart Rate Measurement (0x2A37) payload (both 8-bit and 16-bit BPM).
// Returns false if the payload is null or truncated.
bool ParseHeartRateMeasurement(dircon::ConstByteSpan payload, uint16_t& bpm_out);

// Decodes a standard BLE Cycling Power Measurement (0x2A63) payload (bytes 2..3 = sint16 watts).
// Returns false if the payload is null or shorter than 4 bytes.
bool ParseCyclingPowerMeasurement(dircon::ConstByteSpan payload, int16_t& watts_out);

}  // namespace bikebridge::core
