#pragma once

#include <cstdint>

namespace bikebridge::core {

enum class BridgeState : uint8_t {
  kIdle = 0,
  kScanningBle,
  kBleConnected,
  kDirconAdvertising,
  kBridging,
};

inline constexpr const char* BridgeStateName(BridgeState state) {
  switch (state) {
    case BridgeState::kIdle:
      return "IDLE";
    case BridgeState::kScanningBle:
      return "SCANNING_BLE";
    case BridgeState::kBleConnected:
      return "BLE_CONNECTED";
    case BridgeState::kDirconAdvertising:
      return "DIRCON_ADVERTISING";
    case BridgeState::kBridging:
      return "BRIDGING";
  }
  return "UNKNOWN";
}

}  // namespace bikebridge::core
