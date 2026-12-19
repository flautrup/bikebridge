#include "dircon/session.h"

#include <array>

namespace bikebridge::dircon {

Session::Session(const GattTable& table, SessionCallbacks callbacks)
    : table_(table), callbacks_(callbacks) {}

void Session::Reset() { subscribed_mask_ = 0; }

bool Session::IsSubscribed(const Uuid128& char_uuid) const {
  std::size_t index = 0;
  if (table_.FindCharacteristic(char_uuid, &index) == nullptr) {
    return false;
  }
  return (subscribed_mask_ & (uint32_t{1} << index)) != 0U;
}

std::size_t Session::HandleFrame(const DecodedFrame& frame, ByteSpan response_out) {
  const uint8_t msg_id = frame.header.message_id;
  const uint8_t seq = frame.header.sequence_number;

  if (!IsSupportedVersion(frame.header.version)) {
    return EncodeErrorResponse(msg_id, seq, ResponseCode::kUnknownProtocol, response_out);
  }
  if (frame.header.response_code != static_cast<uint8_t>(ResponseCode::kSuccess)) {
    return EncodeErrorResponse(msg_id, seq, ResponseCode::kUnexpectedError, response_out);
  }

  switch (static_cast<MessageId>(msg_id)) {
    case MessageId::kDiscoverServices: {
      if (frame.payload.size != 0) {
        return EncodeErrorResponse(msg_id, seq, ResponseCode::kUnexpectedError, response_out);
      }
      std::array<Uuid128, GattTable::kMaxServices> services{};
      const std::size_t count = table_.CopyServiceUuids(services.data(), services.size());
      return EncodeDiscoverServicesResponse(seq, services.data(), count, response_out);
    }

    case MessageId::kDiscoverCharacteristics: {
      Uuid128 service_uuid{};
      if (!DecodeUuidPayload(frame.payload, service_uuid)) {
        return EncodeErrorResponse(msg_id, seq, ResponseCode::kUnexpectedError, response_out);
      }
      if (table_.FindService(service_uuid) == nullptr) {
        return EncodeErrorResponse(msg_id, seq, ResponseCode::kServiceNotFound, response_out);
      }
      std::array<CharacteristicDescriptor, GattTable::kMaxCharacteristics> chars{};
      const std::size_t count =
          table_.CopyServiceCharacteristics(service_uuid, chars.data(), chars.size());
      return EncodeDiscoverCharacteristicsResponse(seq, service_uuid, chars.data(), count,
                                                   response_out);
    }

    case MessageId::kReadCharacteristic: {
      Uuid128 char_uuid{};
      if (!DecodeUuidPayload(frame.payload, char_uuid)) {
        return EncodeErrorResponse(msg_id, seq, ResponseCode::kUnexpectedError, response_out);
      }
      const CharacteristicEntry* entry = table_.FindCharacteristic(char_uuid);
      if (entry == nullptr) {
        return EncodeErrorResponse(msg_id, seq, ResponseCode::kCharacteristicNotFound,
                                   response_out);
      }
      if ((entry->properties & char_prop::kRead) == 0U) {
        return EncodeErrorResponse(msg_id, seq, ResponseCode::kCharacteristicOperationNotSupported,
                                   response_out);
      }
      if (callbacks_.on_read != nullptr) {
        std::array<uint8_t, CharacteristicEntry::kMaxValueBytes> dynamic_buf{};
        std::size_t dynamic_len = 0;
        if (!callbacks_.on_read(callbacks_.user_ctx, char_uuid,
                                {dynamic_buf.data(), dynamic_buf.size()}, dynamic_len) ||
            dynamic_len > dynamic_buf.size()) {
          return EncodeErrorResponse(msg_id, seq, ResponseCode::kUnexpectedError, response_out);
        }
        return EncodeReadCharacteristicResponse(
            seq, char_uuid, {dynamic_len > 0 ? dynamic_buf.data() : nullptr, dynamic_len},
            response_out);
      }
      return EncodeReadCharacteristicResponse(seq, char_uuid, entry->ValueSpan(), response_out);
    }

    case MessageId::kWriteCharacteristic: {
      Uuid128 char_uuid{};
      ConstByteSpan write_value{};
      if (!DecodeWriteRequest(frame.payload, char_uuid, write_value)) {
        return EncodeErrorResponse(msg_id, seq, ResponseCode::kUnexpectedError, response_out);
      }
      const CharacteristicEntry* entry = table_.FindCharacteristic(char_uuid);
      if (entry == nullptr) {
        return EncodeErrorResponse(msg_id, seq, ResponseCode::kCharacteristicNotFound,
                                   response_out);
      }
      if ((entry->properties & char_prop::kWrite) == 0U) {
        return EncodeErrorResponse(msg_id, seq, ResponseCode::kCharacteristicOperationNotSupported,
                                   response_out);
      }
      std::array<uint8_t, CharacteristicEntry::kMaxValueBytes> write_resp_buf{};
      std::size_t write_resp_len = 0;
      if (callbacks_.on_write != nullptr) {
        if (!callbacks_.on_write(callbacks_.user_ctx, char_uuid, write_value,
                                 {write_resp_buf.data(), write_resp_buf.size()}, write_resp_len) ||
            write_resp_len > write_resp_buf.size()) {
          return EncodeErrorResponse(msg_id, seq, ResponseCode::kCharacteristicWriteFailed,
                                     response_out);
        }
      }
      return EncodeWriteCharacteristicResponse(
          seq, char_uuid,
          {write_resp_len > 0 ? write_resp_buf.data() : nullptr, write_resp_len}, response_out);
    }

    case MessageId::kEnableCharacteristicNotifications: {
      Uuid128 char_uuid{};
      bool enable = false;
      if (!DecodeEnableNotificationsRequest(frame.payload, char_uuid, enable)) {
        return EncodeErrorResponse(msg_id, seq, ResponseCode::kUnexpectedError, response_out);
      }
      std::size_t char_index = 0;
      const CharacteristicEntry* entry = table_.FindCharacteristic(char_uuid, &char_index);
      if (entry == nullptr) {
        return EncodeErrorResponse(msg_id, seq, ResponseCode::kCharacteristicNotFound,
                                   response_out);
      }
      if ((entry->properties & (char_prop::kNotify | char_prop::kIndicate)) == 0U) {
        return EncodeErrorResponse(msg_id, seq, ResponseCode::kCharacteristicOperationNotSupported,
                                   response_out);
      }
      const uint32_t bit = uint32_t{1} << char_index;
      if (enable) {
        subscribed_mask_ |= bit;
      } else {
        subscribed_mask_ &= ~bit;
      }
      if (callbacks_.on_notify_change != nullptr) {
        callbacks_.on_notify_change(callbacks_.user_ctx, char_uuid, enable);
      }
      return EncodeEnableNotificationsResponse(seq, char_uuid, response_out);
    }

    case MessageId::kUnsolicitedCharacteristicNotification:
    default:
      return EncodeErrorResponse(msg_id, seq, ResponseCode::kUnknownMessageType, response_out);
  }
}

std::size_t Session::BuildNotification(const Uuid128& char_uuid, ConstByteSpan value,
                                       ByteSpan out) const {
  if (!IsSubscribed(char_uuid)) {
    return 0;
  }
  return EncodeUnsolicitedNotification(char_uuid, value, out);
}

}  // namespace bikebridge::dircon
