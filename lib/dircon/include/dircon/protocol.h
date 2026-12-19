#pragma once

#include <cstddef>
#include <cstdint>

namespace bikebridge::dircon {

inline constexpr char kMdnsServiceType[] = "_wahoo-fitness-tnp";
inline constexpr char kMdnsProtocol[] = "_tcp";
inline constexpr uint16_t kDefaultTcpPort = 36866;
inline constexpr uint8_t kProtocolVersion = 0x01;
inline constexpr std::size_t kHeaderSizeBytes = 6;

enum class MessageId : uint8_t {
  kDiscoverServices = 0x01,
  kDiscoverCharacteristics = 0x02,
  kReadCharacteristic = 0x03,
  kWriteCharacteristic = 0x04,
  kEnableCharacteristicNotifications = 0x05,
  kUnsolicitedCharacteristicNotification = 0x06,
};

struct FrameHeader {
  uint8_t version = kProtocolVersion;
  uint8_t message_id = 0;
  uint8_t sequence_number = 0;
  uint8_t response_code = 0;
  uint16_t payload_length = 0;
};

// Placeholder helper verifying host-testable library wiring (full codec planned in M1).
bool IsSupportedVersion(uint8_t version);

}  // namespace bikebridge::dircon
