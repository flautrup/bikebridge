#include "dircon/uuid.h"

#include <cstdio>

namespace bikebridge::dircon {
namespace {

constexpr std::array<uint8_t, 12> kBluetoothSigSuffix = {
    0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0x80, 0x5F, 0x9B, 0x34, 0xFB,
};

}  // namespace

bool Uuid128::IsBluetoothSigBase() const {
  if (bytes[0] != 0x00 || bytes[1] != 0x00) {
    return false;
  }
  for (std::size_t i = 0; i < kBluetoothSigSuffix.size(); ++i) {
    if (bytes[4 + i] != kBluetoothSigSuffix[i]) {
      return false;
    }
  }
  return true;
}

bool Uuid128::TryToUuid16(uint16_t& out) const {
  if (!IsBluetoothSigBase()) {
    return false;
  }
  out = static_cast<uint16_t>((static_cast<uint16_t>(bytes[2]) << 8) |
                              static_cast<uint16_t>(bytes[3]));
  return true;
}

bool Uuid128::FormatShort16(char* out, std::size_t out_cap) const {
  if (out == nullptr || out_cap < kShortUuidStringCap) {
    return false;
  }
  uint16_t uuid16 = 0;
  if (!TryToUuid16(uuid16)) {
    return false;
  }
  const int written = std::snprintf(out, out_cap, "%04x", static_cast<unsigned>(uuid16));
  return written == 4;
}

bool Uuid128::FormatFull(char* out, std::size_t out_cap) const {
  if (out == nullptr || out_cap < kFullUuidStringCap) {
    return false;
  }
  const int written = std::snprintf(
      out, out_cap,
      "%02X%02X%02X%02X-%02X%02X-%02X%02X-%02X%02X-%02X%02X%02X%02X%02X%02X",
      bytes[0], bytes[1], bytes[2], bytes[3], bytes[4], bytes[5], bytes[6], bytes[7], bytes[8],
      bytes[9], bytes[10], bytes[11], bytes[12], bytes[13], bytes[14], bytes[15]);
  return written == 36;
}

}  // namespace bikebridge::dircon
