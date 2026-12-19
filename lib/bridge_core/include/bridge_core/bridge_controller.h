#pragma once

#include <cstdint>

#include "bridge_core/bridge_state.h"
#include "bridge_core/tacx_fec.h"
#include "dircon/gatt_table.h"
#include "dircon/protocol.h"
#include "dircon/uuid.h"

namespace bikebridge::core {

struct LiveTelemetry {
  bool has_power = false;
  int16_t power_watts = 0;

  bool has_cadence = false;
  uint16_t cadence_rpm_x2 = 0;

  bool has_speed = false;
  uint16_t speed_kmh_x100 = 0;

  bool has_hr = false;
  uint16_t heart_rate_bpm = 0;

  uint32_t last_trainer_ms = 0;
  uint32_t last_hr_ms = 0;
};

// Pure-C++ coordinator tracking Trainer (FTMS) + Heart Rate (HRS) BLE slots,
// live parsed telemetry freshness, and overall BridgeState.
class BridgeController {
 public:
  static constexpr uint32_t kDefaultTelemetryTimeoutMs = 5000;

  // Populates a stable FTMS (0x1826) + HRS (0x180D) + DIS (0x180A) virtual GATT table
  // with safe defaults until live BLE sensors connect and refresh static read values.
  bool PopulateDefaultGattTable(dircon::GattTable& table) const;

  void SetBleScanning(bool scanning) { ble_scanning_ = scanning; }
  void SetTrainerConnected(bool connected);
  void SetHrConnected(bool connected);
  void SetDirconAdvertising(bool advertising) { dircon_advertising_ = advertising; }
  void SetDirconClientConnected(bool connected) { dircon_client_connected_ = connected; }

  // Updates live parsed telemetry when a raw BLE notification/indication arrives.
  void OnNotification(const dircon::Uuid128& char_uuid, dircon::ConstByteSpan payload,
                      uint32_t now_ms);

  // Clears stale telemetry flags when sensors stop sending updates for timeout_ms.
  void ExpireStale(uint32_t now_ms, uint32_t timeout_ms = kDefaultTelemetryTimeoutMs);

  BridgeState ComputeState() const;

  bool IsBleScanning() const { return ble_scanning_; }
  bool IsTrainerConnected() const { return trainer_connected_; }
  bool IsHrConnected() const { return hr_connected_; }
  bool IsDirconAdvertising() const { return dircon_advertising_; }
  bool IsDirconClientConnected() const { return dircon_client_connected_; }
  const LiveTelemetry& Telemetry() const { return telemetry_; }

 private:
  bool ble_scanning_ = false;
  bool trainer_connected_ = false;
  bool hr_connected_ = false;
  bool dircon_advertising_ = false;
  bool dircon_client_connected_ = false;
  LiveTelemetry telemetry_{};
  TacxFecBridge fec_snooper_{};
};

}  // namespace bikebridge::core
