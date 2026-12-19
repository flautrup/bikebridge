#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "bridge_core/mock_trainer.h"
#include "dircon/protocol.h"
#include "dircon/uuid.h"

namespace bikebridge::core {

inline constexpr std::size_t kTacxFecFrameBytes = 13;

// Tacx FE-C over BLE UUIDs (verified against Tacx Neo 2T & JuergenLeber/SHIFTR).
inline constexpr dircon::Uuid128 kUuidTacxFecService = dircon::Uuid128::FromBytes({
    0x6E, 0x40, 0xFE, 0xC1, 0xB5, 0xA3, 0xF3, 0x93,
    0xE0, 0xA9, 0xE5, 0x0E, 0x24, 0xDC, 0xCA, 0x9E,
});
inline constexpr dircon::Uuid128 kUuidTacxFecNotify = dircon::Uuid128::FromBytes({
    0x6E, 0x40, 0xFE, 0xC2, 0xB5, 0xA3, 0xF3, 0x93,
    0xE0, 0xA9, 0xE5, 0x0E, 0x24, 0xDC, 0xCA, 0x9E,
});
inline constexpr dircon::Uuid128 kUuidTacxFecWrite = dircon::Uuid128::FromBytes({
    0x6E, 0x40, 0xFE, 0xC3, 0xB5, 0xA3, 0xF3, 0x93,
    0xE0, 0xA9, 0xE5, 0x0E, 0x24, 0xDC, 0xCA, 0x9E,
});

// Computes ANT+ serial XOR checksum over bytes[0..len-1].
uint8_t ComputeAntXorChecksum(const uint8_t* data, std::size_t len);

// Validates a 13-byte ANT+ FE-C serial frame (sync 0xA4, len 0x09, XOR checksum).
bool ValidateTacxFecFrame(dircon::ConstByteSpan frame);

// Encodes 13-byte ANT+ FE-C command frames for 6E40FEC3.
std::size_t EncodeTacxFecTargetPower(uint16_t quarter_watts, dircon::ByteSpan out);
std::size_t EncodeTacxFecTrackResistance(uint16_t fec_grade, uint8_t rolling_resistance,
                                         dircon::ByteSpan out);
std::size_t EncodeTacxFecBasicResistance(uint8_t half_percent, dircon::ByteSpan out);

struct FtmsToTacxResult {
  bool has_fec_command = false;
  std::array<uint8_t, kTacxFecFrameBytes> fec_frame{};

  bool has_ftms_response = false;
  std::array<uint8_t, kFtmsControlPointResponseBytes> ftms_response{};
};

// Stateful pure-C++ bidirectional translator between Tacx FE-C over BLE (6E40FEC2/6E40FEC3)
// and standard FTMS (0x2AD2 Indoor Bike Data / 0x2AD9 Control Point).
class TacxFecBridge {
 public:
  void Reset();

  // Consumes a 13-byte notification from 6E40FEC2.
  // Updates cached speed (Page 0x10) or cadence/power (Page 0x19).
  // When Page 0x19 is decoded, encodes an 8-byte FTMS Indoor Bike Data (0x2AD2) payload into
  // ftms_ibd_out and returns 8; otherwise returns 0.
  std::size_t HandleFecNotification(dircon::ConstByteSpan fec_frame, dircon::ByteSpan ftms_ibd_out);

  // Translates an incoming Zwift FTMS Control Point (0x2AD9) write into an optional 13-byte
  // Tacx FE-C command (for 6E40FEC3) and a 3-byte FTMS Control Point Response (0x80).
  FtmsToTacxResult TranslateFtmsControlPoint(dircon::ConstByteSpan ftms_write) const;

  // Builds a safe 0.00% grade (0x4E20, crr=0xFF) reset command for client disconnect.
  static std::size_t BuildFlatGradeReset(dircon::ByteSpan out);

  uint16_t LastSpeedKmhX100() const { return speed_kmh_x100_; }
  uint16_t LastCadenceRpmX2() const { return cadence_rpm_x2_; }
  int16_t LastPowerWatts() const { return power_watts_; }

 private:
  uint16_t speed_kmh_x100_ = 0;
  uint16_t cadence_rpm_x2_ = 0;
  int16_t power_watts_ = 0;
};

}  // namespace bikebridge::core
