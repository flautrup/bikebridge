#include "dircon/mdns_format.h"

#include <cstdio>
#include <cstring>

namespace bikebridge::dircon {

bool FormatBleServiceUuids(const GattTable& table, MdnsUuidFormat format, char* out,
                           std::size_t out_cap) {
  if (out == nullptr || out_cap == 0) {
    return false;
  }
  out[0] = '\0';

  std::size_t pos = 0;
  const std::size_t count = table.ServiceCount();
  for (std::size_t i = 0; i < count; ++i) {
    char token[kFullUuidStringCap] = {};
    const Uuid128& uuid = table.ServiceAt(i).uuid;
    const bool use_short = (format == MdnsUuidFormat::kShort16Bit) && uuid.IsBluetoothSigBase();
    if (use_short) {
      if (!uuid.FormatShort16(token, sizeof(token))) {
        return false;
      }
    } else {
      if (!uuid.FormatFull(token, sizeof(token))) {
        return false;
      }
    }

    const std::size_t token_len = std::strlen(token);
    const std::size_t comma_len = (i > 0) ? 1 : 0;
    if (pos + comma_len + token_len + 1 > out_cap) {
      out[0] = '\0';
      return false;
    }

    if (comma_len > 0) {
      out[pos++] = ',';
    }
    std::memcpy(out + pos, token, token_len);
    pos += token_len;
    out[pos] = '\0';
  }
  return true;
}

bool FormatMacAddress(const std::array<uint8_t, 6>& mac, char* out, std::size_t out_cap) {
  if (out == nullptr || out_cap < kMacAddressStringCap) {
    return false;
  }
  const int written = std::snprintf(out, out_cap, "%02X-%02X-%02X-%02X-%02X-%02X", mac[0], mac[1],
                                    mac[2], mac[3], mac[4], mac[5]);
  return written == 17;
}

}  // namespace bikebridge::dircon
