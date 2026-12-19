#include "bridge_core/mock_trainer.h"

#include <cstring>

namespace bikebridge::core {
namespace {

constexpr uint8_t kFtmsOpRequestControl = 0x00;
constexpr uint8_t kFtmsOpReset = 0x01;
constexpr uint8_t kFtmsOpSetTargetPower = 0x05;
constexpr uint8_t kFtmsOpStartOrResume = 0x07;
constexpr uint8_t kFtmsOpStopOrPause = 0x08;
constexpr uint8_t kFtmsOpSetIndoorBikeSim = 0x11;
constexpr uint8_t kFtmsOpResponseCode = 0x80;

constexpr uint8_t kFtmsResultSuccess = 0x01;
constexpr uint8_t kFtmsResultNotSupported = 0x02;
constexpr uint8_t kFtmsResultInvalidParam = 0x03;

constexpr int16_t kMinPowerWatts = 0;
constexpr int16_t kMaxPowerWatts = 2000;

int16_t ReadLeInt16(const uint8_t* p) {
  const uint16_t raw =
      static_cast<uint16_t>(static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8));
  return static_cast<int16_t>(raw);
}

void WriteLeUint16(uint8_t* p, uint16_t v) {
  p[0] = static_cast<uint8_t>(v & 0xFFU);
  p[1] = static_cast<uint8_t>((v >> 8) & 0xFFU);
}

dircon::ConstByteSpan LiteralSpan(const char* text) {
  return {reinterpret_cast<const uint8_t*>(text), std::strlen(text)};
}

}  // namespace

std::size_t EncodeIndoorBikeData(uint16_t speed_kmh_x100, uint16_t cadence_rpm_x2,
                                 int16_t power_watts, dircon::ByteSpan out) {
  if (out.data == nullptr || out.size < kIndoorBikeDataBytes) {
    return 0;
  }
  // Flags: bit 0 = 0 (Instantaneous Speed present), bit 2 = 1 (Cadence), bit 6 = 1 (Power).
  constexpr uint16_t kFlags = 0x0044;
  WriteLeUint16(out.data + 0, kFlags);
  WriteLeUint16(out.data + 2, speed_kmh_x100);
  WriteLeUint16(out.data + 4, cadence_rpm_x2);
  WriteLeUint16(out.data + 6, static_cast<uint16_t>(power_watts));
  return kIndoorBikeDataBytes;
}

std::size_t EncodeHeartRateMeasurement(uint8_t bpm, dircon::ByteSpan out) {
  if (out.data == nullptr || out.size < kHeartRateMeasurementBytes) {
    return 0;
  }
  out.data[0] = 0x00;  // 8-bit BPM format, no EE / RR-intervals
  out.data[1] = bpm;
  return kHeartRateMeasurementBytes;
}

bool MockTrainer::PopulateGattTable(dircon::GattTable& table) const {
  using namespace bikebridge::dircon;

  // 1. Fitness Machine Service (FTMS 0x1826)
  if (!table.AddService(uuids::kServiceFtms)) {
    return false;
  }
  // Machine features: Cadence (bit 1) + Power Measurement (bit 14) = 0x00004002
  // Target features: Resistance (bit 2) + Power Target (bit 3) + Bike Sim (bit 13) = 0x0000200C
  const uint8_t ftms_features[8] = {0x02, 0x40, 0x00, 0x00, 0x0C, 0x20, 0x00, 0x00};
  const uint8_t res_range[6] = {0x00, 0x00, 0x64, 0x00, 0x01, 0x00};    // 0..100, step 1
  const uint8_t power_range[6] = {0x00, 0x00, 0xD0, 0x07, 0x01, 0x00};  // 0..2000 W, step 1 W

  if (!table.AddCharacteristic(uuids::kServiceFtms, uuids::kCharFtmsFeature, char_prop::kRead,
                               {ftms_features, sizeof(ftms_features)}) ||
      !table.AddCharacteristic(uuids::kServiceFtms, uuids::kCharIndoorBikeData,
                               char_prop::kNotify) ||
      !table.AddCharacteristic(uuids::kServiceFtms, uuids::kCharSupportedResistanceRange,
                               char_prop::kRead, {res_range, sizeof(res_range)}) ||
      !table.AddCharacteristic(uuids::kServiceFtms, uuids::kCharSupportedPowerRange,
                               char_prop::kRead, {power_range, sizeof(power_range)}) ||
      !table.AddCharacteristic(uuids::kServiceFtms, uuids::kCharFtmsControlPoint,
                               char_prop::kWrite | char_prop::kIndicate) ||
      !table.AddCharacteristic(uuids::kServiceFtms, uuids::kCharFtmsStatus, char_prop::kNotify)) {
    return false;
  }

  // 2. Heart Rate Service (HRS 0x180D)
  if (!table.AddService(uuids::kServiceHrs)) {
    return false;
  }
  const uint8_t body_loc[1] = {0x01};  // Chest
  if (!table.AddCharacteristic(uuids::kServiceHrs, uuids::kCharHeartRateMeasurement,
                               char_prop::kNotify) ||
      !table.AddCharacteristic(uuids::kServiceHrs, uuids::kCharBodySensorLocation, char_prop::kRead,
                               {body_loc, sizeof(body_loc)})) {
    return false;
  }

  // 3. Device Information Service (DIS 0x180A)
  if (!table.AddService(uuids::kServiceDis)) {
    return false;
  }
  if (!table.AddCharacteristic(uuids::kServiceDis, uuids::kCharManufacturerName, char_prop::kRead,
                               LiteralSpan("BikeBridge")) ||
      !table.AddCharacteristic(uuids::kServiceDis, uuids::kCharModelNumber, char_prop::kRead,
                               LiteralSpan("ESP32-C3 DIRCON")) ||
      !table.AddCharacteristic(uuids::kServiceDis, uuids::kCharSerialNumber, char_prop::kRead,
                               LiteralSpan("BB-0001")) ||
      !table.AddCharacteristic(uuids::kServiceDis, uuids::kCharFirmwareRevision, char_prop::kRead,
                               LiteralSpan("0.2.0"))) {
    return false;
  }

  return true;
}

