#include "bridge_core/bridge_controller.h"

#include <array>
#include <cstring>

#include "bridge_core/ble_telemetry.h"
#include "bridge_core/mock_trainer.h"

namespace bikebridge::core {
namespace {

dircon::ConstByteSpan LiteralSpan(const char* text) {
  return {reinterpret_cast<const uint8_t*>(text), std::strlen(text)};
}

}  // namespace

bool BridgeController::PopulateDefaultGattTable(dircon::GattTable& table) const {
  using namespace bikebridge::dircon;

  // 1. Fitness Machine Service (FTMS 0x1826)
  if (!table.AddService(uuids::kServiceFtms)) {
    return false;
  }
  const uint8_t default_features[8] = {0x02, 0x40, 0x00, 0x00, 0x0E, 0x20, 0x00, 0x00};
  const uint8_t default_training_status[2] = {0x00, 0x01};  // Idle
  const uint8_t default_res_range[6] = {0x00, 0x00, 0x64, 0x00, 0x01, 0x00};
  const uint8_t default_power_range[6] = {0x00, 0x00, 0xD0, 0x07, 0x01, 0x00};

  if (!table.AddCharacteristic(uuids::kServiceFtms, uuids::kCharFtmsFeature, char_prop::kRead,
                               {default_features, sizeof(default_features)}) ||
      !table.AddCharacteristic(uuids::kServiceFtms, uuids::kCharIndoorBikeData,
                               char_prop::kNotify) ||
      !table.AddCharacteristic(uuids::kServiceFtms, uuids::kCharTrainingStatus,
                               char_prop::kRead | char_prop::kNotify,
                               {default_training_status, sizeof(default_training_status)}) ||
      !table.AddCharacteristic(uuids::kServiceFtms, uuids::kCharSupportedResistanceRange,
                               char_prop::kRead, {default_res_range, sizeof(default_res_range)}) ||
      !table.AddCharacteristic(uuids::kServiceFtms, uuids::kCharSupportedPowerRange,
                               char_prop::kRead,
                               {default_power_range, sizeof(default_power_range)}) ||
      !table.AddCharacteristic(uuids::kServiceFtms, uuids::kCharFtmsControlPoint,
                               char_prop::kWrite | char_prop::kIndicate) ||
      !table.AddCharacteristic(uuids::kServiceFtms, uuids::kCharFtmsStatus, char_prop::kNotify)) {
    return false;
  }

  // 2. Heart Rate Service (HRS 0x180D)
  if (!table.AddService(uuids::kServiceHrs)) {
    return false;
  }
  const uint8_t default_body_loc[1] = {0x01};  // Chest
  if (!table.AddCharacteristic(uuids::kServiceHrs, uuids::kCharHeartRateMeasurement,
                               char_prop::kNotify) ||
      !table.AddCharacteristic(uuids::kServiceHrs, uuids::kCharBodySensorLocation, char_prop::kRead,
                               {default_body_loc, sizeof(default_body_loc)})) {
    return false;
  }

  // 3. Device Information Service (DIS 0x180A)
  if (!table.AddService(uuids::kServiceDis)) {
    return false;
  }
  if (!table.AddCharacteristic(uuids::kServiceDis, uuids::kCharManufacturerName, char_prop::kRead,
                               LiteralSpan("BikeBridge")) ||
      !table.AddCharacteristic(uuids::kServiceDis, uuids::kCharModelNumber, char_prop::kRead,
                               LiteralSpan("ESP32-C3 Bridge")) ||
      !table.AddCharacteristic(uuids::kServiceDis, uuids::kCharSerialNumber, char_prop::kRead,
                               LiteralSpan("BB-0001")) ||
      !table.AddCharacteristic(uuids::kServiceDis, uuids::kCharFirmwareRevision, char_prop::kRead,
                               LiteralSpan("0.3.0"))) {
    return false;
  }

  return true;
}

void BridgeController::SetTrainerConnected(bool connected) {
  trainer_connected_ = connected;
  if (!connected) {
    telemetry_.has_power = false;
    telemetry_.has_cadence = false;
    telemetry_.has_speed = false;
    fec_snooper_.Reset();
  }
}

void BridgeController::SetHrConnected(bool connected) {
  hr_connected_ = connected;
  if (!connected) {
    telemetry_.has_hr = false;
  }
}

void BridgeController::OnNotification(const dircon::Uuid128& char_uuid,
                                      dircon::ConstByteSpan payload, uint32_t now_ms) {
  auto apply_ibd = [&](dircon::ConstByteSpan ibd_span) {
    ParsedIndoorBikeData parsed{};
    if (ParseIndoorBikeData(ibd_span, parsed)) {
      if (parsed.has_power) {
        telemetry_.has_power = true;
        telemetry_.power_watts = parsed.power_watts;
      }
      if (parsed.has_cadence) {
        telemetry_.has_cadence = true;
        telemetry_.cadence_rpm_x2 = parsed.cadence_rpm_x2;
      }
      if (parsed.has_speed) {
        telemetry_.has_speed = true;
        telemetry_.speed_kmh_x100 = parsed.speed_kmh_x100;
      }
      telemetry_.last_trainer_ms = now_ms;
    }
  };

  if (char_uuid == dircon::uuids::kCharIndoorBikeData) {
    apply_ibd(payload);
  } else if (char_uuid == kUuidTacxFecNotify) {
    std::array<uint8_t, kIndoorBikeDataBytes> ibd{};
    const std::size_t n = fec_snooper_.HandleFecNotification(payload, {ibd.data(), ibd.size()});
    if (n == kIndoorBikeDataBytes) {
      apply_ibd({ibd.data(), n});
    }
  } else if (char_uuid == dircon::uuids::kCharCyclingPowerMeasurement) {
    int16_t watts = 0;
    if (ParseCyclingPowerMeasurement(payload, watts)) {
      telemetry_.has_power = true;
      telemetry_.power_watts = watts;
      telemetry_.last_trainer_ms = now_ms;
    }
  } else if (char_uuid == dircon::uuids::kCharHeartRateMeasurement) {
    uint16_t bpm = 0;
    if (ParseHeartRateMeasurement(payload, bpm)) {
      telemetry_.has_hr = true;
      telemetry_.heart_rate_bpm = bpm;
      telemetry_.last_hr_ms = now_ms;
    }
  }
}

void BridgeController::ExpireStale(uint32_t now_ms, uint32_t timeout_ms) {
  if ((telemetry_.has_power || telemetry_.has_cadence || telemetry_.has_speed) &&
      (now_ms - telemetry_.last_trainer_ms >= timeout_ms)) {
    telemetry_.has_power = false;
    telemetry_.has_cadence = false;
    telemetry_.has_speed = false;
  }
  if (telemetry_.has_hr && (now_ms - telemetry_.last_hr_ms >= timeout_ms)) {
    telemetry_.has_hr = false;
  }
}

BridgeState BridgeController::ComputeState() const {
  if (dircon_client_connected_) {
    return BridgeState::kBridging;
  }
  if (dircon_advertising_) {
    return BridgeState::kDirconAdvertising;
  }
  if (trainer_connected_ || hr_connected_) {
    return BridgeState::kBleConnected;
  }
  if (ble_scanning_) {
    return BridgeState::kScanningBle;
  }
  return BridgeState::kIdle;
}

}  // namespace bikebridge::core
