#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "dircon/uuid.h"

namespace bikebridge::dircon {

inline constexpr char kMdnsServiceType[] = "_wahoo-fitness-tnp";
inline constexpr char kMdnsProtocol[] = "_tcp";
inline constexpr uint16_t kDefaultTcpPort = 36866;
inline constexpr uint8_t kProtocolVersion = 0x01;
inline constexpr std::size_t kHeaderSizeBytes = 6;
inline constexpr std::size_t kMaxPayloadBytes = 512;
inline constexpr std::size_t kMaxFrameBytes = kHeaderSizeBytes + kMaxPayloadBytes;

enum class MessageId : uint8_t {
  kDiscoverServices = 0x01,
  kDiscoverCharacteristics = 0x02,
  kReadCharacteristic = 0x03,
  kWriteCharacteristic = 0x04,
  kEnableCharacteristicNotifications = 0x05,
  kUnsolicitedCharacteristicNotification = 0x06,
};

enum class ResponseCode : uint8_t {
  kSuccess = 0x00,
  kUnknownMessageType = 0x01,
  kUnexpectedError = 0x02,
  kServiceNotFound = 0x03,
  kCharacteristicNotFound = 0x04,
  kCharacteristicOperationNotSupported = 0x05,
  kCharacteristicWriteFailed = 0x06,
  kUnknownProtocol = 0x07,
};

// DIRCON wire characteristic property bitflags (distinct from BLE GATT property flags).
namespace char_prop {

inline constexpr uint8_t kRead = 0x01;
inline constexpr uint8_t kWrite = 0x02;
inline constexpr uint8_t kNotify = 0x04;
inline constexpr uint8_t kIndicate = 0x08;

// Converts standard BLE GATT characteristic property flags (Read=0x02, WriteNoResp=0x04,
// Write=0x08, Notify=0x10, Indicate=0x20) into DIRCON wire property flags.
constexpr uint8_t FromBleGattProperties(uint8_t ble_props) {
  uint8_t out = 0;
  if ((ble_props & 0x02U) != 0U) {
    out |= kRead;
  }
  if ((ble_props & (0x04U | 0x08U)) != 0U) {
    out |= kWrite;
  }
  if ((ble_props & 0x10U) != 0U) {
    out |= kNotify;
  }
  if ((ble_props & 0x20U) != 0U) {
    out |= kIndicate;
  }
  return out;
}

}  // namespace char_prop

struct ByteSpan {
  uint8_t* data = nullptr;
  std::size_t size = 0;
};

struct ConstByteSpan {
  const uint8_t* data = nullptr;
  std::size_t size = 0;
};

struct FrameHeader {
  uint8_t version = kProtocolVersion;
  uint8_t message_id = 0;
  uint8_t sequence_number = 0;
  uint8_t response_code = 0;
  uint16_t payload_length = 0;
};

struct DecodedFrame {
  FrameHeader header{};
  ConstByteSpan payload{};
};

struct CharacteristicDescriptor {
  Uuid128 uuid{};
  uint8_t properties = 0;
};

enum class DecodeStatus : uint8_t {
  kOk = 0,
  kIncomplete,
  kPayloadTooLarge,
};

// Fixed-buffer streaming DIRCON TCP frame decoder (zero dynamic allocation).
// DecodedFrame.payload returned by NextFrame() remains valid until the next Push(),
// NextFrame(), or Reset() call.
class FrameDecoder {
 public:
  static constexpr std::size_t kBufferCapacity = kMaxFrameBytes + 64;

  void Reset();

  // Appends as many bytes as fit into the internal buffer and returns the count copied.
  std::size_t Push(ConstByteSpan data);

  // Extracts the next complete DIRCON frame from the internal buffer.
  DecodeStatus NextFrame(DecodedFrame& out);

  std::size_t BufferedBytes() const;
  std::size_t FreeSpace() const;

 private:
  void Compact();

  std::array<uint8_t, kBufferCapacity> buffer_{};
  std::size_t buffered_ = 0;
  std::size_t pending_consume_ = 0;
};

bool IsSupportedVersion(uint8_t version);

bool EncodeHeader(const FrameHeader& header, ByteSpan out);
bool DecodeHeader(ConstByteSpan in, FrameHeader& out);

// Generic frame encoder. Returns encoded byte count, or 0 on overflow/invalid input.
std::size_t EncodeFrame(const FrameHeader& header, ConstByteSpan payload, ByteSpan out);

// Typed response and notification encoders. Return total bytes written, or 0 on error.
std::size_t EncodeErrorResponse(uint8_t message_id, uint8_t seq, ResponseCode code, ByteSpan out);
std::size_t EncodeDiscoverServicesResponse(uint8_t seq, const Uuid128* services,
                                           std::size_t service_count, ByteSpan out);
std::size_t EncodeDiscoverCharacteristicsResponse(uint8_t seq, const Uuid128& service_uuid,
                                                  const CharacteristicDescriptor* chars,
                                                  std::size_t char_count, ByteSpan out);
std::size_t EncodeReadCharacteristicResponse(uint8_t seq, const Uuid128& char_uuid,
                                             ConstByteSpan value, ByteSpan out);
std::size_t EncodeWriteCharacteristicResponse(uint8_t seq, const Uuid128& char_uuid,
                                              ConstByteSpan response_data, ByteSpan out);
std::size_t EncodeEnableNotificationsResponse(uint8_t seq, const Uuid128& char_uuid, ByteSpan out);
std::size_t EncodeUnsolicitedNotification(const Uuid128& char_uuid, ConstByteSpan value,
                                          ByteSpan out);

// Typed request payload decoders.
bool DecodeUuidPayload(ConstByteSpan payload, Uuid128& uuid_out);
bool DecodeWriteRequest(ConstByteSpan payload, Uuid128& uuid_out, ConstByteSpan& value_out);
bool DecodeEnableNotificationsRequest(ConstByteSpan payload, Uuid128& uuid_out, bool& enable_out);

}  // namespace bikebridge::dircon
