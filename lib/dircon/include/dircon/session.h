#pragma once

#include <cstddef>
#include <cstdint>

#include "dircon/gatt_table.h"
#include "dircon/protocol.h"
#include "dircon/uuid.h"

namespace bikebridge::dircon {

// Optional C-style hooks invoked by Session (avoids std::function heap allocation).
struct SessionCallbacks {
  void* user_ctx = nullptr;

  // Optional dynamic read override. Return true and set out_len on success;
  // return false to respond with kUnexpectedError. If null, Session serves GattTable cached value.
  bool (*on_read)(void* ctx, const Uuid128& char_uuid, ByteSpan out_value,
                  std::size_t& out_len) = nullptr;

  // Optional write handler. Return true on success (setting out_response_len, typically 0),
  // or false to respond with kCharacteristicWriteFailed. If null, writes succeed with 0 bytes.
  bool (*on_write)(void* ctx, const Uuid128& char_uuid, ConstByteSpan value,
                   ByteSpan out_response, std::size_t& out_response_len) = nullptr;

  // Optional notification subscription state change hook.
  void (*on_notify_change)(void* ctx, const Uuid128& char_uuid, bool enabled) = nullptr;
};

// Pure C++ DIRCON server session dispatcher handling one client connection's requests
// and per-characteristic notification subscriptions.
class Session {
 public:
  static constexpr std::size_t kMaxDynamicValueBytes = 128;

  explicit Session(const GattTable& table, SessionCallbacks callbacks = {});

  // Clears all notification subscriptions (call when TCP client disconnects).
  void Reset();

  // Processes an incoming DIRCON request frame and writes the encoded response into response_out.
  // Returns the number of response bytes written, or 0 if response_out was too small.
  std::size_t HandleFrame(const DecodedFrame& frame, ByteSpan response_out);

  // Returns true if the client has enabled notifications on char_uuid.
  bool IsSubscribed(const Uuid128& char_uuid) const;

  // Encodes an unsolicited 0x06 notification into out if char_uuid is currently subscribed.
  // Returns 0 if char_uuid is not subscribed or if out is too small.
  std::size_t BuildNotification(const Uuid128& char_uuid, ConstByteSpan value, ByteSpan out) const;

 private:
  static_assert(GattTable::kMaxCharacteristics <= 64,
                "subscribed_mask_ assumes at most 64 characteristics");

  const GattTable& table_;
  SessionCallbacks callbacks_{};
  uint64_t subscribed_mask_ = 0;
};

}  // namespace bikebridge::dircon