dircon::SessionCallbacks MockTrainer::Callbacks() {
  dircon::SessionCallbacks cbs{};
  cbs.user_ctx = this;
  cbs.on_write = &MockTrainer::HandleWriteThunk;
  return cbs;
}

void MockTrainer::Reset() {
  telemetry_ = MockTelemetry{};
  tick_count_ = 0;
  has_pending_indication_ = false;
}

void MockTrainer::Step1Hz() {
  ++tick_count_;
  // Small deterministic wave (-4..+4) so Zwift shows natural live variation.
  const int wave = static_cast<int>(tick_count_ % 8U) - 4;

  if (telemetry_.erg_active) {
    int32_t p = static_cast<int32_t>(telemetry_.erg_target_watts) + (wave / 2);
    if (p < kMinPowerWatts) {
      p = kMinPowerWatts;
    } else if (p > kMaxPowerWatts) {
      p = kMaxPowerWatts;
    }
    telemetry_.power_watts = static_cast<int16_t>(p);
  } else {
    // In SIM mode, adjust baseline 185 W slightly by grade (+10 W per 1.00% grade).
    int32_t p = 185 + (static_cast<int32_t>(telemetry_.sim_grade_x100) / 10) + wave;
    if (p < 80) {
      p = 80;
    } else if (p > 600) {
      p = 600;
    }
    telemetry_.power_watts = static_cast<int16_t>(p);
  }

  telemetry_.cadence_rpm_x2 = static_cast<uint16_t>(170 + wave);  // ~83..87 rpm
  const int32_t speed = 2200 + (static_cast<int32_t>(telemetry_.power_watts) * 6);
  telemetry_.speed_kmh_x100 = static_cast<uint16_t>(speed < 0 ? 0 : (speed > 6500 ? 6500 : speed));
  const int32_t hr = 135 + (static_cast<int32_t>(telemetry_.power_watts) / 25) + (wave / 2);
  telemetry_.heart_rate_bpm = static_cast<uint8_t>(hr < 60 ? 60 : (hr > 195 ? 195 : hr));
}

std::size_t MockTrainer::TakePendingIndication(dircon::Uuid128& char_uuid_out,
                                               dircon::ByteSpan out) {
  if (!has_pending_indication_ || out.data == nullptr ||
      out.size < kFtmsControlPointResponseBytes) {
    return 0;
  }
  char_uuid_out = dircon::uuids::kCharFtmsControlPoint;
  std::memcpy(out.data, pending_indication_.data(), kFtmsControlPointResponseBytes);
  has_pending_indication_ = false;
  return kFtmsControlPointResponseBytes;
}

bool MockTrainer::HandleWriteThunk(void* ctx, const dircon::Uuid128& char_uuid,
                                   dircon::ConstByteSpan value, dircon::ByteSpan out_response,
                                   std::size_t& out_response_len) {
  (void)out_response;
  out_response_len = 0;
  auto* self = static_cast<MockTrainer*>(ctx);
  if (self == nullptr) {
    return false;
  }
  if (char_uuid == dircon::uuids::kCharFtmsControlPoint) {
    return self->HandleControlPointWrite(value);
  }
  return false;
}

bool MockTrainer::HandleControlPointWrite(dircon::ConstByteSpan value) {
  if (value.data == nullptr || value.size == 0) {
    return false;
  }
  const uint8_t opcode = value.data[0];
  switch (opcode) {
    case kFtmsOpRequestControl:
      telemetry_.control_granted = true;
      QueueIndication(opcode, kFtmsResultSuccess);
      return true;

    case kFtmsOpReset:
      telemetry_.erg_active = false;
      telemetry_.sim_grade_x100 = 0;
      QueueIndication(opcode, kFtmsResultSuccess);
      return true;

    case kFtmsOpSetTargetPower: {
      if (value.size < 3) {
        QueueIndication(opcode, kFtmsResultInvalidParam);
        return true;
      }
      int16_t target = ReadLeInt16(value.data + 1);
      if (target < kMinPowerWatts || target > kMaxPowerWatts) {
        QueueIndication(opcode, kFtmsResultInvalidParam);
        return true;
      }
      telemetry_.erg_active = true;
      telemetry_.erg_target_watts = target;
      telemetry_.power_watts = target;
      QueueIndication(opcode, kFtmsResultSuccess);
      return true;
    }

    case kFtmsOpStartOrResume:
    case kFtmsOpStopOrPause:
      QueueIndication(opcode, kFtmsResultSuccess);
      return true;

    case kFtmsOpSetIndoorBikeSim: {
      if (value.size < 7) {
        QueueIndication(opcode, kFtmsResultInvalidParam);
        return true;
      }
      telemetry_.erg_active = false;
      telemetry_.sim_grade_x100 = ReadLeInt16(value.data + 3);
      QueueIndication(opcode, kFtmsResultSuccess);
      return true;
    }

    default:
      QueueIndication(opcode, kFtmsResultNotSupported);
      return true;
  }
}

void MockTrainer::QueueIndication(uint8_t req_opcode, uint8_t result_code) {
  pending_indication_[0] = kFtmsOpResponseCode;
  pending_indication_[1] = req_opcode;
  pending_indication_[2] = result_code;
  has_pending_indication_ = true;
}

}  // namespace bikebridge::core
