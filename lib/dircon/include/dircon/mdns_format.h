#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "dircon/gatt_table.h"

namespace bikebridge::dircon {

inline constexpr std::size_t kMacAddressStringCap = 18;  // "AA-BB-CC-DD-EE-FF\0"

enum class MdnsUuidFormat : uint8_t {
  kShort16Bit = 0,  // e.g. "1826,180d" (falls back to full 128-bit for custom UUIDs)
  kFull128Bit,      // e.g. "00001826-0000-1000-8000-00805F9B34FB,..."
};

// Formats the mDNS `ble-service-uuids` TXT value from a GattTable into out.
// Returns false if out == nullptr or out_cap is too small.
bool FormatBleServiceUuids(const GattTable& table, MdnsUuidFormat format, char* out,
                           std::size_t out_cap);

// Formats a 6-byte MAC address as uppercase hyphen-separated "AA-BB-CC-DD-EE-FF".
// Returns false if out == nullptr or out_cap < kMacAddressStringCap.
bool FormatMacAddress(const std::array<uint8_t, 6>& mac, char* out, std::size_t out_cap);

}  // namespace bikebridge::dircon
