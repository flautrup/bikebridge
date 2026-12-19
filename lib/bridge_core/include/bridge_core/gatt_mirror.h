#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "dircon/gatt_table.h"
#include "dircon/protocol.h"
#include "dircon/uuid.h"

namespace bikebridge::core {

enum class BridgeMode : uint8_t {
  kRawPassthrough = 0,
  kFtmsTranslated = 1,
};

constexpr const char* BridgeModeName(BridgeMode mode) {
  switch (mode) {
    case BridgeMode::kRawPassthrough:
      return "RAW 1:1";
    case BridgeMode::kFtmsTranslated:
      return "FTMS";
  }
  return "RAW 1:1";
}

// Well-known BLE service UUIDs relevant to 1:1 GATT mirroring.
inline constexpr dircon::Uuid128 kUuidServiceGap = dircon::Uuid128::FromUuid16(0x1800);
inline constexpr dircon::Uuid128 kUuidServiceGatt = dircon::Uuid128::FromUuid16(0x1801);
inline constexpr dircon::Uuid128 kUuidServiceZwiftVirtualShift =
    dircon::Uuid128::FromUuid16(0xFC82);

// Returns true if a remote BLE service should be mirrored into DIRCON GattTable
// (skips internal BLE GAP 0x1800 and GATT 0x1801 services).
bool ShouldMirrorService(const dircon::Uuid128& service_uuid);

// Returns true if a mirrored service should be listed in mDNS `ble-service-uuids` TXT
// (cycling telemetry/control/virtual-shifting services; omits metadata-only DIS/BAS/vendor).
bool ShouldAdvertiseInMdns(const dircon::Uuid128& service_uuid);

// Returns true if a characteristic carries cycling/HR telemetry that should stay subscribed
// locally in BLE Central to keep the round touchscreen dashboard live.
bool IsDashboardTelemetryChar(const dircon::Uuid128& char_uuid);

struct MirroredCharEntry {
  dircon::Uuid128 service_uuid{};
  dircon::Uuid128 char_uuid{};
  uint8_t dircon_props = 0;
  std::array<uint8_t, dircon::CharacteristicEntry::kMaxValueBytes> initial_value{};
  std::size_t initial_len = 0;
};

// Fixed-capacity snapshot of one BLE peripheral's discovered GATT services & characteristics.
class MirroredProfile {
 public:
  static constexpr std::size_t kMaxServices = 10;
  static constexpr std::size_t kMaxCharacteristics = 36;

  void Clear();
  bool AddService(const dircon::Uuid128& service_uuid);
  bool AddCharacteristic(const dircon::Uuid128& service_uuid, const dircon::Uuid128& char_uuid,
                         uint8_t dircon_props,
                         dircon::ConstByteSpan initial_value = {nullptr, 0});

  std::size_t ServiceCount() const { return service_count_; }
  const dircon::Uuid128& ServiceAt(std::size_t idx) const { return services_[idx]; }

  std::size_t CharacteristicCount() const { return char_count_; }
  const MirroredCharEntry& CharacteristicAt(std::size_t idx) const { return chars_[idx]; }

 private:
  std::array<dircon::Uuid128, kMaxServices> services_{};
  std::size_t service_count_ = 0;

  std::array<MirroredCharEntry, kMaxCharacteristics> chars_{};
  std::size_t char_count_ = 0;
};

// Merges mirrored Trainer and HR peripheral profiles into a unified DIRCON GattTable and formats
// the corresponding mDNS `ble-service-uuids` TXT string.
// Trainer services take precedence on duplicate service UUIDs (e.g., 0x180A Device Information).
bool BuildMirroredGattTable(const MirroredProfile& trainer, const MirroredProfile& hr,
                            dircon::GattTable& out_table, char* out_mdns_uuids,
                            std::size_t out_mdns_cap);

}  // namespace bikebridge::core
