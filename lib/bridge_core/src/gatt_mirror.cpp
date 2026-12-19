#include "bridge_core/gatt_mirror.h"

#include <cstring>

#include "bridge_core/tacx_fec.h"
#include "dircon/mdns_format.h"

namespace bikebridge::core {
namespace {

void MergeProfileIntoTable(const MirroredProfile& profile, dircon::GattTable& table) {
  for (std::size_t s = 0; s < profile.ServiceCount(); ++s) {
    const dircon::Uuid128& svc_uuid = profile.ServiceAt(s);
    if (!ShouldMirrorService(svc_uuid)) {
      continue;
    }
    // Skip service if already registered (e.g., trainer's 0x180A DIS takes precedence over HR).
    if (table.FindService(svc_uuid) != nullptr) {
      continue;
    }
    if (!table.AddService(svc_uuid)) {
      continue;
    }
    for (std::size_t c = 0; c < profile.CharacteristicCount(); ++c) {
      const MirroredCharEntry& chr = profile.CharacteristicAt(c);
      if (chr.service_uuid == svc_uuid) {
        const dircon::ConstByteSpan val{chr.initial_len > 0 ? chr.initial_value.data() : nullptr,
                                        chr.initial_len};
        table.AddCharacteristic(svc_uuid, chr.char_uuid, chr.dircon_props, val);
      }
    }
  }
}

}  // namespace

bool ShouldMirrorService(const dircon::Uuid128& service_uuid) {
  return !(service_uuid == kUuidServiceGap || service_uuid == kUuidServiceGatt);
}

bool ShouldAdvertiseInMdns(const dircon::Uuid128& service_uuid) {
  using namespace bikebridge::dircon::uuids;
  return service_uuid == kServiceFtms || service_uuid == kServiceCps ||
         service_uuid == kServiceCscs || service_uuid == kUuidTacxFecService ||
         service_uuid == kUuidServiceZwiftVirtualShift || service_uuid == kServiceHrs;
}

bool IsDashboardTelemetryChar(const dircon::Uuid128& char_uuid) {
  using namespace bikebridge::dircon::uuids;
  return char_uuid == kCharIndoorBikeData || char_uuid == kUuidTacxFecNotify ||
         char_uuid == kCharCyclingPowerMeasurement || char_uuid == kCharHeartRateMeasurement;
}

void MirroredProfile::Clear() {
  service_count_ = 0;
  char_count_ = 0;
}

bool MirroredProfile::AddService(const dircon::Uuid128& service_uuid) {
  if (service_count_ >= kMaxServices) {
    return false;
  }
  for (std::size_t i = 0; i < service_count_; ++i) {
    if (services_[i] == service_uuid) {
      return false;
    }
  }
  services_[service_count_++] = service_uuid;
  return true;
}

bool MirroredProfile::AddCharacteristic(const dircon::Uuid128& service_uuid,
                                        const dircon::Uuid128& char_uuid, uint8_t dircon_props,
                                        dircon::ConstByteSpan initial_value) {
  if (char_count_ >= kMaxCharacteristics) {
    return false;
  }
  if (initial_value.size > dircon::CharacteristicEntry::kMaxValueBytes) {
    return false;
  }
  if (initial_value.size > 0 && initial_value.data == nullptr) {
    return false;
  }
  for (std::size_t i = 0; i < char_count_; ++i) {
    if (chars_[i].char_uuid == char_uuid) {
      return false;
    }
  }

  MirroredCharEntry& entry = chars_[char_count_++];
  entry.service_uuid = service_uuid;
  entry.char_uuid = char_uuid;
  entry.dircon_props = dircon_props;
  entry.initial_len = initial_value.size;
  if (initial_value.size > 0) {
    std::memcpy(entry.initial_value.data(), initial_value.data, initial_value.size);
  }
  return true;
}

bool BuildMirroredGattTable(const MirroredProfile& trainer, const MirroredProfile& hr,
                            dircon::GattTable& out_table, char* out_mdns_uuids,
                            std::size_t out_mdns_cap) {
  out_table.Clear();
  MergeProfileIntoTable(trainer, out_table);
  MergeProfileIntoTable(hr, out_table);

  if (out_mdns_uuids == nullptr || out_mdns_cap == 0) {
    return true;
  }

  // Format advertised mDNS service UUIDs directly (zero stack GattTable allocation!).
  out_mdns_uuids[0] = '\0';
  std::size_t pos = 0;
  std::size_t advertised = 0;
  for (std::size_t i = 0; i < out_table.ServiceCount(); ++i) {
    const dircon::Uuid128& uuid = out_table.ServiceAt(i).uuid;
    if (!ShouldAdvertiseInMdns(uuid)) {
      continue;
    }

    char token[dircon::kFullUuidStringCap] = {};
    const bool ok = uuid.IsBluetoothSigBase() ? uuid.FormatShort16(token, sizeof(token))
                                              : uuid.FormatFull(token, sizeof(token));
    if (!ok) {
      out_mdns_uuids[0] = '\0';
      return false;
    }

    const std::size_t token_len = std::strlen(token);
    const std::size_t comma_len = (advertised > 0) ? 1 : 0;
    if (pos + comma_len + token_len + 1 > out_mdns_cap) {
      out_mdns_uuids[0] = '\0';
      return false;
    }
    if (comma_len > 0) {
      out_mdns_uuids[pos++] = ',';
    }
    std::memcpy(out_mdns_uuids + pos, token, token_len);
    pos += token_len;
    out_mdns_uuids[pos] = '\0';
    ++advertised;
  }

  return true;
}

}  // namespace bikebridge::core
