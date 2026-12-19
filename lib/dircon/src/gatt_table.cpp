#include "dircon/gatt_table.h"

#include <cstring>

namespace bikebridge::dircon {

void GattTable::Clear() {
  service_count_ = 0;
  characteristic_count_ = 0;
}

bool GattTable::AddService(const Uuid128& service_uuid) {
  if (service_count_ >= kMaxServices) {
    return false;
  }
  if (FindService(service_uuid) != nullptr) {
    return false;
  }
  services_[service_count_].uuid = service_uuid;
  ++service_count_;
  return true;
}

bool GattTable::AddCharacteristic(const Uuid128& service_uuid, const Uuid128& char_uuid,
                                  uint8_t dircon_properties, ConstByteSpan initial_value) {
  if (characteristic_count_ >= kMaxCharacteristics) {
    return false;
  }
  if (FindService(service_uuid) == nullptr) {
    return false;
  }
  if (FindCharacteristic(char_uuid) != nullptr) {
    return false;
  }
  if (initial_value.size > CharacteristicEntry::kMaxValueBytes) {
    return false;
  }
  if (initial_value.size > 0 && initial_value.data == nullptr) {
    return false;
  }

  CharacteristicEntry& entry = characteristics_[characteristic_count_];
  entry.service_uuid = service_uuid;
  entry.uuid = char_uuid;
  entry.properties = dircon_properties;
  entry.value_length = initial_value.size;
  if (initial_value.size > 0) {
    std::memcpy(entry.value.data(), initial_value.data, initial_value.size);
  }
  ++characteristic_count_;
  return true;
}

bool GattTable::SetCharacteristicValue(const Uuid128& char_uuid, ConstByteSpan value) {
  if (value.size > CharacteristicEntry::kMaxValueBytes) {
    return false;
  }
  if (value.size > 0 && value.data == nullptr) {
    return false;
  }
  CharacteristicEntry* entry = FindCharacteristicMutable(char_uuid);
  if (entry == nullptr) {
    return false;
  }
  entry->value_length = value.size;
  if (value.size > 0) {
    std::memcpy(entry->value.data(), value.data, value.size);
  }
  return true;
}

const ServiceEntry* GattTable::FindService(const Uuid128& service_uuid) const {
  for (std::size_t i = 0; i < service_count_; ++i) {
    if (services_[i].uuid == service_uuid) {
      return &services_[i];
    }
  }
  return nullptr;
}

const CharacteristicEntry* GattTable::FindCharacteristic(const Uuid128& char_uuid,
                                                         std::size_t* index_out) const {
  for (std::size_t i = 0; i < characteristic_count_; ++i) {
    if (characteristics_[i].uuid == char_uuid) {
      if (index_out != nullptr) {
        *index_out = i;
      }
      return &characteristics_[i];
    }
  }
  return nullptr;
}

CharacteristicEntry* GattTable::FindCharacteristicMutable(const Uuid128& char_uuid,
                                                          std::size_t* index_out) {
  for (std::size_t i = 0; i < characteristic_count_; ++i) {
    if (characteristics_[i].uuid == char_uuid) {
      if (index_out != nullptr) {
        *index_out = i;
      }
      return &characteristics_[i];
    }
  }
  return nullptr;
}

std::size_t GattTable::CopyServiceUuids(Uuid128* out, std::size_t max_count) const {
  if (out == nullptr || max_count == 0) {
    return 0;
  }
  const std::size_t count = service_count_ < max_count ? service_count_ : max_count;
  for (std::size_t i = 0; i < count; ++i) {
    out[i] = services_[i].uuid;
  }
  return count;
}

std::size_t GattTable::CopyServiceCharacteristics(const Uuid128& service_uuid,
                                                  CharacteristicDescriptor* out,
                                                  std::size_t max_count) const {
  if (out == nullptr || max_count == 0) {
    return 0;
  }
  std::size_t written = 0;
  for (std::size_t i = 0; i < characteristic_count_ && written < max_count; ++i) {
    if (characteristics_[i].service_uuid == service_uuid) {
      out[written].uuid = characteristics_[i].uuid;
      out[written].properties = characteristics_[i].properties;
      ++written;
    }
  }
  return written;
}

}  // namespace bikebridge::dircon
