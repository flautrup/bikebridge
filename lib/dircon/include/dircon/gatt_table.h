#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "dircon/protocol.h"
#include "dircon/uuid.h"

namespace bikebridge::dircon {

struct ServiceEntry {
  Uuid128 uuid{};
};

struct CharacteristicEntry {
  static constexpr std::size_t kMaxValueBytes = 64;

  Uuid128 service_uuid{};
  Uuid128 uuid{};
  uint8_t properties = 0;  // DIRCON char_prop::* bitmask
  std::array<uint8_t, kMaxValueBytes> value{};
  std::size_t value_length = 0;

  ConstByteSpan ValueSpan() const {
    return {value_length > 0 ? value.data() : nullptr, value_length};
  }
};

// Fixed-capacity virtual GATT registry for bridged BLE cycling services (zero heap allocation).
// Capacity of 12 services / 48 characteristics comfortably holds full 1:1 mirrored smart trainer
// (e.g. Tacx Neo 2T CSCS + CPS + FE-C + FC82 + DIS + vendor) and HR strap (HRS + BAS) profiles.
class GattTable {
 public:
  static constexpr std::size_t kMaxServices = 12;
  static constexpr std::size_t kMaxCharacteristics = 48;

  void Clear();

  bool AddService(const Uuid128& service_uuid);
  bool AddCharacteristic(const Uuid128& service_uuid, const Uuid128& char_uuid,
                         uint8_t dircon_properties, ConstByteSpan initial_value = {nullptr, 0});
  bool SetCharacteristicValue(const Uuid128& char_uuid, ConstByteSpan value);

  const ServiceEntry* FindService(const Uuid128& service_uuid) const;
  const CharacteristicEntry* FindCharacteristic(const Uuid128& char_uuid,
                                                std::size_t* index_out = nullptr) const;
  CharacteristicEntry* FindCharacteristicMutable(const Uuid128& char_uuid,
                                                 std::size_t* index_out = nullptr);

  std::size_t ServiceCount() const { return service_count_; }
  const ServiceEntry& ServiceAt(std::size_t index) const { return services_[index]; }

  std::size_t CharacteristicCount() const { return characteristic_count_; }
  const CharacteristicEntry& CharacteristicAt(std::size_t index) const {
    return characteristics_[index];
  }

  std::size_t CopyServiceUuids(Uuid128* out, std::size_t max_count) const;
  std::size_t CopyServiceCharacteristics(const Uuid128& service_uuid, CharacteristicDescriptor* out,
                                         std::size_t max_count) const;

 private:
  std::array<ServiceEntry, kMaxServices> services_{};
  std::size_t service_count_ = 0;

  std::array<CharacteristicEntry, kMaxCharacteristics> characteristics_{};
  std::size_t characteristic_count_ = 0;
};

}  // namespace bikebridge::dircon
