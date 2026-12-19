#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "dircon/protocol.h"
#include "dircon/uuid.h"

namespace bikebridge::core {

struct QueuedNotification {
  static constexpr std::size_t kMaxDataBytes = 128;

  dircon::Uuid128 char_uuid{};
  std::array<uint8_t, kMaxDataBytes> data{};
  uint8_t length = 0;

  dircon::ConstByteSpan DataSpan() const {
    return {length > 0 ? data.data() : nullptr, length};
  }
};

// Fixed-capacity circular queue decoupling BLE notify/indicate callbacks from the main loop.
// Zero dynamic allocation; drops the oldest entry on overflow so live telemetry never stalls.
class NotificationQueue {
 public:
  static constexpr std::size_t kCapacity = 16;

  void Clear() {
    head_ = 0;
    tail_ = 0;
    count_ = 0;
  }

  bool Push(const dircon::Uuid128& char_uuid, dircon::ConstByteSpan payload) {
    if (payload.size > QueuedNotification::kMaxDataBytes) {
      return false;
    }
    if (payload.size > 0 && payload.data == nullptr) {
      return false;
    }

    if (count_ == kCapacity) {
      head_ = (head_ + 1) % kCapacity;
      --count_;
      ++dropped_count_;
    }

    QueuedNotification& slot = entries_[tail_];
    slot.char_uuid = char_uuid;
    slot.length = static_cast<uint8_t>(payload.size);
    if (payload.size > 0) {
      std::memcpy(slot.data.data(), payload.data, payload.size);
    }

    tail_ = (tail_ + 1) % kCapacity;
    ++count_;
    return true;
  }

  bool Pop(QueuedNotification& out) {
    if (count_ == 0) {
      return false;
    }
    out = entries_[head_];
    head_ = (head_ + 1) % kCapacity;
    --count_;
    return true;
  }

  std::size_t Size() const { return count_; }
  bool Empty() const { return count_ == 0; }
  uint32_t DroppedCount() const { return dropped_count_; }

 private:
  std::array<QueuedNotification, kCapacity> entries_{};
  std::size_t head_ = 0;
  std::size_t tail_ = 0;
  std::size_t count_ = 0;
  uint32_t dropped_count_ = 0;
};

}  // namespace bikebridge::core
