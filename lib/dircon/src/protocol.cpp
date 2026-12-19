#include "dircon/protocol.h"

#include <cstring>

namespace bikebridge::dircon {

bool IsSupportedVersion(uint8_t version) { return version == kProtocolVersion; }

bool EncodeHeader(const FrameHeader& header, ByteSpan out) {
  if (out.data == nullptr || out.size < kHeaderSizeBytes) {
    return false;
  }
  out.data[0] = header.version;
  out.data[1] = header.message_id;
  out.data[2] = header.sequence_number;
  out.data[3] = header.response_code;
  out.data[4] = static_cast<uint8_t>((header.payload_length >> 8) & 0xFFU);
  out.data[5] = static_cast<uint8_t>(header.payload_length & 0xFFU);
  return true;
}

bool DecodeHeader(ConstByteSpan in, FrameHeader& out) {
  if (in.data == nullptr || in.size < kHeaderSizeBytes) {
    return false;
  }
  out.version = in.data[0];
  out.message_id = in.data[1];
  out.sequence_number = in.data[2];
  out.response_code = in.data[3];
  out.payload_length = static_cast<uint16_t>((static_cast<uint16_t>(in.data[4]) << 8) |
                                             static_cast<uint16_t>(in.data[5]));
  return true;
}

std::size_t EncodeFrame(const FrameHeader& header, ConstByteSpan payload, ByteSpan out) {
  if (payload.size > kMaxPayloadBytes || payload.size != header.payload_length) {
    return 0;
  }
  if (payload.size > 0 && payload.data == nullptr) {
    return 0;
  }
  const std::size_t total = kHeaderSizeBytes + payload.size;
  if (out.data == nullptr || out.size < total) {
    return 0;
  }
  if (!EncodeHeader(header, out)) {
    return 0;
  }
  if (payload.size > 0) {
    std::memcpy(out.data + kHeaderSizeBytes, payload.data, payload.size);
  }
  return total;
}

std::size_t EncodeErrorResponse(uint8_t message_id, uint8_t seq, ResponseCode code, ByteSpan out) {
  FrameHeader header{};
  header.version = kProtocolVersion;
  header.message_id = message_id;
  header.sequence_number = seq;
  header.response_code = static_cast<uint8_t>(code);
  header.payload_length = 0;
  return EncodeFrame(header, {nullptr, 0}, out);
}

std::size_t EncodeDiscoverServicesResponse(uint8_t seq, const Uuid128* services,
                                           std::size_t service_count, ByteSpan out) {
  if (service_count > 0 && services == nullptr) {
    return 0;
  }
  const std::size_t payload_len = service_count * kUuidSizeBytes;
  if (payload_len > kMaxPayloadBytes) {
    return 0;
  }
  const std::size_t total = kHeaderSizeBytes + payload_len;
  if (out.data == nullptr || out.size < total) {
    return 0;
  }

  FrameHeader header{};
  header.version = kProtocolVersion;
  header.message_id = static_cast<uint8_t>(MessageId::kDiscoverServices);
  header.sequence_number = seq;
  header.response_code = static_cast<uint8_t>(ResponseCode::kSuccess);
  header.payload_length = static_cast<uint16_t>(payload_len);
  if (!EncodeHeader(header, out)) {
    return 0;
  }

  std::size_t offset = kHeaderSizeBytes;
  for (std::size_t i = 0; i < service_count; ++i) {
    std::memcpy(out.data + offset, services[i].bytes.data(), kUuidSizeBytes);
    offset += kUuidSizeBytes;
  }
  return total;
}

std::size_t EncodeDiscoverCharacteristicsResponse(uint8_t seq, const Uuid128& service_uuid,
                                                  const CharacteristicDescriptor* chars,
                                                  std::size_t char_count, ByteSpan out) {
  if (char_count > 0 && chars == nullptr) {
    return 0;
  }
  const std::size_t payload_len = kUuidSizeBytes + (char_count * (kUuidSizeBytes + 1));
  if (payload_len > kMaxPayloadBytes) {
    return 0;
  }
  const std::size_t total = kHeaderSizeBytes + payload_len;
  if (out.data == nullptr || out.size < total) {
    return 0;
  }

  FrameHeader header{};
  header.version = kProtocolVersion;
  header.message_id = static_cast<uint8_t>(MessageId::kDiscoverCharacteristics);
  header.sequence_number = seq;
  header.response_code = static_cast<uint8_t>(ResponseCode::kSuccess);
  header.payload_length = static_cast<uint16_t>(payload_len);
  if (!EncodeHeader(header, out)) {
    return 0;
  }

  std::size_t offset = kHeaderSizeBytes;
  std::memcpy(out.data + offset, service_uuid.bytes.data(), kUuidSizeBytes);
  offset += kUuidSizeBytes;

  for (std::size_t i = 0; i < char_count; ++i) {
    std::memcpy(out.data + offset, chars[i].uuid.bytes.data(), kUuidSizeBytes);
    offset += kUuidSizeBytes;
    out.data[offset] = chars[i].properties;
    offset += 1;
  }
  return total;
}

namespace {

std::size_t EncodeUuidAndDataFrame(MessageId msg_id, uint8_t seq, const Uuid128& uuid,
                                   ConstByteSpan data, ByteSpan out) {
  if (data.size > 0 && data.data == nullptr) {
    return 0;
  }
  if (data.size > kMaxPayloadBytes - kUuidSizeBytes) {
    return 0;
  }
  const std::size_t payload_len = kUuidSizeBytes + data.size;
  const std::size_t total = kHeaderSizeBytes + payload_len;
  if (out.data == nullptr || out.size < total) {
    return 0;
  }

  FrameHeader header{};
  header.version = kProtocolVersion;
  header.message_id = static_cast<uint8_t>(msg_id);
  header.sequence_number = seq;
  header.response_code = static_cast<uint8_t>(ResponseCode::kSuccess);
  header.payload_length = static_cast<uint16_t>(payload_len);
  if (!EncodeHeader(header, out)) {
    return 0;
  }

  std::memcpy(out.data + kHeaderSizeBytes, uuid.bytes.data(), kUuidSizeBytes);
  if (data.size > 0) {
    std::memcpy(out.data + kHeaderSizeBytes + kUuidSizeBytes, data.data, data.size);
  }
  return total;
}

}  // namespace

std::size_t EncodeReadCharacteristicResponse(uint8_t seq, const Uuid128& char_uuid,
                                             ConstByteSpan value, ByteSpan out) {
  return EncodeUuidAndDataFrame(MessageId::kReadCharacteristic, seq, char_uuid, value, out);
}

std::size_t EncodeWriteCharacteristicResponse(uint8_t seq, const Uuid128& char_uuid,
                                              ConstByteSpan response_data, ByteSpan out) {
  return EncodeUuidAndDataFrame(MessageId::kWriteCharacteristic, seq, char_uuid, response_data,
                                out);
}

std::size_t EncodeEnableNotificationsResponse(uint8_t seq, const Uuid128& char_uuid, ByteSpan out) {
  return EncodeUuidAndDataFrame(MessageId::kEnableCharacteristicNotifications, seq, char_uuid,
                                {nullptr, 0}, out);
}

std::size_t EncodeUnsolicitedNotification(const Uuid128& char_uuid, ConstByteSpan value,
                                          ByteSpan out) {
  return EncodeUuidAndDataFrame(MessageId::kUnsolicitedCharacteristicNotification, 0x00, char_uuid,
                                value, out);
}

bool DecodeUuidPayload(ConstByteSpan payload, Uuid128& uuid_out) {
  if (payload.data == nullptr || payload.size != kUuidSizeBytes) {
    return false;
  }
  std::memcpy(uuid_out.bytes.data(), payload.data, kUuidSizeBytes);
  return true;
}

bool DecodeWriteRequest(ConstByteSpan payload, Uuid128& uuid_out, ConstByteSpan& value_out) {
  if (payload.data == nullptr || payload.size < kUuidSizeBytes) {
    return false;
  }
  std::memcpy(uuid_out.bytes.data(), payload.data, kUuidSizeBytes);
  value_out.data = payload.size > kUuidSizeBytes ? (payload.data + kUuidSizeBytes) : nullptr;
  value_out.size = payload.size - kUuidSizeBytes;
  return true;
}

bool DecodeEnableNotificationsRequest(ConstByteSpan payload, Uuid128& uuid_out, bool& enable_out) {
  if (payload.data == nullptr || payload.size != kUuidSizeBytes + 1) {
    return false;
  }
  std::memcpy(uuid_out.bytes.data(), payload.data, kUuidSizeBytes);
  enable_out = (payload.data[kUuidSizeBytes] != 0);
  return true;
}

void FrameDecoder::Reset() {
  buffered_ = 0;
  pending_consume_ = 0;
}

void FrameDecoder::Compact() {
  if (pending_consume_ == 0) {
    return;
  }
  if (pending_consume_ >= buffered_) {
    buffered_ = 0;
  } else {
    const std::size_t remaining = buffered_ - pending_consume_;
    std::memmove(buffer_.data(), buffer_.data() + pending_consume_, remaining);
    buffered_ = remaining;
  }
  pending_consume_ = 0;
}

std::size_t FrameDecoder::Push(ConstByteSpan data) {
  Compact();
  if (data.data == nullptr || data.size == 0) {
    return 0;
  }
  const std::size_t free_space = buffer_.size() - buffered_;
  const std::size_t to_copy = data.size < free_space ? data.size : free_space;
  if (to_copy > 0) {
    std::memcpy(buffer_.data() + buffered_, data.data, to_copy);
    buffered_ += to_copy;
  }
  return to_copy;
}

DecodeStatus FrameDecoder::NextFrame(DecodedFrame& out) {
  Compact();
  if (buffered_ < kHeaderSizeBytes) {
    return DecodeStatus::kIncomplete;
  }

  FrameHeader header{};
  DecodeHeader({buffer_.data(), buffered_}, header);
  if (header.payload_length > kMaxPayloadBytes) {
    Reset();
    return DecodeStatus::kPayloadTooLarge;
  }

  const std::size_t total_size = kHeaderSizeBytes + header.payload_length;
  if (buffered_ < total_size) {
    return DecodeStatus::kIncomplete;
  }

  out.header = header;
  out.payload.data = header.payload_length > 0 ? (buffer_.data() + kHeaderSizeBytes) : nullptr;
  out.payload.size = header.payload_length;
  pending_consume_ = total_size;
  return DecodeStatus::kOk;
}

std::size_t FrameDecoder::BufferedBytes() const {
  return buffered_ >= pending_consume_ ? (buffered_ - pending_consume_) : 0;
}

std::size_t FrameDecoder::FreeSpace() const { return buffer_.size() - BufferedBytes(); }

}  // namespace bikebridge::dircon
