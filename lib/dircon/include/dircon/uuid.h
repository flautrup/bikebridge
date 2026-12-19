#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace bikebridge::dircon {

inline constexpr std::size_t kUuidSizeBytes = 16;
inline constexpr std::size_t kShortUuidStringCap = 5;  // "1826\0"
inline constexpr std::size_t kFullUuidStringCap = 37;  // "00001826-0000-1000-8000-00805F9B34FB\0"

// 128-bit UUID stored in DIRCON wire order (big-endian / left-to-right).
struct Uuid128 {
  std::array<uint8_t, kUuidSizeBytes> bytes{};

  static constexpr Uuid128 FromUuid16(uint16_t uuid16) {
    return Uuid128{{
        0x00,
        0x00,
        static_cast<uint8_t>((uuid16 >> 8) & 0xFFU),
        static_cast<uint8_t>(uuid16 & 0xFFU),
        0x00,
        0x00,
        0x10,
        0x00,
        0x80,
        0x00,
        0x00,
        0x80,
        0x5F,
        0x9B,
        0x34,
        0xFB,
    }};
  }

  static constexpr Uuid128 FromBytes(const std::array<uint8_t, kUuidSizeBytes>& raw) {
    return Uuid128{raw};
  }

  bool IsBluetoothSigBase() const;
  bool TryToUuid16(uint16_t& out) const;

  // Formats a Bluetooth SIG 16-bit UUID as 4 lowercase hex chars ("1826").
  // Returns false if not a Bluetooth SIG base UUID or if out_cap < kShortUuidStringCap.
  bool FormatShort16(char* out, std::size_t out_cap) const;

  // Formats as canonical uppercase 36-char string ("00001826-0000-1000-8000-00805F9B34FB").
  // Returns false if out == nullptr or out_cap < kFullUuidStringCap.
  bool FormatFull(char* out, std::size_t out_cap) const;

  constexpr bool operator==(const Uuid128& other) const {
    for (std::size_t i = 0; i < kUuidSizeBytes; ++i) {
      if (bytes[i] != other.bytes[i]) {
        return false;
      }
    }
    return true;
  }
  constexpr bool operator!=(const Uuid128& other) const { return !(*this == other); }
};

namespace uuids {

// Standard BLE Cycling Services
inline constexpr Uuid128 kServiceFtms = Uuid128::FromUuid16(0x1826);
inline constexpr Uuid128 kServiceCps = Uuid128::FromUuid16(0x1818);
inline constexpr Uuid128 kServiceHrs = Uuid128::FromUuid16(0x180D);
inline constexpr Uuid128 kServiceCscs = Uuid128::FromUuid16(0x1816);
inline constexpr Uuid128 kServiceDis = Uuid128::FromUuid16(0x180A);
inline constexpr Uuid128 kServiceBas = Uuid128::FromUuid16(0x180F);

// FTMS Characteristics (e.g. Tacx Neo 2T)
inline constexpr Uuid128 kCharFtmsFeature = Uuid128::FromUuid16(0x2ACC);
inline constexpr Uuid128 kCharIndoorBikeData = Uuid128::FromUuid16(0x2AD2);
inline constexpr Uuid128 kCharTrainingStatus = Uuid128::FromUuid16(0x2AD3);
inline constexpr Uuid128 kCharSupportedResistanceRange = Uuid128::FromUuid16(0x2AD6);
inline constexpr Uuid128 kCharSupportedPowerRange = Uuid128::FromUuid16(0x2AD8);
inline constexpr Uuid128 kCharFtmsControlPoint = Uuid128::FromUuid16(0x2AD9);
inline constexpr Uuid128 kCharFtmsStatus = Uuid128::FromUuid16(0x2ADA);

// Cycling Power & Speed/Cadence Characteristics
inline constexpr Uuid128 kCharCyclingPowerMeasurement = Uuid128::FromUuid16(0x2A63);
inline constexpr Uuid128 kCharCyclingPowerFeature = Uuid128::FromUuid16(0x2A65);
inline constexpr Uuid128 kCharCyclingPowerControlPoint = Uuid128::FromUuid16(0x2A66);
inline constexpr Uuid128 kCharCscMeasurement = Uuid128::FromUuid16(0x2A5B);
inline constexpr Uuid128 kCharCscFeature = Uuid128::FromUuid16(0x2A5C);
inline constexpr Uuid128 kCharSensorLocation = Uuid128::FromUuid16(0x2A5D);

// Heart Rate Service Characteristics (e.g. Wahoo HR strap)
inline constexpr Uuid128 kCharHeartRateMeasurement = Uuid128::FromUuid16(0x2A37);
inline constexpr Uuid128 kCharBodySensorLocation = Uuid128::FromUuid16(0x2A38);

// Battery & Device Information Characteristics
inline constexpr Uuid128 kCharBatteryLevel = Uuid128::FromUuid16(0x2A19);
inline constexpr Uuid128 kCharModelNumber = Uuid128::FromUuid16(0x2A24);
inline constexpr Uuid128 kCharSerialNumber = Uuid128::FromUuid16(0x2A25);
inline constexpr Uuid128 kCharFirmwareRevision = Uuid128::FromUuid16(0x2A26);
inline constexpr Uuid128 kCharHardwareRevision = Uuid128::FromUuid16(0x2A27);
inline constexpr Uuid128 kCharManufacturerName = Uuid128::FromUuid16(0x2A29);

}  // namespace uuids

}  // namespace bikebridge::dircon
