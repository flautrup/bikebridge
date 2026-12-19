#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "dircon/gatt_table.h"
#include "dircon/protocol.h"
#include "dircon/session.h"
#include "dircon/uuid.h"

namespace bikebridge::core {

inline constexpr std::size_t kIndoorBikeDataBytes = 8;
inline constexpr std::size_t kHeartRateMeasurementBytes = 2;
inline constexpr std::size_t kFtmsControlPointResponseBytes = 3;

struct MockTelemetry {
  uint16_t speed_kmh_x100 = 3200;  // 32.00 km/h
  uint16_t cadence_rpm_x2 = 170;   // 85.0 rpm
  int16_t power_watts = 185;       // 185 W
  uint8_t heart_rate_bpm = 142;    // 142 BPM
  int16_t erg_target_watts = 185;
  int16_t sim_grade_x100 = 0;  // 0.00%
  bool erg_active = false;
  bool control_granted = false;
};

// Encodes BLE FTMS Indoor Bike Data (0x2AD2): flags 0x0044 (Speed + Cadence + Power) in LE.
// Returns kIndoorBikeDataBytes (8), or 0 if out is too small.
std::size_t EncodeIndoorBikeData(uint16_t speed_kmh_x100, uint16_t cadence_rpm_x2,
                                 int16_t power_watts, dircon::ByteSpan out);

// Encodes BLE Heart Rate Measurement (0x2A37): 8-bit BPM format (flags 0x00, bpm).
// Returns kHeartRateMeasurementBytes (2), or 0 if out is too small.
std::size_t EncodeHeartRateMeasurement(uint8_t bpm, dircon::ByteSpan out);

// Pure-C++ simulated FTMS + HRS smart trainer for M2 Wi-Fi/DIRCON end-to-end validation.
class MockTrainer {
 public:
  // Registers FTMS (0x1826), HRS (0x180D), and DIS (0x180A) services and characteristics.
  bool PopulateGattTable(dircon::GattTable& table) const;

  // Returns SessionCallbacks bound to this MockTrainer instance (handles 0x2AD9 writes).
  dircon::SessionCallbacks Callbacks();

  // Advances simulated riding telemetry by 1 second (called at 1 Hz).
  void Step1Hz();

  // Pops a pending FTMS Control Point (0x2AD9) 0x80 indication payload if present.
  // Returns payload length (3) or 0 if none pending.
  std::size_t TakePendingIndication(dircon::Uuid128& char_uuid_out, dircon::ByteSpan out);

  const MockTelemetry& Telemetry() const { return telemetry_; }

  void Reset();

 private:
  static bool HandleWriteThunk(void* ctx, const dircon::Uuid128& char_uuid,
                               dircon::ConstByteSpan value, dircon::ByteSpan out_response,
                               std::size_t& out_response_len);
  bool HandleControlPointWrite(dircon::ConstByteSpan value);
  void QueueIndication(uint8_t req_opcode, uint8_t result_code);

  MockTelemetry telemetry_{};
  uint32_t tick_count_ = 0;
  bool has_pending_indication_ = false;
  std::array<uint8_t, kFtmsControlPointResponseBytes> pending_indication_{};
};

}  // namespace bikebridge::core
