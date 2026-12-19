#include "bridge_core/ble_telemetry.h"

namespace bikebridge::core {
namespace {

uint16_t ReadLeUint16(const uint8_t* p) {
  return static_cast<uint16_t>(static_cast<uint16_t>(p[0]) |
                               (static_cast<uint16_t>(p[1]) << 8));
}

int16_t ReadLeInt16(const uint8_t* p) { return static_cast<int16_t>(ReadLeUint16(p)); }

}  // namespace

bool ParseIndoorBikeData(dircon::ConstByteSpan payload, ParsedIndoorBikeData& out) {
  out = ParsedIndoorBikeData{};
  if (payload.data == nullptr || payload.size < 2) {
    return false;
  }

  const uint16_t flags = ReadLeUint16(payload.data);
  std::size_t offset = 2;

  // Bit 0 == 0: Instantaneous Speed present (uint16, 0.01 km/h).
  if ((flags & 0x0001U) == 0U) {
    if (offset + 2 > payload.size) {
      return false;
    }
    out.has_speed = true;
    out.speed_kmh_x100 = ReadLeUint16(payload.data + offset);
    offset += 2;
  }

  // Bit 1: Average Speed present (uint16, 2 bytes).
  if ((flags & 0x0002U) != 0U) {
    if (offset + 2 > payload.size) {
      return false;
    }
    offset += 2;
  }

  // Bit 2: Instantaneous Cadence present (uint16, 0.5 rpm).
  if ((flags & 0x0004U) != 0U) {
    if (offset + 2 > payload.size) {
      return false;
    }
    out.has_cadence = true;
    out.cadence_rpm_x2 = ReadLeUint16(payload.data + offset);
    offset += 2;
  }

  // Bit 3: Average Cadence present (uint16, 2 bytes).
  if ((flags & 0x0008U) != 0U) {
    if (offset + 2 > payload.size) {
      return false;
    }
    offset += 2;
  }

  // Bit 4: Total Distance present (uint24, 3 bytes).
  if ((flags & 0x0010U) != 0U) {
    if (offset + 3 > payload.size) {
      return false;
    }
    offset += 3;
  }

  // Bit 5: Resistance Level present (sint16, 2 bytes).
  if ((flags & 0x0020U) != 0U) {
    if (offset + 2 > payload.size) {
      return false;
    }
    offset += 2;
  }

  // Bit 6: Instantaneous Power present (sint16, 1 W).
  if ((flags & 0x0040U) != 0U) {
    if (offset + 2 > payload.size) {
      return false;
    }
    out.has_power = true;
    out.power_watts = ReadLeInt16(payload.data + offset);
    offset += 2;
  }

  return true;
}

bool ParseHeartRateMeasurement(dircon::ConstByteSpan payload, uint16_t& bpm_out) {
  if (payload.data == nullptr || payload.size < 2) {
    return false;
  }
  const uint8_t flags = payload.data[0];
  if ((flags & 0x01U) == 0U) {
    bpm_out = payload.data[1];
    return true;
  }
  if (payload.size < 3) {
    return false;
  }
  bpm_out = ReadLeUint16(payload.data + 1);
  return true;
}

bool ParseCyclingPowerMeasurement(dircon::ConstByteSpan payload, int16_t& watts_out) {
  if (payload.data == nullptr || payload.size < 4) {
    return false;
  }
  watts_out = ReadLeInt16(payload.data + 2);
  return true;
}

}  // namespace bikebridge::core
